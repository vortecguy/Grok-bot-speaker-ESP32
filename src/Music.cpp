#include "Music.h"

#include "Audio.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include <atomic>

namespace music {
namespace {

constexpr uint32_t RESUME_AFTER_MS = 1500;  // the speaker stays free this long before music comes back
constexpr uint32_t STALL_MS = 20000;        // nothing from the bridge for this long: reconnect
constexpr int MAX_FAILURES = 3;             // failed connections in a row before giving up

SemaphoreHandle_t lock;  // url and token
String baseUrl, token;

std::atomic<bool> wanted{false};    // the user wants music (played, resumed, skipped; not paused or stopped)
std::atomic<bool> allowed{false};   // the speaker is free (see loop())
std::atomic<bool> live{false};      // a stream is connected
std::atomic<bool> pauseReq{false};  // the button paused: tell the bridge from the music task
std::atomic<uint32_t> restartGen{0};  // bumped by a tool call that changes what plays: start a new stream
std::atomic<int32_t> lastPlayed{-1};  // samples of the last stream that were heard; -1 unknown
uint32_t freeSince = 0;               // loop task only

uint32_t queuedTotal = 0;  // music task only: samples given to audio::playMusic() since start-up

struct Target {
    String url, token;
};

Target target() {
    Target t;
    xSemaphoreTake(lock, portMAX_DELAY);
    t.url = baseUrl;
    t.token = token;
    xSemaphoreGive(lock);
    return t;
}

// One JSON call to the bridge; returns the HTTP code (<= 0: no answer) and the "result" sentence.
int request(const char* method, const String& path, const String& body, String& result, JsonDocument* out = nullptr) {
    const Target t = target();
    if (t.url.isEmpty() || t.token.isEmpty()) {
        result = "Music isn't set up on this device yet: the bridge address and token go on its settings page.";
        return -1;
    }
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(4000);
    http.setTimeout(15000);  // a search on YouTube Music can take a few seconds
    if (!http.begin(client, t.url + path)) {
        result = "The music bridge address on this device isn't valid.";
        return -1;
    }
    http.addHeader("Authorization", "Bearer " + t.token);
    if (body.length()) http.addHeader("Content-Type", "application/json");
    const uint32_t t0 = millis();
    const int code = http.sendRequest(method, body);
    const String resp = code > 0 ? http.getString() : String();
    http.end();
    Serial.printf("[music] %s %s: HTTP %d in %u ms\n", method, path.c_str(), code, (unsigned)(millis() - t0));
    if (code <= 0) {
        result = "I couldn't reach the music bridge (" + HTTPClient::errorToString(code) + ").";
        return code;
    }
    if (code == 401) {
        result = "The music bridge doesn't know this speaker's token.";
        return code;
    }
    JsonDocument local;
    JsonDocument& d = out ? *out : local;
    if (deserializeJson(d, resp)) {
        result = "The music bridge answered with an error (HTTP " + String(code) + ").";
        return code;
    }
    result = d["result"] | "";
    if (result.isEmpty()) result = code == 200 ? "Done." : "The music bridge answered with an error (HTTP " + String(code) + ").";
    return code;
}

// Samples of the current stream that have been heard.
int32_t heard(uint32_t base, uint32_t sent) {
    int32_t p = (int32_t)(audio::musicPlayedPos() - base);
    if (p < 0) p = 0;
    if ((uint32_t)p > sent) p = sent;
    return p;
}

enum class End { Stopped, Finished, NothingToPlay, Failed };

// One stream connection, until it ends or the music should stop. Reports how many samples were heard.
End stream(int32_t played, int32_t& heardOut) {
    const Target t = target();
    WiFiClient client;
    HTTPClient http;
    http.useHTTP10(true);  // no chunked encoding: the body is raw PCM until the bridge closes
    http.setConnectTimeout(4000);
    http.setTimeout(15000);
    String url = t.url + "/v1/stream?rate=" + String(audio::RATE) + "&played=" + String(played);
    if (!http.begin(client, url)) return End::Failed;
    http.addHeader("Authorization", "Bearer " + t.token);
    const int code = http.GET();
    if (code == 404) {
        http.end();
        return End::NothingToPlay;
    }
    if (code != 200) {
        Serial.printf("[music] stream: HTTP %d %s\n", code, code <= 0 ? HTTPClient::errorToString(code).c_str() : "");
        http.end();
        return End::Failed;
    }
    WiFiClient* s = http.getStreamPtr();
    const uint32_t base = queuedTotal;
    const uint32_t gen = restartGen.load();
    uint32_t sent = 0, lastData = millis();
    alignas(4) static uint8_t buf[2048];  // read as 16-bit samples: keep it aligned
    size_t have = 0;  // bytes in buf, at most one left over between reads (half a sample)
    live = true;
    Serial.println("[music] streaming");
    End end = End::Finished;
    for (;;) {
        if (!wanted || !allowed || gen != restartGen.load()) {
            end = End::Stopped;
            break;
        }
        const size_t space = audio::musicSpace();
        if (space < 256) {  // the music queue is full: the speaker paces the stream
            lastData = millis();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const int avail = s->available();
        if (avail <= 0) {
            if (!s->connected()) break;  // the bridge finished (end of the queue, or it moved on)
            if (millis() - lastData > STALL_MS) {
                Serial.println("[music] the bridge stopped sending");
                end = End::Failed;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        size_t want = sizeof buf - have;
        if (want > space * 2) want = space * 2;
        if (want > (size_t)avail) want = avail;
        const int got = s->read(buf + have, want);
        if (got <= 0) continue;
        lastData = millis();
        have += got;
        const size_t samples = have / 2;
        const size_t took = audio::playMusic((const int16_t*)buf, samples);  // all of it: space was checked
        queuedTotal += took;
        sent += took;
        const size_t used = took * 2;
        memmove(buf, buf + used, have - used);
        have -= used;
    }
    heardOut = heard(base, sent);
    if (end == End::Stopped) audio::stopMusic();  // drop what was queued, now; the bridge resumes from heardOut
    else heardOut = sent;                          // everything queued will still be heard
    live = false;
    http.end();
    Serial.printf("[music] stream ended (%d), %u ms heard\n", (int)end, (unsigned)((int64_t)heardOut * 1000 / audio::RATE));
    return end;
}

void run(void*) {
    int failures = 0;
    for (;;) {
        if (pauseReq.exchange(false)) {
            String r;
            JsonDocument body;
            body["action"] = "pause";
            body["played"] = lastPlayed.load();
            String b;
            serializeJson(body, b);
            request("POST", "/v1/control", b, r);
        }
        if (!wanted || !allowed || WiFi.status() != WL_CONNECTED || !configured()) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        int32_t h = -1;
        const End e = stream(lastPlayed.load(), h);
        lastPlayed = h;
        switch (e) {
            case End::Stopped:
            case End::Finished: failures = 0; break;  // Finished: the next connection says whether more follows
            case End::NothingToPlay:
                failures = 0;
                wanted = false;
                Serial.println("[music] queue finished");
                break;
            case End::Failed:
                if (++failures >= MAX_FAILURES) {
                    Serial.println("[music] giving up after repeated failures");
                    wanted = false;
                    failures = 0;
                } else {
                    vTaskDelay(pdMS_TO_TICKS(2000 * failures));
                }
                break;
        }
    }
}

}  // namespace

void begin() {
    lock = xSemaphoreCreateMutex();
    // Core 1 with the grok task, below it: the microphone, speaker and echo canceller have core 0.
    xTaskCreatePinnedToCore(run, "music", 8192, nullptr, 2, nullptr, 1);
}

void configure(const String& url, const String& tok) {
    String u = url;
    u.trim();
    while (u.endsWith("/")) u.remove(u.length() - 1);
    xSemaphoreTake(lock, portMAX_DELAY);
    baseUrl = u;
    token = tok;
    xSemaphoreGive(lock);
}

bool configured() {
    const Target t = target();
    return t.url.length() && t.token.length();
}

String play(const String& query, const String& kind, bool shuffle, bool& ok) {
    JsonDocument body;
    body["query"] = query;
    body["kind"] = kind.length() ? kind : "song";
    body["shuffle"] = shuffle;
    String b, r;
    serializeJson(body, b);
    const int code = request("POST", "/v1/play", b, r);
    ok = code == 200;
    if (ok) {
        lastPlayed = -1;
        wanted = true;
        restartGen++;
    }
    return r;
}

String control(const String& action, bool& ok) {
    JsonDocument body;
    body["action"] = action;
    body["played"] = live ? -1 : lastPlayed.load();
    String b, r;
    serializeJson(body, b);
    const int code = request("POST", "/v1/control", b, r);
    ok = code == 200;
    if (ok) {
        const bool on = action == "resume" || action == "next" || action == "previous";
        wanted = on;
        if (on) restartGen++;
    }
    return r;
}

String nowPlaying() {
    String r;
    request("GET", "/v1/now?played=" + String(live ? -1 : lastPlayed.load()), "", r);
    return r;
}

void loop(bool free) {
    if (!free) {
        freeSince = 0;
        allowed = false;
        return;
    }
    if (!freeSince) freeSince = millis() | 1;
    allowed = millis() - freeSince >= RESUME_AFTER_MS;
}

// The music task notices within a few milliseconds and drops what is queued; until then, whatever starts plays
// over the music anyway (speech goes first).
void suspend() {
    freeSince = 0;
    allowed = false;
}

void stopByUser() {
    if (!wanted) return;
    wanted = false;
    pauseReq = true;  // sent once the stream has stopped, with how much was heard
    Serial.println("[music] paused by the button");
}

bool active() { return wanted; }
bool streaming() { return live; }

}  // namespace music

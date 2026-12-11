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
std::atomic<bool> pauseReq{false};  // the button paused: tell the bridge once the stream is closed
std::atomic<uint32_t> restartGen{0};  // bumped by a tool call that changes what plays: start a new stream
std::atomic<int32_t> lastPlayed{-1};  // samples of the last stream that were heard; -1 unknown
uint32_t freeSince = 0;               // loop task only
uint8_t* buf = nullptr;               // stream buffer, in PSRAM
constexpr size_t BUF_BYTES = 2048;

uint32_t queuedTotal = 0;  // loop task only: samples given to audio::playMusic() since start-up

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

// The stream is pumped from the loop task in short, non-blocking steps: a task of its own would need an internal
// RAM stack, and creating and freeing one each time music starts fragments the memory Grok's TLS connection needs.
WiFiClient streamClient;
HTTPClient streamHttp;
bool open = false;        // a stream connection is up
uint32_t base = 0, sent = 0, lastData = 0, gen = 0;
size_t have = 0;          // bytes in buf, at most one left over between reads (half a sample)
int failures = 0;
uint32_t retryAt = 0;     // after a failure, not before this
uint32_t statMs = 0, statBytes = 0, statFull = 0, statEmpty = 0;

bool openStream() {
    const Target t = target();
    streamHttp.useHTTP10(true);  // the bridge answers HTTP/1.0 with a plain body: raw PCM until it closes
    streamHttp.setConnectTimeout(1500);  // on the home network; blocks the loop task at most this long
    streamHttp.setTimeout(3000);
    const String url = t.url + "/v1/stream?rate=" + String(audio::MUSIC_RATE) + "&played=" + String(lastPlayed.load());
    if (!streamHttp.begin(streamClient, url)) return false;
    streamHttp.addHeader("Authorization", "Bearer " + t.token);
    gen = restartGen.load();
    const int code = streamHttp.GET();
    if (code == 200) {
        open = live = true;
        base = queuedTotal;
        sent = have = 0;
        lastData = statMs = millis();
        statBytes = statFull = statEmpty = 0;
        Serial.println("[music] streaming");
        return true;
    }
    streamHttp.end();
    if (code == 404) {
        failures = 0;
        wanted = false;
        lastPlayed = -1;
        Serial.println("[music] queue finished");
        return true;  // not a failure
    }
    Serial.printf("[music] stream: HTTP %d %s\n", code, code <= 0 ? HTTPClient::errorToString(code).c_str() : "");
    return false;
}

void closeStream(End end) {
    int32_t h;
    if (end == End::Stopped) {
        h = heard(base, sent);
        audio::stopMusic();  // drop what was queued, now; the bridge resumes from what was heard
    } else {
        h = sent;  // everything queued will still be heard
    }
    // A tool call that changed what plays (play, next, previous) starts the new stream from its beginning.
    lastPlayed = gen != restartGen.load() ? -1 : h;
    streamHttp.end();
    streamClient.stop();
    open = live = false;
    Serial.printf("[music] stream ended (%d), %u ms heard\n", (int)end, (unsigned)((int64_t)h * 1000 / audio::MUSIC_RATE));
    if (end == End::Failed) {
        if (++failures >= MAX_FAILURES) {
            Serial.println("[music] giving up after repeated failures");
            wanted = false;
            failures = 0;
        } else {
            retryAt = millis() + 2000 * failures;
        }
    } else {
        failures = 0;
    }
}

// Moves what has arrived into the music queue; returns at once when there is nothing to do.
void pumpStream() {
    if (millis() - statMs >= 5000) {  // diagnostics: is the speaker keeping up with the stream?
        const uint32_t queued = audio::MUSIC_QUEUE - audio::musicSpace();
        Serial.printf("[music] 5 s: %u KB in (%u KB/s needed), queue %u ms, full %u, empty %u, RSSI %d\n",
                      (unsigned)(statBytes / 1024), (unsigned)(audio::MUSIC_RATE * 2 / 1024),
                      (unsigned)(queued * 1000 / audio::MUSIC_RATE), (unsigned)statFull, (unsigned)statEmpty,
                      (int)WiFi.RSSI());
        statMs = millis();
        statBytes = statFull = statEmpty = 0;
    }
    WiFiClient* s = streamHttp.getStreamPtr();
    for (int rounds = 0; rounds < 8; rounds++) {  // at most 16 KB per loop pass
        const size_t space = audio::musicSpace();
        if (space < 256) {  // the music queue is full: the speaker paces the stream
            statFull++;
            lastData = millis();
            return;
        }
        const int avail = s ? s->available() : 0;
        if (avail <= 0) {
            statEmpty++;
            if (!s || !s->connected()) {
                closeStream(End::Finished);  // the bridge finished (end of the queue, or it moved on)
            } else if (millis() - lastData > STALL_MS) {
                Serial.println("[music] the bridge stopped sending");
                closeStream(End::Failed);
            }
            return;
        }
        size_t want = BUF_BYTES - have;
        if (want > space * 2) want = space * 2;
        if (want > (size_t)avail) want = avail;
        const int got = s->read(buf + have, want);
        if (got <= 0) return;
        lastData = millis();
        statBytes += got;
        have += got;
        const size_t took = audio::playMusic((const int16_t*)buf, have / 2);  // all of it: space was checked
        queuedTotal += took;
        sent += took;
        const size_t used = took * 2;
        memmove(buf, buf + used, have - used);
        have -= used;
    }
}

void sendPause() {
    String r, b;
    JsonDocument body;
    body["action"] = "pause";
    body["played"] = lastPlayed.load();
    serializeJson(body, b);
    request("POST", "/v1/control", b, r);
}

// The loop task's share of the music, every pass.
void service() {
    if (open) {
        if (!wanted || !allowed || gen != restartGen.load()) closeStream(End::Stopped);
        else pumpStream();
    }
    if (open) return;
    if (pauseReq.exchange(false)) sendPause();
    if (!wanted || !allowed || WiFi.status() != WL_CONNECTED || !configured() || !buf) return;
    if (retryAt && (int32_t)(millis() - retryAt) < 0) return;
    retryAt = 0;
    if (!openStream()) {
        open = live = false;
        if (++failures >= MAX_FAILURES) {
            Serial.println("[music] giving up after repeated failures");
            wanted = false;
            failures = 0;
        } else {
            retryAt = millis() + 2000 * failures;
        }
    }
}

}  // namespace

void begin() {
    lock = xSemaphoreCreateMutex();
    buf = (uint8_t*)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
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
    } else {
        if (!freeSince) freeSince = millis() | 1;
        allowed = millis() - freeSince >= RESUME_AFTER_MS;
    }
    service();
}

// The loop task notices on its next pass and drops what is queued; until then, whatever starts plays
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

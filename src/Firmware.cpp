#include "Firmware.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <time.h>

#include "FirmwareHtml.h"
#include "Grok.h"
#include "Intercom.h"
#include "LetsEncryptCAs.h"
#include "Music.h"
#include "NetLock.h"

// Arduino confirms a new version as soon as it starts unless this says it will do so itself (loop(): the trial).
extern "C" bool verifyRollbackLater() { return true; }

namespace firmware {

namespace {

// Where the newest release is published: latest.json and the app file beside it, on the project site (GitHub
// Pages, deployed by the release workflow). Test builds may point it at a plain http:// folder on the network.
#ifndef GROKBOT_FEED_URL
#define GROKBOT_FEED_URL "https://vortecguy.github.io/Grok-bot-speaker-ESP32/firmware/"
#endif

// Every Grok Bot Speaker firmware carries this text (sendPage() uses it, so it is in the image); a file without it
// is refused. Its first character appears only once in it, which keeps the streaming search simple.
#define ID_TEXT "GROKBOT-SPEAKER-FIRMWARE-ID:"
constexpr size_t ID_LEN = sizeof(ID_TEXT) - 1;
constexpr const char* WANT = "grokbot-speaker-<version>-update.bin";

// A new version on trial goes back to the previous one if it hasn't proved itself within this time, and it must
// run at least TRIAL_MIN_MS first, so one that crashes soon after its first fetch goes back too.
#ifndef GROKBOT_TRIAL_SECONDS
#define GROKBOT_TRIAL_SECONDS 600
#endif
constexpr uint32_t TRIAL_MS = GROKBOT_TRIAL_SECONDS * 1000UL;
constexpr uint32_t TRIAL_MIN_MS = 2 * 60 * 1000UL;
constexpr uint32_t START_CHECK_MS = 90 * 1000UL;  // the first automatic check, after starting
constexpr uint32_t STALL_MS = 10000;              // no data for this long: a new connection carries on

// ---------- checks on a file ----------

// From the first bytes: an ESP32-S3 application image (0xE9, chip id 9 at byte 12, the app descriptor's magic at
// byte 32). Returns why not, or "" when it looks right.
String wrongFile(const uint8_t* b, size_t n) {
    if (n < 36) return "The file is too short to be firmware.";
    const bool app = b[0] == 0xe9 && b[32] == 0x32 && b[33] == 0x54 && b[34] == 0xcd && b[35] == 0xab;
    const uint16_t chip = b[12] | (b[13] << 8);
    if (b[0] == 0xe9 && !app && chip == 9)
        return String("This is the complete image for the first install over USB. For an update here, use ") + WANT + ".";
    if (!app) return String("This isn't a firmware file. Use ") + WANT + ".";
    if (chip != 9) return "This firmware is for a different chip, not this speaker's ESP32-S3.";
    return "";
}

struct IdScan {
    size_t matched = 0;
    void feed(const uint8_t* b, size_t n) {
        for (size_t i = 0; i < n && matched < ID_LEN; i++) {
            if (b[i] == (uint8_t)ID_TEXT[matched]) matched++;
            else matched = b[i] == (uint8_t)ID_TEXT[0] ? 1 : 0;
        }
    }
    bool found() const { return matched == ID_LEN; }
};

// Versions such as 0.2.0-beta6: major.minor.patch, then the number of a pre-release. A final 0.2.0 comes after all
// of its betas. Returns <0, 0 or >0, like strcmp.
int compareVersions(const char* a, const char* b) {
    auto parse = [](const char* s, long out[4]) {
        out[0] = out[1] = out[2] = 0;
        out[3] = 1000000000L;
        for (int i = 0; i < 3; i++) {
            out[i] = strtol(s, (char**)&s, 10);
            if (*s == '.') s++;
            else break;
        }
        if (*s == '-') {
            while (*s && (*s < '0' || *s > '9')) s++;
            if (*s) out[3] = strtol(s, nullptr, 10);
        }
    };
    long x[4], y[4];
    parse(a, x);
    parse(b, y);
    for (int i = 0; i < 4; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

String hex(const uint8_t* d, size_t n) {
    String s;
    char b[3];
    for (size_t i = 0; i < n; i++) {
        snprintf(b, sizeof b, "%02x", d[i]);
        s += b;
    }
    return s;
}

// ---------- the slots ----------

bool onTrial() {
    esp_ota_img_states_t s;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK && s == ESP_OTA_IMG_PENDING_VERIFY;
}

// The last update was undone: the other slot holds a version the bootloader or the trial rejected.
bool wentBack() {
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    esp_ota_img_states_t s;
    return other && esp_ota_get_state_partition(other, &s) == ESP_OK &&
           (s == ESP_OTA_IMG_INVALID || s == ESP_OTA_IMG_ABORTED);
}

// ---------- settings and the last result, in NVS ----------

Preferences prefs;
bool autoOn = false;
int8_t autoHour = 3;  // local hour of the daily check; -1: only after starting
String tried;         // the newest version an automatic update installed
bool annPending = false;  // an update installed: say how it went once it has started (or went back)
bool failToAnnounce = false;  // an automatic update didn't install, until that is announced
Announce announce = nullptr;
bool quietNow = false;  // sleep mode, as the loop last said
String result, detail, latestSeen;
int64_t resultAt = 0;  // UTC seconds

void loadPrefs() {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    prefs.begin("fwupdate", false);
    autoOn = prefs.getBool("auto", false);
    autoHour = prefs.getChar("hour", 3);
    auto str = [](const char* key) { return prefs.isKey(key) ? prefs.getString(key, "") : String(); };
    tried = str("tried");
    annPending = prefs.isKey("ann");
    failToAnnounce = prefs.getBool("annfail", false);
    result = str("res");
    detail = str("det");
    latestSeen = str("lat");
    resultAt = prefs.getLong64("at", 0);
}

// Kept in NVS, so the page still shows what a start-up install did after the restart.
void report(const char* res, const String& det, const String& latest) {
    result = res;
    detail = det;
    latestSeen = latest;
    resultAt = time(nullptr) > 1700000000 ? (int64_t)time(nullptr) : 0;
    prefs.putString("res", result);
    prefs.putString("det", detail);
    prefs.putString("lat", latestSeen);
    prefs.putLong64("at", resultAt);
    Serial.printf("[update] %s %s\n", res, det.c_str());
}

// ---------- the feed ----------

// One GET, kept together so the clients outlive the HTTP client's use of them.
struct Get {
    WiFiClientSecure secure;
    WiFiClient plain;
    HTTPClient http;
    ~Get() { http.end(); }
    int open(const String& url, size_t from = 0) {
        http.setTimeout(15000);
        http.setReuse(false);
        http.useHTTP10(true);  // no chunked encoding: the body is read straight from the connection
        http.setUserAgent("GrokBot-Speaker/" GROKBOT_VERSION);
        bool ok;
        if (url.startsWith("https://")) {
            secure.setCACert(LETSENCRYPT_CAS);  // GitHub Pages: Let's Encrypt, under ISRG Root X1
            secure.setHandshakeTimeout(15);
            ok = http.begin(secure, url);
        } else {
            ok = http.begin(plain, url);
        }
        if (!ok) return -1;
        if (from) http.addHeader("Range", "bytes=" + String((unsigned)from) + "-");
        return http.GET();
    }
};

struct Latest {
    String version, file, sha256;
    size_t size = 0;
};

bool readLatest(Latest& out, String& why) {
    Get g;
    const int code = g.open(String(GROKBOT_FEED_URL) + "latest.json");
    if (code != 200) {
        why = "couldn't read latest.json (" + String(code) + ")";
        return false;
    }
    JsonDocument filter;
    filter["version"] = true;
    filter["esp32s3"]["file"] = true;
    filter["esp32s3"]["size"] = true;
    filter["esp32s3"]["sha256"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, g.http.getStream(), DeserializationOption::Filter(filter))) {
        why = "latest.json isn't valid";
        return false;
    }
    out.version = doc["version"] | "";
    out.file = doc["esp32s3"]["file"] | "";
    out.sha256 = doc["esp32s3"]["sha256"] | "";
    out.sha256.toLowerCase();
    out.size = doc["esp32s3"]["size"] | 0;
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    if (out.version.isEmpty() || out.file.isEmpty() || out.file.indexOf('/') >= 0 || out.sha256.length() != 64 ||
        out.size < 65536 || !slot || out.size > slot->size) {
        why = "latest.json has no file this speaker can take";
        return false;
    }
    return true;
}

enum class Decision { UpToDate, Skip, Install };

Decision decide(const Latest& l) {
    if (compareVersions(l.version.c_str(), GROKBOT_VERSION) <= 0) return Decision::UpToDate;
    // Installed by an automatic update before, and the speaker went back from it: not again by itself.
    if (l.version == tried && wentBack()) return Decision::Skip;
    return Decision::Install;
}

volatile bool writing = false;
volatile int percent = 0;

// Downloads the release into the free slot, checking it as it comes. A stalled download carries on where it
// stopped on a new connection (a range request). Returns why it failed, or "" once it is installed.
String download(const Latest& l, Show show) {
    if (!Update.begin(l.size)) return String("couldn't start: ") + Update.errorString();
    writing = true;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts_ret(&ctx, 0);
    IdScan id;
    uint8_t head[48];
    static uint8_t buf[2048];
    size_t done = 0;
    int shown = -1;
    String why, history;
    const String title = "Updating to v" + l.version;
    for (int connection = 1; done < l.size && why.isEmpty(); connection++) {
        if (connection > 8) {
            why = "the download kept stopping, at " + String((unsigned)done) + " bytes (" + history + ")";
            break;
        }
        if (connection > 1) delay(1000);
        Get g;
        const int code = g.open(String(GROKBOT_FEED_URL) + l.file, done);
        history += (history.isEmpty() ? "" : " ") + String(code);
        if (code != (done == 0 ? 200 : 206)) continue;
        if (g.http.getSize() != (int)(l.size - done)) {
            why = "the download has the wrong size";
            break;
        }
        WiFiClient* stream = g.http.getStreamPtr();
        uint32_t lastData = millis();
        while (done < l.size) {
            const size_t want = l.size - done < sizeof buf ? l.size - done : sizeof buf;
            const size_t n = stream->available() ? stream->readBytes(buf, want) : 0;
            if (n == 0) {
                if (!stream->connected() || millis() - lastData > STALL_MS) break;  // a new connection
                delay(2);
                continue;
            }
            lastData = millis();
            if (done < sizeof head) {
                memcpy(head + done, buf, n < sizeof head - done ? n : sizeof head - done);
                if (done + n >= sizeof head) {
                    why = wrongFile(head, sizeof head);
                    if (why.length()) break;
                }
            }
            id.feed(buf, n);
            mbedtls_sha256_update_ret(&ctx, buf, n);
            if (Update.write(buf, n) != n) {
                why = String("writing failed: ") + Update.errorString();
                break;
            }
            done += n;
            percent = (int)(done * 100ULL / l.size);
            if (show && percent / 5 != shown) {
                shown = percent / 5;
                show(title.c_str(), ("Downloading " + String(percent) + "%  -  keep it plugged in").c_str());
            }
        }
        history += ":" + String((unsigned)done);
    }
    uint8_t digest[32];
    mbedtls_sha256_finish_ret(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    if (why.isEmpty() && done != l.size) why = "the download was incomplete";
    if (why.isEmpty() && hex(digest, 32) != l.sha256) why = "the download didn't match its checksum";
    if (why.isEmpty() && !id.found()) why = "it isn't Grok Bot Speaker firmware";
    if (why.isEmpty() && !Update.end(true)) why = String("installing failed: ") + Update.errorString();
    if (why.length() && Update.isRunning()) Update.abort();
    writing = false;
    return why;
}

// ---------- automatic checks ----------

struct Schedule {
    bool checkedSinceStart = false;
    int checkedDay = -1;
    // Once after starting, then once a day during `hour`; `now` is a check asked for on the page.
    bool due(bool enabled, int hour, uint32_t uptime, int localHour, int day, bool now) {
        const bool inHour = hour >= 0 && localHour == hour;
        if (now) {
            checkedSinceStart = true;
            if (inHour) checkedDay = day;
            return true;
        }
        if (!enabled || uptime < START_CHECK_MS) return false;
        if (inHour && day != checkedDay) {
            checkedDay = day;
            checkedSinceStart = true;
            return true;
        }
        if (!checkedSinceStart) {
            checkedSinceStart = true;
            if (inHour) checkedDay = day;
            return true;
        }
        return false;
    }
} schedule;

volatile bool checkAsked = false;  // "Check now" on the page
volatile bool checking = false;    // the check task is running
volatile bool checkDone = false;   // and has finished: its result is below
bool checkOk = false;
Latest checked;
String checkWhy;
String installWhenIdle;  // a newer version found, to install once nothing is going on

// A short task, so the TLS handshake doesn't hold up the light, the button and the microphone. It waits its turn
// with the calendar fetch and the key check (one background HTTPS request at a time).
void checkTask(void*) {
    {
        net::Guard g;
        Latest l;
        String why;
        checkOk = readLatest(l, why);
        checked = l;
        checkWhy = why;
    }
    checkDone = true;
    vTaskDelete(nullptr);
}

// Installed: once it has proved itself the speaker says so (or that it went back).
void noteInstalled(const String& version) {
    annPending = true;
    prefs.putString("ann", version);
}

bool saidStarting = false;  // "I'm updating", for an upload: if it then fails, the speaker says so

void sayStarting(const String& version) {
    saidStarting = !quietNow && announce && announce(Event::Starting, version);
}

// An upload that failed after the speaker said it was updating: it says it didn't install (in RAM: no restart).
void uploadFailed() {
    if (saidStarting) failToAnnounce = true;
    saidStarting = false;
}

void restartToInstall(const String& version, Show show) {
    sayStarting(version);
    prefs.putString("pending", version);
    report("restarting", "to install v" + version, version);
    if (show) show(("Updating to v" + version).c_str(), "Restarting to install it");
    delay(300);
    ESP.restart();
}

// ---------- the page ----------

WebServer* srv = nullptr;
Show pageShow = nullptr;
bool uploadOk = false, first = false;
IdScan uploadId;
size_t uploadSize = 0;
String uploadError;
uint32_t restartAt = 0;

String statusJson() {
    loadPrefs();
    const esp_partition_t* running = esp_ota_get_running_partition();
    JsonDocument d;
    d["board"] = "Waveshare ESP32-S3-AUDIO-Board";
    d["version"] = GROKBOT_VERSION;
    d["slot"] = running ? running->label : "?";
    d["trial"] = onTrial();
    d["wentBack"] = wentBack();
    d["auto"] = autoOn;
    d["hour"] = autoHour;
    d["checking"] = (bool)checking || (bool)checkAsked;
    if (installWhenIdle.length()) d["waiting"] = installWhenIdle;
    if (writing) d["installing"] = (int)percent;
    if (result.length()) {
        d["result"] = result;
        d["detail"] = detail;
        d["latest"] = latestSeen;
        if (resultAt && time(nullptr) > 1700000000) d["ago"] = (long)(time(nullptr) - resultAt);
    }
    String s;
    serializeJson(d, s);
    return s;
}

void sendPage() {
    JsonDocument b;
    b["version"] = GROKBOT_VERSION;
    b["feed"] = GROKBOT_FEED_URL;
    b["id"] = ID_TEXT;
    String info;
    serializeJson(b, info);
    srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
    srv->send(200, "text/html", "");
    srv->sendContent_P(FIRMWARE_PAGE_A);
    srv->sendContent(info);
    srv->sendContent_P(FIRMWARE_PAGE_B);
    srv->sendContent("");
}

void upload() {
    HTTPUpload& up = srv->upload();
    if (up.status == UPLOAD_FILE_START) {
        Serial.printf("[update] receiving %s\n", up.filename.c_str());
        // Free the speaker and the network for the upload; the music carries on by itself if it fails.
        if (grok::active()) grok::end();
        music::suspend();
        if (intercom::call() != intercom::Call::None) intercom::hangUp();
        saidStarting = false;
        if (!writing && !restartAt) sayStarting("");
        uploadOk = false;
        first = true;
        uploadId = IdScan();
        uploadError = "";
        uploadSize = srv->arg("size").toInt();
        percent = 0;
        if (writing || restartAt) uploadError = "another update is already running";
        else if (!Update.begin(UPDATE_SIZE_UNKNOWN)) uploadError = "there isn't room for it on this device";
        else writing = true;
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (first) {
            first = false;
            const String why = wrongFile(up.buf, up.currentSize);
            if (why.length() && uploadError.isEmpty()) {
                uploadError = why;
                Update.abort();
            }
        }
        if (uploadError.isEmpty() && Update.isRunning()) {
            uploadId.feed(up.buf, up.currentSize);
            if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                uploadError = String("writing it failed (") + Update.errorString() + ")";
                Update.abort();
            }
            if (uploadSize) {
                const int p = (int)(up.totalSize * 100ULL / uploadSize);
                if (pageShow && p / 5 != percent / 5)
                    pageShow("Updating", ("Installing " + String(p) + "%  -  keep it plugged in").c_str());
                percent = p;
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (uploadError.isEmpty() && !uploadId.found()) {
            uploadError = "This is firmware for something else, not Grok Bot Speaker.";
            Update.abort();
        }
        uploadOk = uploadError.isEmpty() && Update.end(true);
        if (!uploadOk && uploadError.isEmpty()) uploadError = String("it couldn't be installed (") + Update.errorString() + ")";
        writing = false;
        Serial.printf("[update] %s (%u bytes)\n", uploadOk ? "installed, restarting" : uploadError.c_str(),
                      (unsigned)up.totalSize);
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (Update.isRunning()) Update.abort();
        writing = false;
        uploadError = "the upload was interrupted";
        Serial.println("[update] upload interrupted");
        uploadFailed();
    }
}

void uploadDone() {
    if (uploadOk) {
        noteInstalled("");  // the new version says its own number
        srv->send(200, "text/plain", "ok");
        if (pageShow) pageShow("Updated", "Restarting into the new version");
        restartAt = millis() | 1;
    } else {
        uploadFailed();
        srv->send(500, "text/plain", uploadError.length() ? uploadError : String("no file was received"));
        if (pageShow) pageShow("Update failed", "Nothing was changed");
    }
}

}  // namespace

void installPending(Show show) {
    loadPrefs();
    if (!prefs.isKey("pending")) return;
    const String version = prefs.getString("pending", "");
    // Cleared first, so an install that crashes isn't tried at every start.
    prefs.remove("pending");
    schedule.checkedSinceStart = true;  // whatever happens, this start doesn't check again by itself
    const String title = "Updating to v" + version;
    show(title.c_str(), "Connecting to WiFi");
    WiFi.mode(WIFI_STA);
    WiFi.begin();
    for (int i = 0; i < 120 && WiFi.status() != WL_CONNECTED; i++) delay(250);
    if (WiFi.status() != WL_CONNECTED) return report("download_error", "no WiFi when it started", version);
    // The certificate check needs the date.
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    for (int i = 0; i < 80 && time(nullptr) < 1700000000; i++) delay(250);
    if (time(nullptr) < 1700000000) return report("download_error", "no time to check the certificate with", version);
    show(title.c_str(), "Checking the release");
    Latest l;
    String why;
    if (!readLatest(l, why)) {
        failToAnnounce = true;
        prefs.putBool("annfail", true);
        return report("feed_error", why, version);
    }
    if (decide(l) != Decision::Install) return report("up_to_date", "nothing newer to install", l.version);
    why = download(l, show);
    if (why.length()) {
        show(title.c_str(), "It didn't install. Carrying on with this version");
        failToAnnounce = true;
        prefs.putBool("annfail", true);
        return report("download_error", why, l.version);
    }
    // Installed: if it goes back, this version isn't installed again by itself.
    tried = l.version;
    prefs.putString("tried", tried);
    noteInstalled(l.version);
    report("installed", "v" + l.version, l.version);
    show(("Installed v" + l.version).c_str(), "Restarting into it");
    delay(500);
    ESP.restart();
}

void addRoutes(WebServer& server, Show show) {
    loadPrefs();
    srv = &server;
    pageShow = show;
    server.on("/firmware", HTTP_GET, sendPage);
    server.on("/firmware", HTTP_POST, uploadDone, upload);
    server.on("/firmware/status", HTTP_GET, [] { srv->send(200, "application/json", statusJson()); });
    // ?auto=0|1&hour=-1..23 sets automatic updates; ?check=1 checks now (and installs a newer release).
    server.on("/firmware/auto", HTTP_POST, [] {
        loadPrefs();
        if (srv->hasArg("auto")) {
            autoOn = srv->arg("auto") == "1";
            prefs.putBool("auto", autoOn);
        }
        if (srv->hasArg("hour")) {
            const long h = srv->arg("hour").toInt();
            if (h >= -1 && h <= 23) {
                autoHour = (int8_t)h;
                prefs.putChar("hour", autoHour);
            }
        }
        if (srv->hasArg("check")) checkAsked = true;
        srv->send(200, "application/json", statusJson());
    });
    // WiFiManager's own update page and its upload: the checked handlers instead.
    server.on("/update", HTTP_GET, [] {
        srv->sendHeader("Location", "/firmware");
        srv->send(302, "text/plain", "");
    });
    server.on("/u", HTTP_POST, uploadDone, upload);
}

bool updating() { return writing; }

void setAnnounce(Announce a) { announce = a; }

String summary() {
    loadPrefs();
    const esp_partition_t* running = esp_ota_get_running_partition();
    String s = "Firmware version " GROKBOT_VERSION ", running from program slot " +
               String(running ? running->label : "?") + " of two.";
    if (onTrial()) s += " This version is new and on trial: it keeps itself after two minutes online.";
    if (wentBack()) s += " The last update didn't work, so it went back to this version.";
    s += autoOn ? " Automatic updates are on" + (autoHour >= 0 ? ", checking daily at " + String(autoHour) + ":00." : String(", checking after each start."))
                : String(" Automatic updates are off (they can be turned on in the settings menu, Update firmware).");
    if (result.length()) s += " Last update result: " + result + (detail.length() ? " (" + detail + ")" : String("")) + ".";
    return s;
}

void loop(bool working, bool idle, bool quiet, Show show) {
    loadPrefs();
    quietNow = quiet;
    if (restartAt && (int32_t)(millis() - restartAt) >= 1500) {
        Serial.println("[update] restarting into the new firmware");
        Serial.flush();
        ESP.restart();
    }

    // A new version on trial: keep it once it works, go back when it hasn't in time.
    static bool decided = false;
    if (!decided) {
        if (!onTrial()) {
            decided = true;
        // GROKBOT_TEST_NO_CONFIRM: a test build that never keeps itself, to try going back.
#ifndef GROKBOT_TEST_NO_CONFIRM
        } else if (working && millis() >= TRIAL_MIN_MS) {
#else
        } else if (false) {
#endif
            esp_ota_mark_app_valid_cancel_rollback();
            Serial.println("[update] this version works: keeping it");
            decided = true;
        } else if (millis() >= TRIAL_MS && !writing) {
            Serial.println("[update] this version didn't get going: back to the previous one");
            report("went_back", "v" GROKBOT_VERSION " didn't get going in " + String(TRIAL_MS / 60000) + " minutes",
                   GROKBOT_VERSION);
            Serial.flush();
            esp_ota_mark_app_invalid_rollback_and_reboot();
        }
    }

    // Say how an update went: once this version has proved itself (or the speaker went back to the previous one),
    // nothing else is going on and sleep mode is over.
    if (decided && announce && idle && !quiet && !writing && !restartAt) {
        if (annPending) {
            const bool back = wentBack();
            if (announce(back ? Event::WentBack : Event::Done, GROKBOT_VERSION)) {
                annPending = false;
                prefs.remove("ann");
            }
        } else if (failToAnnounce) {
            if (announce(Event::Failed, GROKBOT_VERSION)) {
                failToAnnounce = false;
                prefs.remove("annfail");
            }
        }
    }

    // A check that finished.
    if (checkDone) {
        checkDone = false;
        checking = false;
        if (!checkOk) {
            report("feed_error", checkWhy, "");
        } else {
            switch (decide(checked)) {
                case Decision::UpToDate: report("up_to_date", "v" GROKBOT_VERSION " is the latest", checked.version); break;
                case Decision::Skip:
                    report("skipped", "v" + checked.version + " went back after an automatic update", checked.version);
                    break;
                case Decision::Install: installWhenIdle = checked.version; break;
            }
        }
    }
    if (installWhenIdle.length() && idle && !writing && !restartAt) restartToInstall(installWhenIdle, show);

    // Time for a check? Not while an update is written or waits, a new version is on trial, or offline.
    if (checking || installWhenIdle.length() || writing || restartAt) return;
    const time_t now = time(nullptr);
    if (!checkAsked && !autoOn) return;
    if (WiFi.status() != WL_CONNECTED || now < 1700000000) return;
    if (!decided) {
        if (checkAsked) {
            checkAsked = false;
            report("skipped", "not while a new version is on trial", "");
        }
        return;
    }
    struct tm lt;
    localtime_r(&now, &lt);
    const bool asked = checkAsked;
    checkAsked = false;
    if (!schedule.due(autoOn, autoHour, millis(), lt.tm_hour, lt.tm_yday, asked)) return;
    checking = true;
    if (xTaskCreatePinnedToCore(checkTask, "fwcheck", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
        checking = false;
        report("feed_error", "no memory to check", "");
    }
}

}  // namespace firmware

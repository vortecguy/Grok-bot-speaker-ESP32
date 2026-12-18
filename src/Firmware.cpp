#include "Firmware.h"

#include <ArduinoJson.h>
#include <Update.h>

#include "FirmwareHtml.h"
#include "Grok.h"
#include "Intercom.h"
#include "Light.h"
#include "Music.h"

namespace firmware {

namespace {

// Where the page finds the newest release: latest.json and the update file, on the project site.
#ifndef GROKBOT_FEED_URL
#define GROKBOT_FEED_URL "https://vortecguy.github.io/Grok-bot-speaker-ESP32/firmware/"
#endif

// Every Grok Bot Speaker firmware carries this text (this file uses it, so it is in the image); an upload without
// it is refused before the device restarts into it. Its first character appears only once in it, which keeps the
// streaming search below simple.
#define ID_PREFIX "GROKBOT-SPEAKER-FIRMWARE-ID:"
constexpr size_t ID_LEN = sizeof(ID_PREFIX) - 1;

WebServer* srv = nullptr;
bool busy = false;
bool ok = false;
bool first = false;
size_t idMatched = 0;  // how much of ID_PREFIX the bytes so far end with (ID_LEN once found)
String error;
uint32_t restartAt = 0;

// From the first bytes: an ESP32-S3 application image (0xE9, chip id 9 at byte 12, the app descriptor's magic
// at byte 32). Returns why not, or "" when it looks right.
String wrongFile(const uint8_t* b, size_t n) {
    if (n < 36) return "The file is too short to be firmware.";
    const bool app = b[0] == 0xe9 && b[32] == 0x32 && b[33] == 0x54 && b[34] == 0xcd && b[35] == 0xab;
    const uint16_t chip = b[12] | (b[13] << 8);
    if (b[0] == 0xe9 && !app && chip == 9)
        return "This is the complete image for the first install over USB. For an update here, use "
               "grokbot-speaker-<version>-update.bin.";
    if (!app) return "This isn't a firmware file. Use grokbot-speaker-<version>-update.bin.";
    if (chip != 9) return "This firmware is for a different chip, not this speaker's ESP32-S3.";
    return "";
}

void scanForId(const uint8_t* b, size_t n) {
    for (size_t i = 0; i < n && idMatched < ID_LEN; i++) {
        if (b[i] == (uint8_t)ID_PREFIX[idMatched]) idMatched++;
        else idMatched = b[i] == (uint8_t)ID_PREFIX[0] ? 1 : 0;
    }
}

void sendPage() {
    JsonDocument b;
    b["board"] = "Waveshare ESP32-S3-AUDIO-Board";
    b["version"] = GROKBOT_VERSION;
    b["feed"] = GROKBOT_FEED_URL;
    b["id"] = ID_PREFIX;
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
        // Free the speaker and the network for the upload; music carries on by itself if the update fails.
        grok::end();
        music::suspend();
        if (intercom::call() != intercom::Call::None) intercom::hangUp();
        busy = true;
        ok = false;
        first = true;
        idMatched = 0;
        error = "";
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) error = "there isn't room for it on this device";
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (first) {
            first = false;
            const String why = wrongFile(up.buf, up.currentSize);
            if (why.length()) {
                error = why;
                Update.abort();
            }
        }
        light::show(light::State::Setup);  // blue blinking while it installs (the loop waits for the upload)
        if (error.isEmpty() && Update.isRunning()) {
            scanForId(up.buf, up.currentSize);
            if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                error = String("writing it failed (") + Update.errorString() + ")";
                Update.abort();
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (error.isEmpty() && idMatched < ID_LEN) {
            error = "This is firmware for something else, not a Grok Bot Speaker.";
            Update.abort();
        }
        ok = error.isEmpty() && Update.end(true);
        if (!ok && error.isEmpty()) error = String("it couldn't be installed (") + Update.errorString() + ")";
        busy = false;
        Serial.printf("[update] %s (%u bytes)\n", ok ? "installed, restarting" : error.c_str(), (unsigned)up.totalSize);
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        busy = false;
        error = "the upload was interrupted";
        Serial.println("[update] upload interrupted");
    }
}

void done() {
    if (ok) {
        srv->send(200, "text/plain", "ok");
        restartAt = millis() + 1500;
        if (!restartAt) restartAt = 1;
    } else {
        srv->send(500, "text/plain", error.length() ? error : String("no file was received"));
    }
}

}  // namespace

void addRoutes(WebServer& server) {
    srv = &server;
    server.on("/firmware", HTTP_GET, sendPage);
    server.on("/firmware", HTTP_POST, done, upload);
    // WiFiManager's own update page and its upload: the same checked handlers instead.
    server.on("/update", HTTP_GET, [] {
        srv->sendHeader("Location", "/firmware");
        srv->send(302, "text/plain", "");
    });
    server.on("/u", HTTP_POST, done, upload);
}

bool updating() { return busy; }

void loop() {
    if (restartAt && (int32_t)(millis() - restartAt) >= 0) {
        Serial.println("[update] restarting into the new firmware");
        Serial.flush();
        ESP.restart();
    }
}

}  // namespace firmware

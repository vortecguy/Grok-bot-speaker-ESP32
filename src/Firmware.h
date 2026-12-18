// Firmware updates over WiFi, from the settings page: "Update firmware" in its menu opens /firmware, which shows this
// speaker's version, checks the project site for a newer release (docs/firmware/latest.json, written by
// tools/make-release.sh) and installs it with one button, or takes a file picked by hand. The browser downloads the
// file and checks its size and SHA-256; the device checks that it is Grok Bot Speaker firmware for the ESP32-S3
// before it restarts into it. Settings are kept.
#pragma once

#include <WebServer.h>

namespace firmware {

// Registers /firmware (the page and the upload). Also takes over WiFiManager's own /update and /u, which would
// install any file unchecked. Call from WiFiManager's web server callback, before its own routes are added.
void addRoutes(WebServer& server);
bool updating();  // an upload is being written
void loop();      // restarts the device shortly after a successful update

}  // namespace firmware

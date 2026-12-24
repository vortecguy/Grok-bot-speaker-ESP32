// Firmware updates over WiFi, by hand from the settings page or by themselves.
//
// "Update firmware" in the settings menu opens /firmware. It shows this device's version, checks the project site
// for a newer release (firmware/latest.json on GitHub Pages, published with each release) and installs it with one
// button, or takes a file picked by hand. It also turns automatic updates on and off.
//
// The flash has two program slots (app0 and app1). An update is written into the slot that isn't running, checked
// (an ESP32-S3 app image carrying this firmware's ID text, and for a download its size and SHA-256), and the device
// restarts into it. A new version starts on trial: if it crashes before it has proved itself, the bootloader goes
// back to the previous one, and if it hasn't within 10 minutes (online for 2 minutes), it goes back itself.
// Settings are kept either way.
//
// Automatic updates (off until turned on, on the page): a check once after starting and once a day at the hour
// set. A newer release is installed when nothing is going on (no conversation, music, call or alarm): the device
// notes it and restarts, then downloads it early in the next start-up, before the audio and Grok take their
// memory. A release that went back after an automatic update isn't tried again; a newer one is.
//
// The speaker says what happens (see Announce): before it restarts to install, and once the new version has
// proved itself (or went back, or a download failed). In sleep mode it says nothing before, and what happened once
// sleep mode is over.
#pragma once

#include <Arduino.h>
#include <WebServer.h>

namespace firmware {

// Tells what an update is doing while it installs (a title and a line under it): the speaker blinks its light
// blue and logs it, as it has no screen.
using Show = void (*)(const char* title, const char* line);

// What the speaker should say about an update. Starting: it is about to install (the call returns once it has
// been said). Done: `version` installed and works. Failed: an automatic update didn't install. WentBack: the new
// version didn't work. Returns false if it can't be said now (it is tried again later).
enum class Event : uint8_t { Starting, Done, Failed, WentBack };
using Announce = bool (*)(Event e, const String& version);
void setAnnounce(Announce a);

// From setup(), once the light works and before the rest starts: installs the release an automatic update
// restarted for, while the most memory is free. Restarts into it when it installs; returns otherwise (WiFi may
// then be up already).
void installPending(Show show);

// Registers /firmware (the page, the upload, /firmware/status and /firmware/auto). Also takes over WiFiManager's
// own /update and /u, which would install any file unchecked. Call from WiFiManager's web server callback.
void addRoutes(WebServer& server, Show show);

bool updating();  // an upload is being written

// From the main loop. working: this version is doing its job (online), which confirms a version on trial.
// idle: nothing is going on that a restart would cut off. quiet: sleep mode, so nothing is announced.
void loop(bool working, bool idle, bool quiet, Show show);

// For Grok's device_info tool: the slot, the trial, automatic updates and the last result, in a sentence or two.
String summary();

}  // namespace firmware

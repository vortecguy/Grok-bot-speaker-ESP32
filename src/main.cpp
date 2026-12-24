// Grok Bot Speaker: a "Hey Grok" voice assistant on the Waveshare ESP32-S3-AUDIO-Board, with a button and a
// status light instead of a screen.
//
// Start-up: no saved WiFi -> setup hotspot "GrokBot-xxxxxx" (WiFiManager). Once online, the xAI API key is pasted
// on the device's own settings page ("sign in"), at http://<ip>/ and http://grokbot-<name>.local/ (also
// http://grokbot.local/ when no other device has it).
//
// Buttons, along the board from the power end: RESET, BOOT, K3, K2, K1. K3 (or BOOT) is the talk button: tap to
// talk (while Grok talks: stop it and listen; also stops a ringing alarm, hangs up a drop-in and sends a recording
// announcement). Hold 1 s hangs up, or with nothing to hang up pauses the music. Double tap mutes/unmutes the
// microphone. Hold 6 s reopens the setup hotspot.
// K2 turns the volume up, K1 down.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WiFiManager.h>
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include <mdns.h>
#include <time.h>

#include "Assistant.h"
#include "Audio.h"
#include "Calendar.h"
#include "Config.h"
#include "Echo.h"
#include "Expander.h"
#include "Firmware.h"
#include "Grok.h"
#include "Home.h"
#include "Intercom.h"
#include "Button.h"
#include "Light.h"
#include "Memory.h"
#include "Notices.h"
#include "Music.h"
#include "NetLock.h"
#include "RootCAs.h"
#include "Sleep.h"
#include "Wake.h"

// 16 KB for loop(): TLS for the key check needs it.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

WiFiManager wm;
String apName;
String hotspotId;   // six hex digits from the MAC address, as in the hotspot's name
String mdnsHost;    // the name this device answers to on the network, without ".local"
bool shortName = false;  // also answering to grokbot.local

bool portalByUser = false;  // the hotspot was opened on purpose (long press / no WiFi saved)
bool online = false;        // onConnected() has run for the current connection

enum class KeyState : uint8_t { Unknown, Ok, Rejected };
KeyState keyState = KeyState::Unknown;
bool keyCheckPending = false;
uint32_t micLogUntil = 0;  // serial "m": log the microphone level until then


// ---- Settings page ---------------------------------------------------------------------------------------------
WiFiManagerParameter pIntro(
    "<p><b>Sign in to Grok:</b> open <a href='https://console.x.ai' target='_blank'>console.x.ai</a>, go to "
    "<i>API Keys</i>, create a key and paste it below. It is kept on this device only and sent only to "
    "api.x.ai. Usage is billed to that xAI account.</p>");
WiFiManagerParameter pKey("key", "xAI API key", "", 160, "type='password' placeholder='leave blank to keep the saved key'");
WiFiManagerParameter pSignOut("signout", "Sign out: type 1 to remove the saved key", "", 1);
WiFiManagerParameter pName("name", "Agent name", "", 24);
WiFiManagerParameter pVoice("voice", "Voice (ara, eve, rex, sal, leo, ...)", "", 16);
WiFiManagerParameter pPersona("persona", "Extra instructions for Grok (optional)", "", 300);
WiFiManagerParameter pFollow("follow", "Discussion mode: keep listening this many seconds after an answer (0 = off)", "", 2);
WiFiManagerParameter pWake("wake", "Listen for \"Hey Grok\" (1 = yes; heard on the device only)", "", 1);
WiFiManagerParameter pChimes("chimes", "Tones when listening starts and ends (1 = yes)", "", 1);
WiFiManagerParameter pBarge("barge", "Talk over Grok to interrupt it (1 = yes)", "", 1);
WiFiManagerParameter pSearch("search", "Let Grok search the web and X (1 = yes)", "", 1);
WiFiManagerParameter pVol("vol", "Speaker volume %", "", 3);
WiFiManagerParameter pLocation("loc", "Your town and state or country, e.g. Dallas, Texas (for weather and local questions)", "", 60);
WiFiManagerParameter pForget("forget", "Erase what Grok remembers (saved facts and the last conversation): type 1", "", 1);
WiFiManagerParameter pTz("tz", "Time zone (POSIX). US Central = CST6CDT,M3.2.0,M11.1.0; Eastern = EST5EDT,M3.2.0,M11.1.0", "", 63);
WiFiManagerParameter pH24("h24", "24-hour clock (1 = yes)", "", 1);
WiFiManagerParameter pCalIntro(
    "<hr><p><b>Calendar:</b> in Google Calendar on a computer, open Settings, pick the calendar under "
    "<i>Settings for my calendars</i>, and copy <i>Secret address in iCal format</i>. Grok Bot reads it every "
    "10 minutes and announces meetings before they start.</p>");
WiFiManagerParameter pCal("cal", "Calendar secret iCal address (blank keeps the saved one; - removes it)", "", 300,
                          "type='password'");
WiFiManagerParameter pLead("lead", "Announce meetings this many minutes before (0 = off)", "", 2);
WiFiManagerParameter pSleepIntro(
    "<hr><p><b>Sleep mode:</b> the hours you sleep. Meanwhile the speaker keeps quiet (no meeting alerts or update "
    "announcements, the light off); timers and reminders still ring. Say <i>I'm going to bed</i> to start it early "
    "and <i>good morning</i> (or tap the button) to end it. Leave both blank for none.</p>");
WiFiManagerParameter pSleepFrom("slpfrom", "Sleep from (e.g. 22:00)", "", 5);
WiFiManagerParameter pSleepTo("slpto", "Until (e.g. 7:00)", "", 5);
WiFiManagerParameter pHaIntro(
    "<hr><p><b>Smart home (Home Assistant):</b> the address you open Home Assistant at, and a long-lived access "
    "token (your Home Assistant profile, <i>Security</i> tab, <i>Create token</i>). Grok controls the devices "
    "exposed to Assist (Settings &gt; Voice assistants &gt; Expose); Smart Life devices come in through Home "
    "Assistant's Tuya integration.</p>");
WiFiManagerParameter pHaUrl("haurl", "Home Assistant address, e.g. http://homeassistant.local:8123", "", 100);
WiFiManagerParameter pHaToken("hatok", "Home Assistant access token (blank keeps the saved one; - removes it)", "",
                              300, "type='password'");
WiFiManagerParameter pIcIntro(
    "<hr><p><b>Drop-in and announcements:</b> give each Grok Bot in your home a name and the same house code (any "
    "phrase you like, the longer the better). Only devices with that code can drop in or announce; everything stays "
    "on your network and is encrypted with it.</p>");
WiFiManagerParameter pDevName("devname", "This device's name, e.g. Kitchen", "", 24);
WiFiManagerParameter pHouse("house", "House code (blank keeps the saved one; - removes it and turns drop-in off)", "",
                            64, "type='password'");
WiFiManagerParameter pDropIn("dropin", "Let the others drop in on this device (1 = yes)", "", 1);
WiFiManagerParameter pMusicIntro(
    "<hr><p><b>YouTube Music:</b> the address of the music bridge on your home cluster and this speaker's token "
    "(see bridge/README.md). Each speaker's token picks the YouTube account it plays from.</p>");
WiFiManagerParameter pMusicUrl("musurl", "Music bridge address, e.g. http://10.0.0.20:30480 (http only)", "", 100);
WiFiManagerParameter pMusicTok("mustok", "Music token (blank keeps the saved one; - removes it)", "", 64,
                               "type='password'");

void setNum(WiFiManagerParameter& p, int v) {
    char b[8];
    snprintf(b, sizeof b, "%d", v);
    p.setValue(b, p.getValueLength());
}

void fillParams() {
    pKey.setValue("", pKey.getValueLength());
    pSignOut.setValue("", 1);
    pName.setValue(config.agentName.c_str(), pName.getValueLength());
    pVoice.setValue(config.voice.c_str(), pVoice.getValueLength());
    pPersona.setValue(config.persona.c_str(), pPersona.getValueLength());
    setNum(pFollow, config.followUpSec);
    setNum(pWake, config.wakeWord);
    setNum(pChimes, config.chimes);
    setNum(pSearch, config.webSearch);
    setNum(pBarge, config.bargeIn);
    setNum(pVol, config.volume);
    pLocation.setValue(config.location.c_str(), pLocation.getValueLength());
    pForget.setValue("", 1);
    pTz.setValue(config.timezone.c_str(), pTz.getValueLength());
    setNum(pH24, config.use24h);
    pCal.setValue("", pCal.getValueLength());  // secrets are never echoed into the page
    setNum(pLead, config.meetingLeadMin);
    pSleepFrom.setValue(sleepmode::timeText(config.sleepFrom).c_str(), pSleepFrom.getValueLength());
    pSleepTo.setValue(sleepmode::timeText(config.sleepTo).c_str(), pSleepTo.getValueLength());
    pHaUrl.setValue(config.haUrl.c_str(), pHaUrl.getValueLength());
    pMusicUrl.setValue(config.musicUrl.c_str(), pMusicUrl.getValueLength());
    pMusicTok.setValue("", pMusicTok.getValueLength());
    pHaToken.setValue("", pHaToken.getValueLength());
    pDevName.setValue(config.deviceName.c_str(), pDevName.getValueLength());
    pHouse.setValue("", pHouse.getValueLength());
    setNum(pDropIn, config.allowDropIn);
}

// This device's name for drop-in: the one set, or "Grok Bot" and the end of its MAC address.
String deviceName() {
    if (config.deviceName.length()) return config.deviceName;
    char id[6];
    snprintf(id, sizeof id, "%04x", (unsigned)((ESP.getEfuseMac() >> 32) & 0xFFFF));
    return String("Grok Bot ") + id;
}

// This device's own name on the network, so several Grok Bots don't all claim grokbot.local: "grokbot-" and the
// device name made safe for DNS ("Kitchen" -> grokbot-kitchen), or the hotspot's six characters until it has a name.
String hostName() {
    String s;
    for (char c : config.deviceName) {
        c = tolower((unsigned char)c);
        if (isalnum((unsigned char)c)) s += c;
        else if (s.length() && s[s.length() - 1] != '-') s += '-';
    }
    while (s.endsWith("-")) s.remove(s.length() - 1);
    if (s.length() > 40) s.remove(40);
    while (s.endsWith("-")) s.remove(s.length() - 1);
    return "grokbot-" + (s.length() ? s : hotspotId);
}

// mDNS under hostName(), and grokbot.local as well when nothing else on the network answers to it (a home with
// one Grok Bot keeps the short address). Run when the device comes online and when its name changes.
void startMdns() {
    MDNS.end();
    shortName = false;
    mdnsHost = hostName();
    if (!MDNS.begin(mdnsHost.c_str())) {
        Serial.println("[mdns] failed to start");
        return;
    }
    MDNS.addService("http", "tcp", 80);
    esp_ip4_addr_t other;
    if (mdns_query_a("grokbot", 1500, &other) == ESP_OK) {
        Serial.printf("[mdns] %s.local (grokbot.local is taken by " IPSTR ")\n", mdnsHost.c_str(), IP2STR(&other));
        return;
    }
    mdns_ip_addr_t self = {};
    self.addr.type = ESP_IPADDR_TYPE_V4;
    self.addr.u_addr.ip4.addr = (uint32_t)WiFi.localIP();
    shortName = mdns_delegate_hostname_add("grokbot", &self) == ESP_OK;
    Serial.printf("[mdns] %s.local%s\n", mdnsHost.c_str(), shortName ? " and grokbot.local" : "");
}

void applyIntercom() { intercom::configure(deviceName(), config.houseCode, config.allowDropIn); }

bool intercomBusy() {
    return intercom::call() != intercom::Call::None || intercom::recording() != intercom::Rec::None ||
           intercom::playingAnnouncement();
}

int clampInt(const char* s, int lo, int hi, int fallback) {
    if (!s || !*s) return fallback;
    const int v = atoi(s);
    return v < lo ? lo : v > hi ? hi : v;
}

void applyMic() {
    audio::setMic(!config.muted);
    wake::setEnabled(!config.muted);
    wake::setDetect(config.wakeWord);
}

void onSaveParams() {
    String key = pKey.getValue();
    key.trim();
    if (key.length()) {
        config.apiKey = key;
        keyState = KeyState::Unknown;
        keyCheckPending = true;
    }
    if (!strcmp(pSignOut.getValue(), "1")) {
        config.apiKey = "";
        keyState = KeyState::Unknown;
        grok::end();
    }
    String name = pName.getValue();
    name.trim();
    config.agentName = name.length() ? name : "Grok";
    String voice = pVoice.getValue();
    voice.trim();
    voice.toLowerCase();
    config.voice = voice.length() ? voice : "ara";
    config.persona = pPersona.getValue();
    config.followUpSec = clampInt(pFollow.getValue(), 0, 60, config.followUpSec);
    config.wakeWord = clampInt(pWake.getValue(), 0, 1, config.wakeWord);
    config.chimes = clampInt(pChimes.getValue(), 0, 1, config.chimes);
    config.webSearch = clampInt(pSearch.getValue(), 0, 1, config.webSearch);
    config.bargeIn = clampInt(pBarge.getValue(), 0, 1, config.bargeIn);
    config.volume = clampInt(pVol.getValue(), 0, 100, config.volume);
    String loc = pLocation.getValue();
    loc.trim();
    config.location = loc;
    if (!strcmp(pForget.getValue(), "1")) memory::eraseAll();
    String tz = pTz.getValue();
    tz.trim();
    if (tz.length()) config.timezone = tz;
    config.use24h = clampInt(pH24.getValue(), 0, 1, config.use24h);
    String cal = pCal.getValue();
    cal.trim();
    if (cal == "-") config.calendarUrl = "";
    else if (cal.length()) config.calendarUrl = cal;
    config.meetingLeadMin = clampInt(pLead.getValue(), 0, 60, config.meetingLeadMin);
    // Both times, or neither: blank (or unreadable) clears them.
    {
        const int from = sleepmode::parseTime(pSleepFrom.getValue()), to = sleepmode::parseTime(pSleepTo.getValue());
        const bool both = from >= 0 && to >= 0 && from != to;
        config.sleepFrom = both ? from : -1;
        config.sleepTo = both ? to : -1;
        sleepmode::configure(config.sleepFrom, config.sleepTo);
    }
    String haUrl = pHaUrl.getValue();
    haUrl.trim();
    config.haUrl = haUrl;
    String haTok = pHaToken.getValue();
    haTok.trim();
    if (haTok == "-") config.haToken = "";
    else if (haTok.length()) config.haToken = haTok;
    String devName = pDevName.getValue();
    devName.trim();
    const bool renamed = devName != config.deviceName;
    config.deviceName = devName;
    String house = pHouse.getValue();
    house.trim();
    if (house == "-") config.houseCode = "";
    else if (house.length()) config.houseCode = house;
    config.allowDropIn = clampInt(pDropIn.getValue(), 0, 1, config.allowDropIn);
    String musUrl = pMusicUrl.getValue();
    musUrl.trim();
    config.musicUrl = musUrl;
    String musTok = pMusicTok.getValue();
    musTok.trim();
    if (musTok == "-") config.musicToken = "";
    else if (musTok.length()) config.musicToken = musTok;
    config.save();
    music::configure(config.musicUrl, config.musicToken);
    applyIntercom();
    calendar::setUrl(config.calendarUrl);
    home::configure(config.haUrl, config.haToken);

    audio::setVolume(config.volume);
    applyMic();
    setenv("TZ", config.timezone.c_str(), 1);
    tzset();
    if (renamed) {
        WiFi.setHostname(hostName().c_str());  // the router sees it at the next DHCP renewal
        if (online) startMdns();
    }
    fillParams();  // never echo the key back into the page
    Serial.println("[setup] settings saved");
}

// ---- Grok -------------------------------------------------------------------------------------------------------

// Asks xAI about the key (GET /v1/api-key): the "signed in" check.
KeyState checkKey(const String& key) {
    net::Guard g;  // one background HTTPS request at a time
    WiFiClientSecure tls;
    tls.setCACert(ROOT_CAS);
    HTTPClient http;
    http.setTimeout(8000);
    if (!http.begin(tls, "https://api.x.ai/v1/api-key")) return KeyState::Unknown;
    http.addHeader("Authorization", "Bearer " + key);
    const int code = http.GET();
    http.end();
    Serial.printf("[grok] key check: HTTP %d\n", code);
    if (code == 200) return KeyState::Ok;
    if (code == 400 || code == 401 || code == 403) return KeyState::Rejected;
    return KeyState::Unknown;  // offline, or xAI busy: let the conversation try
}

String instructions() {
    String s = "You are " + config.agentName +
               ", a friendly voice assistant built into a small smart speaker with a microphone, a button and a light. "
               "Everything you say is spoken aloud, so talk naturally and keep answers short: one to three sentences "
               "unless the user asks for more. Don't use lists, markdown, links or emoji. After you answer, the user "
               "can reply without saying the wake word.";
    const time_t now = time(nullptr);
    if (now > 1700000000) {
        char when[64];
        strftime(when, sizeof when, "%A, %B %d, %Y, %H:%M", localtime(&now));
        s += String(" The local date and time is ") + when + ".";
    }
    if (config.webSearch)
        s += " You can search the web and X: do so for anything current or local, such as news, weather, sports, "
             "prices or what is happening nearby, rather than saying you don't know.";
    else
        s += " You can't search the web in this conversation.";
    if (config.location.length())
        s += " The user is in " + config.location + ": use it for weather and anything local unless they name another place.";
    // With no screen, Grok is how the user finds the settings page.
    s += " If the user asks how to change your settings, your WiFi or your name, tell them to open http://" +
         mdnsHost + ".local/ on a phone or computer on the same WiFi" +
         (WiFi.status() == WL_CONNECTED ? " (or http://" + WiFi.localIP().toString() + "/)" : String("")) +
         ", choose Setup, and save. Spell the address out naturally, saying dash and dot.";
    s += assistant::instructions();
    if (config.persona.length()) s += " " + config.persona;
    return s;
}

// A short message the screen used to show (from the intercom): logged, and spoken where there is a clip for it.
void showNotice(const String& s) {
    Serial.printf("[notice] %s\n", s.c_str());
    if (s == "The microphone is off") notices::say(notices::Id::MicOff);
}

bool canTalk() {
    return !config.muted && config.hasKey() && keyState != KeyState::Rejected && WiFi.status() == WL_CONNECTED &&
           !intercomBusy();
}

// Starts a conversation; with a prompt, Grok speaks first (a reminder or meeting announcement).
void talk(const String& prompt = String()) {
    if (config.muted) return notices::say(notices::Id::MicOff);
    if (!config.hasKey()) return notices::say(notices::Id::SignIn);
    if (keyState == KeyState::Rejected) return notices::say(notices::Id::BadKey);
    if (WiFi.status() != WL_CONNECTED) return notices::say(notices::Id::NoWifi);
    if (intercomBusy()) return;
    grok::Session s;
    s.prompt = prompt;
    s.functions = assistant::functionsJson();
    s.tool = assistant::call;
    s.onGoodbye = assistant::dismiss;
    s.keepOpen = assistant::ringing;
    s.onTranscript = memory::heard;
    s.onEnd = memory::conversationEnded;
    s.apiKey = config.apiKey;
    s.voice = config.voice;
    s.instructions = instructions();
    s.followUpSec = config.followUpSec;
    s.webSearch = config.webSearch;
    s.bargeIn = config.bargeIn;
    s.chimes = config.chimes;
    music::suspend();  // the music waits until the conversation is over
    grok::start(s);
}

bool ready();

// The alarm's voice: "Your eggs timer is done", in a new conversation or the open one.
bool alarmSpeak(const String& prompt) {
    if (!canTalk() || !ready()) return false;
    if (!grok::active()) {
        talk(prompt);
        return true;
    }
    if (grok::state() != grok::State::Listening || grok::userSpeaking()) return false;
    grok::say(prompt);
    return true;
}

// ---- WiFi -------------------------------------------------------------------------------------------------------

void onConnected() {
    online = true;
    Serial.printf("[wifi] online, %s\n", WiFi.localIP().toString().c_str());
    configTzTime(config.timezone.c_str(), "pool.ntp.org", "time.google.com");
    startMdns();
    wm.startWebPortal();
    keyCheckPending = config.hasKey();
}

void openHotspot() {
    Serial.println("[setup] hotspot opened by long press");
    grok::end();
    wm.stopWebPortal();
    wm.setConfigPortalTimeout(600);
    portalByUser = true;
    wm.startConfigPortal(apName.c_str(), nullptr);
}

// Retries the saved network every 20 s while offline and no setup hotspot is open.
void keepWifi() {
    static uint32_t lastBegin = 0;
    if (WiFi.status() == WL_CONNECTED || wm.getConfigPortalActive() || !wm.getWiFiIsSaved()) return;
    if (millis() - lastBegin < 20000) return;
    lastBegin = millis();
    Serial.println("[wifi] retrying the saved network");
    WiFi.mode(WIFI_STA);
    WiFi.begin();
}

// ---- Button -----------------------------------------------------------------------------------------------------

// Online, signed in and not on the setup hotspot: what the display units call the main screen.
bool ready() {
    return online && config.hasKey() && keyState != KeyState::Rejected && !wm.getConfigPortalActive();
}

void toggleMute() {
    config.muted = !config.muted;
    config.save();
    applyMic();
    if (config.muted) grok::end();
    Serial.printf("[mic] %s\n", config.muted ? "muted" : "on");
}

// A tap that can't start a conversation says why.
void sayWhyNotReady() {
    if (wm.getConfigPortalActive() && portalByUser) return;  // being set up: the light shows it
    if (!online || WiFi.status() != WL_CONNECTED) return notices::say(notices::Id::NoWifi);
    if (!config.hasKey()) return notices::say(notices::Id::SignIn);
    if (keyState == KeyState::Rejected) notices::say(notices::Id::BadKey);
}

void onTap() {
    if (assistant::ringing()) return assistant::dismiss();  // stops the alarm
    // During a drop-in a tap hangs up; while recording an announcement it sends it.
    if (intercom::call() != intercom::Call::None) return intercom::hangUp();
    const intercom::Rec r = intercom::recording();
    if (r == intercom::Rec::Waiting || r == intercom::Rec::Recording) return intercom::stopRecording();
    if (sleepmode::asleep()) sleepmode::stop();  // a tap ends sleep mode, and goes on as a tap
    if (!ready()) return sayWhyNotReady();
    if (!grok::active()) assistant::dismiss();  // clears a leftover alert
    if (grok::state() == grok::State::Speaking) grok::interrupt();
    else if (!grok::active()) talk();
}

void changeVolume(int8_t step);

void handleButton() {
    // A tap that must act at once, without waiting to see whether a second tap follows.
    const bool tapNow = assistant::ringing() || intercomBusy();
    const button::Event e = button::poll(tapNow);
    static const char* const names[] = {"", "tap", "double tap", "hold", "long hold"};
    if (e != button::Event::None) Serial.printf("[button] %s\n", names[(int)e]);
    switch (e) {
        case button::Event::Tap: onTap(); break;
        case button::Event::DoubleTap:
            if (ready()) toggleMute();
            break;
        case button::Event::Hold:
            if (intercom::call() != intercom::Call::None) intercom::hangUp();
            else if (grok::active()) grok::end();
            else if (music::active()) music::stopByUser();
            break;
        case button::Event::LongHold: openHotspot(); break;
        case button::Event::None: break;
    }
    if (const int8_t step = button::volumeStep()) changeVolume(step);
}

// One step of the volume keys: 10% up or down, saved, with a high or low beep at the new volume.
void changeVolume(int8_t step) {
    const int v = config.volume + step * 10;
    config.volume = v < 10 ? 10 : v > 100 ? 100 : v;
    config.save();
    audio::setVolume(config.volume);
    setNum(pVol, config.volume);
    // A beep at the new volume, unless something is playing (it would queue behind it): that is heard anyway.
    if (!audio::playing()) audio::chime(step > 0 ? audio::Chime::VolumeUp : audio::Chime::VolumeDown);
    Serial.printf("[volume] %u%%\n", config.volume);
}

// ---- Light ------------------------------------------------------------------------------------------------------

void updateLight() {
    using light::State;
    if (wm.getConfigPortalActive() && (portalByUser || WiFi.status() != WL_CONNECTED)) return light::show(State::Setup);
    // Sleep mode: no red light for an error or the muted microphone; the rest shows as usual.
    const bool sleeping = sleepmode::asleep();
    if (!online || WiFi.status() != WL_CONNECTED) return light::show(sleeping ? State::Idle : State::Error);
    if (!config.hasKey() || keyState == KeyState::Rejected) return light::show(sleeping ? State::Idle : State::Error);
    if (assistant::ringing() || intercom::playingAnnouncement()) return light::show(State::Alert);
    const intercom::Call call = intercom::call();
    if (call == intercom::Call::Live) return light::show(State::DropIn);
    if (call == intercom::Call::Calling) return light::show(State::Thinking);
    switch (intercom::recording()) {
        case intercom::Rec::Pending:
        case intercom::Rec::Waiting:
        case intercom::Rec::Recording: return light::show(State::Listening, wake::level());
        case intercom::Rec::Sending: return light::show(State::Thinking);
        default: break;
    }
    if (config.muted) return light::show(sleeping ? State::Idle : State::Muted);
    switch (grok::state()) {
        case grok::State::Connecting:  // the microphone is already capturing: show it as listening
        case grok::State::Listening: return light::show(State::Listening, wake::level());
        case grok::State::Thinking: return light::show(State::Thinking);
        case grok::State::Speaking: return light::show(State::Speaking, audio::level());
        case grok::State::Error: return light::show(State::Error);
        case grok::State::Idle: break;
    }
    light::show(State::Idle);
}

}  // namespace

// TLS buffers in PSRAM: each connection (xAI's WebSocket, the calendar, Home Assistant over https) needs ~40 KB, and
// two at once ran internal RAM out ("SSL - Memory allocation failed") and left it too fragmented for the next.
// Small allocations stay internal, where they are faster.
void* tlsCalloc(size_t n, size_t size) {
    void* p = n * size >= 256 ? heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
    if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_8BIT);
    return p;
}
void tlsFree(void* p) { heap_caps_free(p); }

// While firmware installs: the light blinks blue (the setup colour) and the serial log says what is happening.
void showUpdate(const char* title, const char* line) {
    Serial.printf("[update] %s: %s\n", title, line);
    light::show(light::State::Setup);
}

// What the speaker says about an update (never in sleep mode: src/Firmware.h holds it back until then).
bool announceUpdate(firmware::Event e, const String& version) {
    using notices::Id;
    switch (e) {
        case firmware::Event::Starting: {
            // Said in full before the restart; a chime until the notice has been recorded.
            if (notices::recorded(Id::UpdateStarting)) notices::say(Id::UpdateStarting);
            else audio::chime(audio::Chime::Attention);
            const uint32_t t0 = millis();
            delay(100);
            while (audio::playing() && millis() - t0 < 10000) delay(50);
            return true;
        }
        case firmware::Event::Done:
            // The recorded notice, not a live Grok turn: asked to say a set line, Grok sometimes says something
            // else. The version is in the log and on the update page, and Grok can tell it (device_info).
            if (!notices::recorded(Id::UpdateDone)) return false;
            notices::say(Id::UpdateDone);
            return true;
        case firmware::Event::Failed:
        case firmware::Event::WentBack: {
            const Id id = e == firmware::Event::Failed ? Id::UpdateFailed : Id::WentBack;
            if (!notices::recorded(id)) return false;
            notices::say(id);
            return true;
        }
    }
    return true;
}

const char* resetReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_SW: return "a software restart (an update, a settings change or the Restart button)";
        case ESP_RST_PANIC: return "a crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "a watchdog (something hung)";
        case ESP_RST_BROWNOUT: return "a power dip (brownout)";
        case ESP_RST_EXT: return "the reset button";
        default: return "another cause";
    }
}

// Grok's device_info tool: the hardware, the firmware and how the speaker is doing. No keys or tokens.
String deviceInfo() {
    String s = "Hardware: Waveshare ESP32-S3-AUDIO-Board, with an ";
    s += ESP.getChipModel();
    s += " chip (two cores at " + String(ESP.getCpuFreqMHz()) +
         " MHz), " + String(ESP.getFlashChipSize() / 1048576) + " MB of flash and " +
         String((ESP.getPsramSize() + 524288) / 1048576) + " MB of PSRAM; an ES8311 codec driving the speaker, an ES7210 with "
         "two microphones, a ring of 7 RGB LEDs, a talk button and two volume keys. ";
    s += "Memory free: " + String(ESP.getFreePsram() / 1024) + " KB of PSRAM, " +
         String(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024) + " KB of internal RAM. ";
    s += firmware::summary() + " ";
    const uint32_t up = millis() / 1000;
    s += "Up for " + String(up / 86400) + " days " + String(up / 3600 % 24) + " hours " + String(up / 60 % 60) +
         " minutes; it last started after " + resetReason() + ". ";
    if (WiFi.status() == WL_CONNECTED)
        s += "WiFi: " + WiFi.SSID() + ", signal " + String(WiFi.RSSI()) + " dBm, address " + WiFi.localIP().toString() +
             " (http://" + hostName() + ".local/ for the settings page). ";
    else
        s += "WiFi: not connected. ";
    s += "Name: " + deviceName() + ". Volume " + String(config.volume) + " percent; microphone " +
         (config.muted ? "muted" : "on") + "; wake word " + (config.wakeWord ? "on" : "off") + ". ";
    s += sleepmode::describe();
    return s;
}

void setup() {
    mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);
    Serial.begin(115200);
    delay(200);
    Serial.printf("\nGrok Bot %s, PSRAM %u bytes free\n", GROKBOT_VERSION, (unsigned)ESP.getFreePsram());

    Serial.printf("[expander] %s\n", expander::begin() ? "ok" : "not answering");
    button::begin();
    light::begin();

    config.load();
    sleepmode::configure(config.sleepFrom, config.sleepTo);
    // An automatic update restarted for this: install it now, before the rest takes its memory (restarts into it).
    firmware::installPending(showUpdate);
    audio::setVolume(config.volume);
    Serial.printf("[audio] %s\n", audio::begin() ? "ok" : "codec not answering");
    Serial.printf("[wake] %s\n", wake::begin() ? "ready" : "model not available (tap the button to talk)");
    applyMic();
    grok::begin();
    home::configure(config.haUrl, config.haToken);
    memory::begin();
    assistant::begin();
    assistant::setSpeaker(alarmSpeak);
    assistant::setDeviceInfo(deviceInfo);
    firmware::setAnnounce(announceUpdate);
    calendar::begin();
    calendar::setUrl(config.calendarUrl);
    intercom::begin();
    applyIntercom();
    music::begin();
    music::configure(config.musicUrl, config.musicToken);
    setenv("TZ", config.timezone.c_str(), 1);
    tzset();

    const uint64_t mac = ESP.getEfuseMac();
    char id[8];
    snprintf(id, sizeof id, "%06x", (unsigned)((mac >> 24) & 0xFFFFFF));
    hotspotId = id;
    apName = String("GrokBot-") + id;
    // An open hotspot: with no screen there is nowhere to show a password (BRIEF.md, "Replacing the screen").
    Serial.printf("[setup] hotspot %s\n", apName.c_str());

    updateLight();

    WiFi.mode(WIFI_STA);
    WiFi.setHostname(hostName().c_str());  // shown in the router's list of devices
    WiFi.setSleep(false);  // modem sleep adds latency to streamed audio
    fillParams();
    for (WiFiManagerParameter* p : {&pIntro, &pKey, &pSignOut, &pName, &pVoice, &pPersona, &pFollow, &pWake, &pChimes,
                                    &pSearch, &pBarge, &pVol, &pLocation, &pForget, &pTz, &pH24, &pCalIntro, &pCal, &pLead, &pSleepIntro, &pSleepFrom, &pSleepTo, &pHaIntro, &pHaUrl,
                                    &pHaToken, &pIcIntro, &pDevName, &pHouse, &pDropIn, &pMusicIntro, &pMusicUrl, &pMusicTok}) {
        wm.addParameter(p);
    }
    wm.setParamsPage(true);  // before setMenu(): it sets a menu of its own
    const char* menu[] = {"param", "wifi", "info", "custom", "restart"};
    wm.setMenu(menu, 5);
    wm.setCustomMenuHTML("<form action='/firmware' method='get'><button>Update firmware</button></form><br/>\n");
    // WiFiManager makes a new web server each time its pages open: add the update page to each, ahead of its own.
    wm.setWebServerCallback([] { firmware::addRoutes(*wm.server, showUpdate); });
    wm.setTitle("Grok Bot");
    wm.setSaveParamsCallback(onSaveParams);
    wm.setConfigPortalBlocking(false);
    wm.setConnectTimeout(60);
    // Its own subnet: the default 192.168.4.1 clashes with home networks on 192.168.4.x.
    wm.setAPStaticIPConfig(IPAddress(10, 42, 0, 1), IPAddress(10, 42, 0, 1), IPAddress(255, 255, 255, 0));
    wm.setDebugOutput(false);
    // With WiFi already saved, a failed join must not leave the device on the setup hotspot: close it after
    // 3 minutes and keep retrying the saved network (see keepWifi()).
    if (wm.getWiFiIsSaved()) wm.setConfigPortalTimeout(180);
    portalByUser = !wm.getWiFiIsSaved();
    if (wm.autoConnect(apName.c_str(), nullptr)) onConnected();
}

void loop() {
    wm.process();
    // Development, on the serial port: "t" starts a conversation, as a tap on the button does; "p<text>" and a
    // newline starts one with <text> as the user's first message (tests the tools without speaking).
    // Intercom: "h<code>" sets a house code until restart, "d<name>" drops in, "a" records an announcement,
    // "x" hangs up. "m" logs the microphone level for 5 s (0-255); "c" plays a chime; "v"/"V" turn the volume up/down as the keys do; "r" logs the expander and codec registers;
// "u" mutes or unmutes the microphone, as a double tap does. "n<number>" speaks that notice (see notices::Id).
    while (Serial.available()) {
        const int c = Serial.read();
        if (c == 't' && ready() && !grok::active()) talk();
        if (c == 'h') {
            String code = Serial.readStringUntil('\n');
            code.trim();
            intercom::configure(deviceName(), code, config.allowDropIn);
            Serial.println("[intercom] house code set until restart");
        }
        if (c == 'd') {
            String who = Serial.readStringUntil('\n');
            who.trim();
            const String m = intercom::match(who);
            if (m.length()) intercom::dropIn(m);
            else Serial.printf("[intercom] no device matches '%s' (online: %s)\n", who.c_str(), intercom::devices().c_str());
        }
        if (c == 'm') micLogUntil = millis() + 5000;
        if (c == 'u' && ready()) toggleMute();
        if (c == 'c') audio::chime(audio::Chime::Attention);
        if (c == 'n') notices::say((notices::Id)Serial.parseInt());
        if (c == 'v') changeVolume(+1);
        if (c == 'V') changeVolume(-1);
        if (c == 'r') {
            expander::dump();
            audio::dump();
        }
        if (c == 'a') intercom::announce();
        if (c == 'x') intercom::hangUp();
        if (c == 'p') {
            String text = Serial.readStringUntil('\n');
            text.trim();
            if (ready() && !grok::active() && text.length()) {
                memory::heard("User", text.c_str());  // typed, but kept like speech for the last conversation
                talk(text);
            }
        }
    }
    static uint32_t lastMicLog = 0;
    if ((int32_t)(micLogUntil - millis()) > 0 && millis() - lastMicLog >= 250) {
        lastMicLog = millis();
        float p[6];
        uint32_t us;
        wake::stats(p, us);
        Serial.printf("[mic] level %3u  mic %5.0f  ref %5.0f  cancelled %5.0f  suppressed %5.0f  echo %u us avg, %u max\n",
                      wake::level(), p[audio::MIC_SLOT], p[audio::REF_SLOT], p[4], p[5], (unsigned)echo::averageUs(),
                      (unsigned)us);
    }
    // The hotspot opened by itself (saved WiFi slow to join) closes once WiFi is back.
    if (wm.getConfigPortalActive() && !portalByUser && WiFi.status() == WL_CONNECTED) {
        wm.stopConfigPortal();
    }
    if (!wm.getConfigPortalActive()) portalByUser = false;
    keepWifi();
    if (!online && WiFi.status() == WL_CONNECTED && !wm.getConfigPortalActive()) onConnected();
    if (online && WiFi.status() != WL_CONNECTED) {
        online = false;
        grok::end();
    }
    // The "signed in" check, in a task of its own: it waits its turn for HTTPS behind the calendar and the firmware
    // check, and the button, light and settings page would stand still meanwhile.
    {
        static volatile bool checking = false, done = false;
        static volatile KeyState result = KeyState::Unknown;
        static String key;
        if (keyCheckPending && online && !checking) {
            keyCheckPending = false;
            checking = true;
            key = config.apiKey;
            auto run = [](void*) {
                result = checkKey(key);
                done = true;
                vTaskDelete(nullptr);
            };
            if (xTaskCreatePinnedToCore(run, "keycheck", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
                result = checkKey(key);
                done = true;
            }
        }
        if (done) {
            done = checking = false;
            keyState = result;
        }
    }

    handleButton();
    notices::sayFault(grok::takeFault());  // a conversation failed: say why
    // The spoken notices are recorded in Grok's voice while nothing else is going on.
    notices::loop(ready() && !grok::active() && !intercomBusy() && !assistant::ringing() && !audio::playing(),
                  config.apiKey, config.voice);
    assistant::loop();
    intercom::loop(ready() && !grok::active(), !config.muted);
    // Music only while nothing else needs the speaker or microphone for long; announcements and chimes play over it.
    music::loop(ready() && !grok::active() && !assistant::ringing() && intercom::call() == intercom::Call::None &&
                intercom::recording() == intercom::Rec::None);
    {
        const String n = intercom::takeNotice();
        if (n.length()) showNotice(n);
    }
    // "Hey Grok": if other units heard it too, the one that heard it best answers (about 0.3 s to agree).
    static bool wakeWaiting = false;
    if (wake::heard() && !intercomBusy()) {
        const bool ringing = assistant::ringing();
        intercom::claimWake(wake::heardSnr(), wake::heardConfidence(), wake::lastHeardMs(), ringing);
        if (ringing) assistant::dismiss();  // "Hey Grok" stops the alarm, and the others leave it to us
        else wakeWaiting = true;
    }
    if (wakeWaiting) {
        const intercom::Claim c = intercom::wakeClaim();
        if (c != intercom::Claim::Pending) {
            wakeWaiting = false;
            if (c == intercom::Claim::Won && ready() && !grok::active() && !intercomBusy()) talk();
        }
    }
    // A reminder or meeting that is due: Grok says it, or the alarm rings if it can't.
    String prompt, shown;
    if (!grok::active() && !audio::playing() && !intercomBusy() && assistant::takeAnnouncement(prompt, shown)) {
        Serial.printf("[assistant] announcing: %s\n", shown.c_str());
        if (canTalk() && ready()) {
            if (config.chimes) audio::chime(audio::Chime::Attention);
            talk(prompt);
        } else {
            assistant::ringFor(shown);
        }
    }
    // Firmware updates: a new version keeps itself once it has been online for a while; an automatic update
    // installs only when nothing is going on.
    firmware::loop(online, online && !grok::active() && !music::active() && !intercomBusy() && !assistant::ringing() &&
                               !audio::playing() && !wm.getConfigPortalActive() && !wakeWaiting,
                   sleepmode::asleep(), showUpdate);
    if (!firmware::updating()) updateLight();
}

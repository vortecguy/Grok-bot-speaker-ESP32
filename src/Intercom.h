// Drop-in and announcements between the Grok Bots in a home, over the local network only (nothing goes through
// xAI). Devices with the same house code find each other by UDP broadcast; every packet is sealed with AES-128-GCM
// under a key made from the house code, so other devices on the network can't join, listen in or forge one.
//
// Drop-in: "drop in on Kitchen" connects at once (Kitchen chimes and shows who is there). No echo cancelling, so
// it works like a speakerphone: speech is sent only while someone talks, and each device's microphone pauses
// while its speaker plays the other side.
//
// Announcements: after a tone the user's own voice is recorded until they stop, then sent to every other device,
// which plays "Announcement from <this device>" (Grok's voice, captured once per start-up) and the recording.
//
// UDP and TCP on PORT. The Mac stand-in in tools/intercom/ speaks the same protocol.
#pragma once

#include <Arduino.h>

namespace intercom {

constexpr uint16_t PORT = 47820;

void begin();  // starts the intercom task (it waits for WiFi and a house code)
void configure(const String& name, const String& houseCode, bool allowDropIn);
bool enabled();    // a house code is set
String name();     // this device's name
String devices();  // the other devices heard recently, "Kitchen, Office"; "" if none
String match(const String& wanted);  // a device's name as it gives it, or "" if no device matches

// What the rest of the device is doing, from the loop task, every pass.
//   idle:   no Grok conversation and on the main screen (the microphone and speaker are free to use)
//   micOn:  the microphone isn't muted
void loop(bool idle, bool micOn);

// Drop-in. dropIn() starts calling once the device is idle (e.g. after Grok's conversation has ended).
enum class Call : uint8_t { None, Calling, Live };
void dropIn(const String& device);
void hangUp();
Call call();
String peer();       // who the call is with
bool hearingPeer();  // the other side's voice is playing

// "Hey Grok" heard by several units at once: the one that heard it best answers, the others stay quiet. Call
// claimWake() when the wake word is heard (with wake::heardSnr() and so on; priority: a timer is ringing here, so this
// unit handles it whatever the others heard). wakeClaim() is Pending for about 0.3 s while the units compare, then
// Won or Lost until the next claim. With no other unit online, or no house code, it is Won at once.
enum class Claim : uint8_t { None, Pending, Won, Lost };
void claimWake(int16_t snr, uint8_t confidence, uint32_t heardMs, bool priority);
Claim wakeClaim();

// Announcements. Once the device is idle, announce() records the user's voice and sends it after the intro; with
// recordVoice false the intro alone is sent (Grok has said the whole message).
enum class Rec : uint8_t { None, Pending, Waiting, Recording, Sending };
void announce(bool recordVoice = true);
void stopRecording();  // a tap: send what has been recorded
Rec recording();
// The intro in Grok's voice ("Announcement from <name>.", or with the message): for each announcement the announce
// tool asks Grok to say it and captures that reply into introBuffer(), then calls introDone().
int16_t* introBuffer(size_t& maxSamples);
void introDone(size_t samples);

bool playingAnnouncement();
String announcementFrom();  // whose announcement is playing
String takeNotice();        // a message for the status line ("Announcement sent to 2 devices"), once

}  // namespace intercom

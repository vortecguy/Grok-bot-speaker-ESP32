// YouTube Music through the bridge on the home cluster (bridge/ in this repo). Grok's play_music and music_control
// tools call the bridge, which keeps this speaker's queue under this speaker's own YouTube account; this module
// then pulls the music as raw 32 kHz PCM (audio::MUSIC_RATE) over plain HTTP into audio's music queue, under speech and chimes.
//
// Music stops at once when something needs the speaker or the microphone for longer (a conversation, an alarm, a
// drop-in, recording an announcement) and picks up where it was afterwards. Short sounds (chimes, the volume
// beep, an incoming announcement) just play over it.
#pragma once

#include <Arduino.h>

namespace music {

void begin();
void configure(const String& url, const String& token);
bool configured();

// From the grok task (tool calls): a sentence for Grok. ok is false when nothing changed (not found, bridge
// unreachable), so Grok should say the sentence.
String play(const String& query, const String& kind, bool shuffle, bool& ok);
String control(const String& action, bool& ok);
String nowPlaying();

// From the loop task, every pass; it also pumps the stream (non-blocking). free: nothing else needs the speaker or microphone for long. Streaming stops as
// soon as it's false and starts again once it has been true for a moment.
void loop(bool free);
void suspend();     // stop streaming now (a conversation is starting); loop() resumes it later
void stopByUser();  // the button: pause the music, and tell the bridge so "resume" picks it up
bool active();      // music is wanted: playing, or waiting for the speaker to come free
bool streaming();   // connected to the bridge and feeding the speaker

}  // namespace music

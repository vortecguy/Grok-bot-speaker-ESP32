// "Hey Grok": the only reader of the board's microphone. While idle it listens for the wake word, entirely on the
// device; during a conversation it hands the audio to the Grok client (capture) instead. Nothing is recorded.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wake {

bool begin();                // after audio::begin(); loads the model and starts the microphone task
void setEnabled(bool on);    // microphone on (not muted)
bool enabled();
void setDetect(bool on);     // the "Hey Grok" setting: run the detector while idle
bool heard();                // true once per detection
uint32_t lastHeardMs();      // millis() of the last detection, 0 = never
// How clearly the last detection was heard, for choosing between devices that heard the same "Hey Grok": the
// voice over this device's own background noise in tenths of a dB (independent of the microphone's gain), and
// the detector's average score (0-255).
int16_t heardSnr();
uint8_t heardConfidence();
uint8_t level();             // microphone loudness 0-255, for the animation
// Diagnostics since the last call: each TDM slot's loudest 10 ms RMS, then the echo-cancelled microphone's and
// the echo-suppressed one's, and the echo canceller's slowest frame in microseconds.
void stats(float peak[6], uint32_t& echoUs);

// Conversation audio: mono 16 kHz. startCapture() drops anything older; while capturing, the detector pauses.
// Audio heard while the speaker plays is left out unless setHearOverSpeaker() is on.
void startCapture();
void stopCapture();
// While on, capture goes on while the speaker plays, echo-cancelled and echo-suppressed (Grok's barge-in). Off,
// what is heard while the speaker plays is left out (drop-in and announcements).
void setHearOverSpeaker(bool on);
size_t available();
size_t takeCaptured(int16_t* mono, size_t max);

}  // namespace wake

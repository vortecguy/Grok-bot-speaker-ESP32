// A voice conversation with Grok over xAI's realtime WebSocket (wss://api.x.ai/v1/realtime): microphone audio goes
// up as 16 kHz PCM, Grok's speech comes back the same way and is played as it arrives. Server-side voice activity
// detection decides when the user has finished a turn.
//
// A conversation starts on the wake word or a tap and connects only then. After each answer the device keeps
// listening for a follow-up ("discussion mode") and hangs up after a quiet spell.
#pragma once

#include <Arduino.h>

namespace grok {

enum class State : uint8_t {
    Idle,        // not connected
    Connecting,  // TLS + WebSocket handshake + session set-up (audio is already being captured)
    Listening,   // waiting for, or hearing, the user
    Thinking,    // the user finished; waiting for Grok
    Speaking,    // Grok's answer is playing
    Error,       // shown briefly, then Idle
};

// Why a conversation failed, for the spoken message (see Notices.h).
enum class Fault : uint8_t {
    None,
    CantReach,     // no connection to xAI at all
    BadKey,        // xAI refused the API key
    TooBusy,       // xAI: too many requests
    ServiceError,  // xAI answered with some other error
    NoAnswer,      // connected, but xAI stopped answering
    Dropped,       // the connection was lost
};

struct Session {
    String apiKey;
    String voice;
    String instructions;
    uint8_t followUpSec = 16;
    bool webSearch = true;
    bool chimes = true;
    // Barge-in: while Grok talks, the echo-cancelled microphone is still sent, so the server hears the user over it
    // and stops the answer. Off: the microphone is held back until the answer has played (a tap still stops it).
    bool bargeIn = true;
    String functions;  // JSON array of function tools Grok may call (see assistant::functionsJson)
    // Runs a function call on the grok task; returns the result for Grok. Sets end to hang up after the answer.
    String (*tool)(const String& name, const String& args, bool& end) = nullptr;
    void (*onGoodbye)() = nullptr;  // the user said stop / thank you (also stops a ringing alarm)
    bool (*keepOpen)() = nullptr;   // while true, a quiet conversation isn't hung up (an alarm is ringing)
    // What was said, as it is transcribed (who is "User" or "Grok"), and the conversation's end: on the grok task.
    void (*onTranscript)(const char* who, const char* text) = nullptr;
    void (*onEnd)() = nullptr;
    String prompt;     // if set, Grok is asked to say this at once (an announcement) instead of waiting for speech
    // Recording: Grok is asked to say each line in turn, and the audio of each goes to onClip instead of the
    // speaker. No microphone, no chimes, nothing shown: while it runs, state() is Idle and active() false, and
    // start() ends it to begin a real conversation. Fails silently.
    const char* const* lines = nullptr;
    uint8_t nLines = 0;
    void (*onClip)(uint8_t line, const int16_t* pcm, size_t samples) = nullptr;  // on the grok task
};

void begin();                    // starts the client task
bool start(const Session& s);    // from the loop task; false if a conversation is already running (a recording
                                 // session is ended instead and the new one starts after it)
void interrupt();                // stop Grok talking and listen again
void say(const String& prompt);  // in the open conversation, ask Grok to say something (sent once it listens)
void end();                      // hang up
// From a tool call (on the grok task): Grok's reply to that tool's result is captured into buf (16 kHz mono, up to
// maxSamples) instead of being played, done() is called with its length, and the conversation then ends without
// the closing tone. The tool must also set end. Used for the announcement's spoken intro.
void captureNextReply(int16_t* buf, size_t maxSamples, void (*done)(size_t samples));
State state();
bool active();                   // Connecting, Listening, Thinking or Speaking
bool userSpeaking();             // the server hears the user right now
String errorText();
Fault takeFault();               // why the last conversation failed, once; None if it didn't
bool recording();                // a recording session is running
String caption();                // the current answer's text, up to what the speaker has played so far
uint32_t captionVersion();       // changes whenever the answer's text does

}  // namespace grok

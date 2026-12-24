// Spoken notices: why something didn't work ("I can't reach xAI. Check the internet connection."), in Grok's own
// voice. They have to play when Grok can't be reached, so each is recorded once ahead of time: while the device is
// idle and online, a silent session asks Grok to say each line and keeps the audio in the flash file system. They are
// recorded again when the voice changes. Until a notice is recorded, the error tone plays instead.
#pragma once

#include <Arduino.h>

#include "Grok.h"

namespace notices {

enum class Id : uint8_t {
    NoWifi,
    SignIn,
    BadKey,
    CantReach,
    NoAnswer,
    Dropped,
    TooBusy,
    ServiceError,
    MicOff,
    UpdateStarting,
    UpdateDone,
    UpdateFailed,
    WentBack,
    Count,
};

// From the loop: records the missing notices when canRecord (online, signed in, nothing else going on).
void loop(bool canRecord, const String& apiKey, const String& voice);
void say(Id id);                // plays the notice now (after anything already playing)
bool recorded(Id id);           // its clip is on file (else say() plays the error tone)
void sayFault(grok::Fault f);   // the notice for a failed conversation

}  // namespace notices

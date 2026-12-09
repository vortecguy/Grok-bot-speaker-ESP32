// The status light (the board's ring of 7 RGB LEDs), in place of the screen.
#pragma once

#include <stdint.h>

namespace light {

enum class State : uint8_t {
    Idle,       // wake word armed: off, or a dim glow
    Listening,  // orange, brightening with the voice
    Thinking,   // orange, slow pulse
    Speaking,   // orange, following the speech level
    Muted,      // red
    Alert,      // timer ringing, announcement: orange flashing
    DropIn,     // drop-in live: green
    Setup,      // setup hotspot open: blue, blinking
    Error,      // error or no WiFi: red, blinking
};

const char* name(State s);
void begin();
// Call every loop: the state to show and, for Listening and Speaking, the sound level (0-255).
void show(State s, uint8_t level = 0);

}  // namespace light

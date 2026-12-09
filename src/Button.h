// The one button (the board's middle key K2, or BOOT): tap, double tap, hold 1 s and hold 6 s.
#pragma once

#include <stdint.h>

namespace button {

enum class Event : uint8_t { None, Tap, DoubleTap, Hold, LongHold };

void begin();  // after expander::begin()
// Call every loop. Hold fires once 1 s in (the button still down), LongHold once 6 s in; a press that held
// gives no tap on release. A single tap is reported only after the double-tap window has passed, unless
// `tapNow` is set (then no double tap is possible: for when a tap must act at once, such as stopping an alarm).
Event poll(bool tapNow = false);
bool down();

}  // namespace button

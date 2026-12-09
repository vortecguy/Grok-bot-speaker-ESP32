// The talk button (the board's key K3, or BOOT): tap, double tap, hold 1 s and hold 6 s. And the volume keys,
// K2 (up) and K1 (down).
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
// +1 or -1 once for each press of a volume key since the last call (read during poll()), else 0.
int8_t volumeStep();

}  // namespace button

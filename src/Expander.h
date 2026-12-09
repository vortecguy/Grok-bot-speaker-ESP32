// The board's TCA9555 IO expander: the speaker amplifier enable and the three keys.
#pragma once

#include <stdint.h>

namespace expander {

// Starts the I2C bus (shared with the codecs) and makes EXIO8, the amplifier enable, an output, low.
// Every other pin stays an input.
bool begin();
void setAmp(bool on);
// The inputs as a 16-bit mask, bit n = EXIOn (1 = high). False when the expander does not answer.
bool read(uint16_t& levels);
void dump();  // logs the registers (diagnostics)

}  // namespace expander

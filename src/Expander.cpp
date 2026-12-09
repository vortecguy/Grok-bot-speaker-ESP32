#include "Expander.h"

#include <Arduino.h>
#include <Wire.h>

#include "Board.h"

namespace expander {
namespace {

// TCA9555 registers, one per 8-pin port: input 0x00/0x01, output 0x02/0x03, direction 0x06/0x07 (1 = input).
constexpr uint8_t OUT1 = 0x03, DIR1 = 0x07, IN0 = 0x00;
constexpr uint8_t AMP_BIT = 1 << (board::EXIO_AMP - 8);

uint8_t out1 = 0;

bool write(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(board::TCA9555_ADDR);
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}

}  // namespace

bool begin() {
    Wire.begin(board::I2C_SDA, board::I2C_SCL, 100000);
    out1 = 0;
    // Output level first, then direction, so the amplifier never comes on.
    return write(OUT1, out1) && write(DIR1, (uint8_t)~AMP_BIT);
}

void setAmp(bool on) {
    out1 = on ? (out1 | AMP_BIT) : (out1 & ~AMP_BIT);
    if (!write(OUT1, out1)) Serial.printf("[expander] amplifier %s: write failed\n", on ? "on" : "off");
}

void dump() {
    Serial.print("[expander]");
    for (uint8_t r = 0; r < 8; r++) {
        Wire.beginTransmission(board::TCA9555_ADDR);
        Wire.write(r);
        const bool ok = Wire.endTransmission(false) == 0 && Wire.requestFrom(board::TCA9555_ADDR, (uint8_t)1) == 1;
        Serial.printf(" %02x=%s", r, ok ? String(Wire.read(), HEX).c_str() : "--");
    }
    Serial.println();
}

bool read(uint16_t& levels) {
    Wire.beginTransmission(board::TCA9555_ADDR);
    Wire.write(IN0);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(board::TCA9555_ADDR, (uint8_t)2) != 2) return false;
    const uint8_t lo = Wire.read();
    levels = lo | (uint16_t)Wire.read() << 8;
    return true;
}

}  // namespace expander

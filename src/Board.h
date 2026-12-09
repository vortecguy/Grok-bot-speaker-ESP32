// Pins of the Waveshare ESP32-S3-AUDIO-Board (ESP32-S3R8: 8 MB octal PSRAM, 16 MB flash; ES8311 speaker codec,
// ES7210 microphone ADC, TCA9555 IO expander, 7 WS2812B LEDs). From the Waveshare wiki's pinout tables, checked
// against Waveshare's demo code as summarised in github.com/MichalZaniewicz/esphome-waveshare-esp32-s3-audio-va
// (docs/HARDWARE.md).
#pragma once

#include <stdint.h>

namespace board {

// One I2C bus for everything below.
constexpr int I2C_SDA = 11;
constexpr int I2C_SCL = 10;
constexpr uint8_t ES8311_ADDR = 0x18;
constexpr uint8_t ES7210_ADDR = 0x40;
constexpr uint8_t TCA9555_ADDR = 0x20;

// One I2S port shared by both codecs, the ESP32 the clock master: the ES8311 takes DOUT, the ES7210 drives DIN.
constexpr int I2S_MCLK = 12;
constexpr int I2S_BCLK = 13;
constexpr int I2S_WS = 14;
constexpr int I2S_DOUT = 16;  // ESP32 -> ES8311 (wiki: I2S_DSDIN)
constexpr int I2S_DIN = 15;   // ES7210 -> ESP32 (wiki: I2S_ASDOUT)

// TCA9555 pins (EXIO numbers). Never drive EXIO6 or EXIO7: one of them switches USB/UART, and driving it can
// stop USB flashing (sources disagree on which).
constexpr int EXIO_AMP = 8;   // speaker amplifier (NS4150B) enable, active high
// The three keys, active low with hardware pull-ups. Along the board from the power end: RESET, BOOT, K3, K2, K1.
constexpr int EXIO_KEY1 = 9;   // volume down
constexpr int EXIO_KEY2 = 10;  // volume up
constexpr int EXIO_KEY3 = 11;  // the talk button

constexpr int LED_DATA = 38;  // WS2812B ring, driven over RMT
constexpr int LED_COUNT = 7;
// Two sources say the ring takes RGB order, against the WS2812B's usual GRB: check that red shows red.
constexpr bool LED_RGB_ORDER = true;

constexpr int BOOT_KEY = 0;   // GPIO0, active low

}  // namespace board

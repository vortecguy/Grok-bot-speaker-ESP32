#include "Button.h"

#include <Arduino.h>

#include "Board.h"
#include "Expander.h"

namespace button {
namespace {

constexpr uint32_t DEBOUNCE_MS = 30;
constexpr uint32_t READ_EVERY_MS = 10;  // the key is read over I2C
constexpr uint32_t TAP_MAX_MS = 600;     // longer than this and it is not a tap
constexpr uint32_t DOUBLE_GAP_MS = 350;  // a second press within this after the first release
constexpr uint32_t HOLD_MS = 1000;
constexpr uint32_t LONG_HOLD_MS = 6000;

bool stable = false, raw = false;
uint32_t rawSince = 0, downSince = 0, upSince = 0;
uint8_t holdsFired = 0;  // 0, 1 (Hold) or 2 (LongHold) during the current press
uint8_t taps = 0;        // short presses waiting for the double-tap window to close
uint32_t lastRead = 0;
int8_t volStep = 0;  // a volume key press not yet taken

// A volume key: a press counts once it has read down twice in a row (20 ms).
struct VolumeKey {
    uint8_t downReads = 0;
    void update(bool down, int8_t step) {
        if (!down) downReads = 0;
        else if (downReads < 2 && ++downReads == 2) volStep = step;
    }
};
VolumeKey volUp, volDown;

// The talk button: K3 on the expander; the BOOT key does the same. Also reads the volume keys.
bool readKey() {
    static bool key = false;
    static uint16_t lastLevels = 0xFFFF;
    static bool lastBoot = false;
    uint16_t levels;
    if (expander::read(levels)) {
        key = !(levels & (1u << board::EXIO_KEY3));
        volUp.update(!(levels & (1u << board::EXIO_KEY2)), +1);
        volDown.update(!(levels & (1u << board::EXIO_KEY1)), -1);
        // Every key's changes, to tell the board's keys apart (diagnostics).
        const uint16_t changed = (levels ^ lastLevels) & 0x0E00;  // K1-K3 (EXIO9-11)
        for (int b = 9; b <= 11; b++)
            if (changed & (1u << b)) Serial.printf("[keys] EXIO%d %s\n", b, levels & (1u << b) ? "high" : "low");
        lastLevels = levels;
    }
    const bool boot = digitalRead(board::BOOT_KEY) == LOW;
    if (boot != lastBoot) Serial.printf("[keys] BOOT %s\n", boot ? "down" : "up");
    lastBoot = boot;
    return key || boot;
}

}  // namespace

void begin() {
    pinMode(board::BOOT_KEY, INPUT_PULLUP);
}

bool down() { return stable; }

int8_t volumeStep() {
    const int8_t s = volStep;
    volStep = 0;
    return s;
}

Event poll(bool tapNow) {
    const uint32_t now = millis();
    if (now - lastRead < READ_EVERY_MS) return Event::None;
    lastRead = now;
    const bool r = readKey();
    if (r != raw) {
        raw = r;
        rawSince = now;
    }
    if (raw != stable && now - rawSince >= DEBOUNCE_MS) {
        stable = raw;
        if (stable) {
            downSince = now;
            holdsFired = 0;
        } else {
            upSince = now;
            if (holdsFired == 0 && now - downSince <= TAP_MAX_MS) {
                if (tapNow) {
                    taps = 0;
                    return Event::Tap;
                }
                if (++taps == 2) {
                    taps = 0;
                    return Event::DoubleTap;
                }
            } else {
                taps = 0;
            }
        }
    }
    if (stable) {
        const uint32_t held = now - downSince;
        if (holdsFired == 0 && held >= HOLD_MS) {
            holdsFired = 1;
            taps = 0;
            return Event::Hold;
        }
        if (holdsFired == 1 && held >= LONG_HOLD_MS) {
            holdsFired = 2;
            return Event::LongHold;
        }
    } else if (taps == 1 && now - upSince > DOUBLE_GAP_MS) {
        taps = 0;
        return Event::Tap;
    }
    return Event::None;
}

}  // namespace button

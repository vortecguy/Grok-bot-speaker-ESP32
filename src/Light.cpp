// The ring of 7 WS2812B LEDs on GPIO38, sent over RMT (100 ns ticks: a 1 bit is 800 ns high and 400 ns low,
// a 0 bit 400 ns high and 800 ns low), redrawn at ~30 frames a second.
#include "Light.h"

#include <Arduino.h>
#include <math.h>

#include "Board.h"

namespace light {
namespace {

constexpr uint32_t FRAME_MS = 33;
constexpr float MAX = 0.45f;  // full brightness is glaring up close

struct Rgb {
    float r, g, b;
};
constexpr Rgb ORANGE{1.0f, 0.35f, 0.0f};
constexpr Rgb RED{1.0f, 0.0f, 0.0f};
constexpr Rgb GREEN{0.0f, 1.0f, 0.1f};
constexpr Rgb BLUE{0.0f, 0.25f, 1.0f};

rmt_obj_t* rmt = nullptr;
rmt_data_t bits[board::LED_COUNT * 24];
State shown = State::Idle;
bool first = true;
uint32_t lastFrame = 0;
float smooth = 0;

void putByte(int& i, uint8_t v) {
    for (int b = 7; b >= 0; b--, i++) {
        const bool one = v & (1 << b);
        bits[i].level0 = 1;
        bits[i].duration0 = one ? 8 : 4;
        bits[i].level1 = 0;
        bits[i].duration1 = one ? 4 : 8;
    }
}

// The whole ring in one colour, at brightness 0..1.
void fill(Rgb c, float k) {
    if (!rmt) return;
    k = fminf(fmaxf(k, 0.f), 1.f) * MAX;
    const uint8_t r = (uint8_t)(c.r * k * 255), g = (uint8_t)(c.g * k * 255), b = (uint8_t)(c.b * k * 255);
    int i = 0;
    for (int led = 0; led < board::LED_COUNT; led++) {
        putByte(i, board::LED_RGB_ORDER ? r : g);
        putByte(i, board::LED_RGB_ORDER ? g : r);
        putByte(i, b);
    }
    rmtWriteBlocking(rmt, bits, i);  // ~0.2 ms
}

bool blink(uint32_t now, uint32_t periodMs) { return now % periodMs < periodMs / 2; }

}  // namespace

const char* name(State s) {
    switch (s) {
        case State::Idle: return "idle";
        case State::Listening: return "listening";
        case State::Thinking: return "thinking";
        case State::Speaking: return "speaking";
        case State::Muted: return "muted";
        case State::Alert: return "alert";
        case State::DropIn: return "drop-in";
        case State::Setup: return "setup";
        case State::Error: return "error";
    }
    return "?";
}

void begin() {
    rmt = rmtInit(board::LED_DATA, RMT_TX_MODE, RMT_MEM_64);
    if (rmt) rmtSetTick(rmt, 100);
    else Serial.println("[light] RMT not available");
    fill(ORANGE, 0);
}

void show(State s, uint8_t level) {
    const uint32_t now = millis();
    if (first || s != shown) {
        first = false;
        shown = s;
        Serial.printf("[light] %s\n", name(s));
        lastFrame = 0;  // redraw at once
    }
    if (now - lastFrame < FRAME_MS) return;
    lastFrame = now;
    const float lvl = level / 255.f;
    smooth = lvl > smooth ? lvl : smooth * 0.8f + lvl * 0.2f;
    switch (s) {
        case State::Idle: fill(ORANGE, 0); break;
        case State::Listening: fill(ORANGE, 0.25f + 0.75f * smooth); break;
        case State::Thinking: fill(ORANGE, 0.2f + 0.5f * (0.5f - 0.5f * cosf(now * (2 * PI / 2000.f)))); break;
        case State::Speaking: fill(ORANGE, 0.15f + 0.85f * smooth); break;
        case State::Muted: fill(RED, 0.4f); break;
        case State::Alert: fill(ORANGE, blink(now, 500) ? 1.f : 0.f); break;
        case State::DropIn: fill(GREEN, 0.6f); break;
        case State::Setup: fill(BLUE, blink(now, 1000) ? 0.7f : 0.f); break;
        case State::Error: fill(RED, blink(now, 1000) ? 0.7f : 0.f); break;
    }
}

}  // namespace light

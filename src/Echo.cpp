#include "Echo.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>

extern "C" {
unsigned speexdsp_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;  // see lib/speexdsp/src/os_support_custom.h
}

namespace echo {
namespace {

// The echo the filter models: the speaker to the microphones through the case and the room. 1024 taps = 64 ms.
constexpr int TAIL = 1024;

SpeexEchoState* st = nullptr;
SpeexPreprocessState* pre = nullptr;
// The preprocessor applies its echo suppression through its noise gain: denoising stays on, but barely (-3 dB).
constexpr int NOISE_SUPPRESS_DB = -3;
volatile uint32_t usLast = 0;
volatile uint32_t usSum = 0, frames = 0;

}  // namespace

bool begin() {
    // The canceller in internal RAM (it runs on every frame and is ~2.5x slower in PSRAM), the suppressor in PSRAM.
    const size_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ps0 = ESP.getFreePsram();
    speexdsp_alloc_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    st = speex_echo_state_init(FRAME, TAIL);
    if (!st) return false;
    int rate = 16000;
    speex_echo_ctl(st, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
    const size_t in1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    speexdsp_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    pre = speex_preprocess_state_init(FRAME, rate);
    if (!pre) return false;
    speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_ECHO_STATE, st);
    int noise = NOISE_SUPPRESS_DB;
    speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &noise);
    Serial.printf("[echo] ready: canceller %u bytes of internal RAM, suppressor %u of PSRAM (%u internal)\n",
                  (unsigned)(in0 - in1), (unsigned)(ps0 - ESP.getFreePsram()),
                  (unsigned)(in1 - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return true;
}

void process(const int16_t* mic, const int16_t* ref, int16_t* out, int16_t* suppressed) {
    if (!st || !pre) {
        if (out != mic) memcpy(out, mic, FRAME * sizeof(int16_t));
        memcpy(suppressed, mic, FRAME * sizeof(int16_t));
        return;
    }
    static int16_t tmp[FRAME];
    const uint32_t t0 = micros();
    speex_echo_cancellation(st, mic, ref, tmp);
    memcpy(out, tmp, sizeof tmp);
    memcpy(suppressed, tmp, sizeof tmp);
    speex_preprocess_run(pre, suppressed);
    usLast = micros() - t0;
    usSum += usLast;
    frames++;
}

void reset() {
    if (st) speex_echo_state_reset(st);
}

uint32_t lastUs() { return usLast; }

uint32_t averageUs() {
    const uint32_t a = frames ? usSum / frames : 0;
    usSum = frames = 0;
    return a;
}

}  // namespace echo

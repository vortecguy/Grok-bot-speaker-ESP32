// Echo cancelling: takes the speaker's own sound out of the microphone, so the device can hear you while it talks.
// The reference is the ES7210's MIC3 input, a copy of the speaker output sampled in the same frame as the
// microphones, so the two never drift apart. SpeexDSP's adaptive filter (lib/speexdsp) does the work.
#pragma once

#include <stdint.h>

namespace echo {

constexpr int FRAME = 160;  // 10 ms at 16 kHz

bool begin();
// mic and ref: one frame each. out: the microphone with the speaker's echo cancelled, unchanged otherwise (may be
// mic itself). suppressed: out with what echo is left suppressed as well (spectral gain, also slightly denoised):
// for hearing someone over the speaker, not for the wake word, which was trained on plain audio.
void process(const int16_t* mic, const int16_t* ref, int16_t* out, int16_t* suppressed);
void reset();             // forget the room (e.g. after the volume changes a lot)
uint32_t lastUs();        // time the last process() took, in microseconds
uint32_t averageUs();     // average time per frame since the last call

}  // namespace echo

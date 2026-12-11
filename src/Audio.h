// The board's audio: the two microphones through the ES7210, and streamed speech out through the ES8311 and the
// speaker amplifier.
// Speech, chimes and the microphones are 16 kHz, 16-bit, which is also the rate Grok is asked to send and receive.
// The I2S bus itself runs at 32 kHz so music can carry up to 16 kHz: speech is interpolated up and the microphones
// decimated down by two (a 33-tap half-band filter each way), so nothing outside this module sees the bus rate.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace audio {

constexpr uint32_t RATE = 16000;      // speech, chimes, microphones
constexpr uint32_t BUS_RATE = 32000;  // the I2S bus, and music
constexpr uint32_t MUSIC_RATE = BUS_RATE;

enum class Chime : uint8_t { Listen, Done, Error, Alarm, Attention, VolumeUp, VolumeDown };  // Alarm: one round of beeps

bool begin();                     // after expander::begin() (the I2C bus and the amplifier)
void setVolume(uint8_t percent);  // 0 = silent
void setMic(bool on);             // powers the ADC path up (0 dB) or mutes it
// Microphone: frames of four 16-bit slots at 16 kHz from the ES7210, in TDM: the two microphones and the speaker
// loopback. Returns the frames read.
constexpr int MIC_SLOTS = 4;
constexpr int MIC_SLOT = 0;  // MIC1 (slot 2 is MIC2); measured on the board
constexpr int REF_SLOT = 3;  // MIC3, the speaker loopback; slot 1 is empty
size_t readMic(int16_t* slots, size_t frames, uint32_t waitMs);

// Streamed playback (mono, 16 kHz). Queues up to a minute; returns the samples accepted.
size_t play(const int16_t* mono, size_t samples);
void stop();              // drop everything queued, at once (barge-in)
bool playing();           // queued audio or the speaker still on (music alone doesn't count)
bool speaking();          // queued audio, or real sound sent to the speaker in the last 200 ms (amp may be idling)
// Stream positions, in samples since start-up: what has been queued, and what has gone to the speaker.
uint32_t queuedPos();
uint32_t playedPos();
uint32_t lastSoundMs();   // millis() when the speaker last played real audio (not counting music)

// Music (mono, MUSIC_RATE): a second, smaller queue that plays only while the one above is empty, so speech, chimes and
// announcements play over it and the music carries on afterwards. Nothing else above counts it: playing(),
// speaking() and lastSoundMs() stay about speech, so the rest of the device behaves as before.
constexpr uint32_t MUSIC_QUEUE = MUSIC_RATE * 4;  // samples
size_t playMusic(const int16_t* mono, size_t samples);  // returns the samples accepted
size_t musicSpace();
void stopMusic();         // drop the queued music, at once
uint32_t musicPlayedPos();  // music samples that have gone to the speaker since start-up
uint32_t lastMusicMs();   // millis() when the speaker last played music
uint8_t level();          // current output loudness 0-255, for the animation
void chime(Chime c);
void dump();  // logs the codec registers (diagnostics)

}  // namespace audio

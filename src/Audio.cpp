// ES8311 set-up follows Espressif's es8311 component (esp-bsp / esp-idf examples, Apache-2.0): reset, MCLK from
// its pin at 256 x the bus rate, slave I2S with 16-bit words, DAC and output stage powered. On this board the ES8311
// only plays; the microphones come through the ES7210, set up as in Espressif's esp_codec_dev es7210.c
// (Apache-2.0): slave, 16-bit, all four inputs in TDM (MIC1 and MIC2 are the microphones, MIC3 a copy of the
// speaker output: the echo reference). Both share the ESP32's one full-duplex I2S port, which is the clock master
// and runs four 16-bit slots per frame both ways (BCLK 64 x 32 kHz); the ES8311 reads its sample from the first.
// Both codecs derive their clocks as ratios of MCLK (256 x the sample rate), so the same register values that
// Espressif's tables give for 16 kHz serve 32 kHz. The I2S side uses the legacy driver of the Arduino ESP32
// core 2.x.
#include "Audio.h"

#include "Board.h"
#include "Expander.h"

#include <Arduino.h>
#include <Wire.h>
#include <driver/i2s.h>
#include <math.h>

#include <atomic>

namespace audio {
namespace {

constexpr uint8_t CODEC = board::ES8311_ADDR;
constexpr uint8_t ADC = board::ES7210_ADDR;
constexpr uint8_t MIC_GAIN = 10;  // ES7210 PGA, 3 dB steps: 30 dB
constexpr int PIN_MCLK = board::I2S_MCLK, PIN_BCLK = board::I2S_BCLK, PIN_WS = board::I2S_WS,
              PIN_DOUT = board::I2S_DOUT, PIN_DIN = board::I2S_DIN;
constexpr i2s_port_t PORT = I2S_NUM_0;
constexpr int SLOTS = 4;  // TDM slots per frame, both ways
constexpr size_t FRAME_BYTES = SLOTS * sizeof(int16_t);

constexpr uint32_t RING = RATE * 60;           // one minute of queued speech, in PSRAM (1.9 MB)
constexpr uint32_t PREBUFFER = RATE * 3 / 10;  // start once 300 ms is queued (rides out WiFi hiccups)...
constexpr uint32_t PREBUFFER_MS = 400;         // ...or this long after the first sample (short clips)
constexpr uint32_t AMP_OFF_AFTER_MS = 500;
// Half-band filter for the 2x rate changes: the odd taps (the even ones are 0, the centre 0.5). Kaiser-windowed
// sinc: flat to 6.5 kHz, -6 dB at 8 kHz, below -70 dB from 10 kHz.
constexpr int HB = 8;
constexpr float HB_TAP[HB] = {0.3152762f, -0.0966847f, 0.0489385f, -0.0268434f,
                              0.0144031f, -0.0071347f, 0.0030680f, -0.0010229f};
constexpr int HB_SPAN = 2 * HB - 1;  // input samples either side of the centre the decimator reads
     // silence before the amplifier goes off
constexpr int AMP_WAKE_MS = 200;               // silence after it comes on: sound sent sooner is lost

bool ready = false;
uint8_t volume = 70;
volatile bool micOn = false;

int16_t* ring = nullptr;
std::atomic<uint32_t> head{0};  // free-running sample counters: producer writes head, player moves tail
std::atomic<uint32_t> tail{0};
std::atomic<bool> flushReq{false};
std::atomic<uint32_t> flushTo{0};  // stop() drops what was queued up to here, not what comes after
std::atomic<uint32_t> musicHead{0};  // the music queue, the same way
std::atomic<uint32_t> musicTail{0};
std::atomic<bool> musicFlushReq{false};
int16_t* musicRing = nullptr;
float upHist[2 * HB] = {0};  // speech interpolator: the last 2*HB speech samples, newest last (player task)
int16_t* micBus = nullptr;   // one read of bus-rate frames (PSRAM)
int16_t* micWork = nullptr;  // per slot: 2*HB_SPAN samples carried over, then the new ones (PSRAM)
constexpr size_t MIC_MAX_FRAMES = 320;  // 16 kHz frames per readMic() call at most
volatile bool lastWasMusic = false;  // what the player sent last: music, or speech and chimes
volatile uint32_t musicMs = 0;
volatile bool ampOn = false;
volatile uint32_t soundMs = 0;
volatile uint8_t outLevel = 0;

// DAC volume (register 0x32, 0.5 dB steps, 0xBF = 0 dB): 100% is 0 dB, each percent 0.3 dB less (1% = -30 dB).
uint8_t volumeReg(uint8_t percent) { return percent == 0 ? 0 : 0xBF - (100 - percent) * 60 / 100; }

void amp(bool on) { expander::setAmp(on); }

bool writeTo(uint8_t addr, uint8_t reg, uint8_t v) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}

uint8_t readFrom(uint8_t addr, uint8_t reg) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(addr, (uint8_t)1) != 1) return 0;
    return Wire.read();
}

bool adcWrite(uint8_t reg, uint8_t v) { return writeTo(ADC, reg, v); }
void adcUpdate(uint8_t reg, uint8_t mask, uint8_t v) { adcWrite(reg, (readFrom(ADC, reg) & ~mask) | (v & mask)); }

bool write(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(CODEC);
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}

uint8_t read(uint8_t reg) {
    Wire.beginTransmission(CODEC);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(CODEC, (uint8_t)1) != 1) return 0;
    return Wire.read();
}

bool codecInit() {
    if (!write(0x00, 0x1F)) return false;  // reset
    delay(20);
    write(0x00, 0x00);
    write(0x00, 0x80);  // power on, slave mode
    write(0x01, 0x3F);  // all clocks on, MCLK from the MCLK pin
    // Clock dividers for MCLK 4.096 MHz, 16 kHz: pre_div 1, x1, adc/dac div 1, single speed, LRCK 256, BCLK /4.
    write(0x02, (read(0x02) & 0x07) | (0 << 5) | (0 << 3));
    write(0x03, 0x10);
    write(0x04, 0x10);
    write(0x05, 0x00);
    write(0x06, (read(0x06) & 0xC0) | 0x03);  // SCLK not inverted, BCLK divider 4
    write(0x07, read(0x07) & 0xC0);
    write(0x08, 0xFF);
    write(0x09, 0x0C);  // serial in: I2S, 16-bit
    write(0x0A, 0x4C);  // serial out: I2S, 16-bit, muted (the ES7210 sends the microphones)
    write(0x0D, 0x01);  // analog power up
    write(0x0E, 0x02);  // PGA and ADC modulator on
    write(0x12, 0x00);  // DAC on
    write(0x13, 0x10);  // output to the headphone/amp driver
    write(0x1C, 0x6A);  // ADC: equaliser bypass, DC offset removed
    write(0x37, 0x08);  // DAC equaliser bypass
    // DAC unmuted. The soft reset above doesn't clear this register, and other firmware (the board's factory
    // one) can leave it muted.
    write(0x31, read(0x31) & 0x9F);
    return true;
}

// ADC mute (registers 0x14/0x15, two bits each), as Espressif's driver does it.
void adcMute(bool mute) {
    adcUpdate(0x14, 0x03, mute ? 0x03 : 0x00);
    adcUpdate(0x15, 0x03, mute ? 0x03 : 0x00);
}

// All four inputs powered, with the gain (MIC3, the speaker loopback, is weak and needs it too), sent as TDM.
void adcSelectMics() {
    for (uint8_t r = 0x43; r <= 0x46; r++) adcUpdate(r, 0x10, 0x00);
    adcWrite(0x4B, 0xFF);
    adcWrite(0x4C, 0xFF);
    adcUpdate(0x01, 0x0B, 0x00);  // MIC1/2 clocks on
    adcWrite(0x4B, 0x00);         // MIC1/2 bias, ADC and PGA powered
    adcUpdate(0x01, 0x15, 0x00);  // MIC3/4 clocks on
    adcWrite(0x4C, 0x00);         // MIC3/4 powered
    for (uint8_t r = 0x43; r <= 0x46; r++) {
        adcUpdate(r, 0x10, 0x10);
        adcUpdate(r, 0x0F, MIC_GAIN);
    }
    adcWrite(0x12, 0x02);  // TDM: the four channels on the one data line
}

bool adcInit() {
    if (!adcWrite(0x00, 0xFF)) return false;  // reset
    adcWrite(0x00, 0x41);
    adcWrite(0x01, 0x3F);  // clocks off while setting up
    adcWrite(0x09, 0x30);  // chip state cycle
    adcWrite(0x0A, 0x30);  // power-on state cycle
    adcWrite(0x23, 0x2A);  // high-pass filters
    adcWrite(0x22, 0x0A);
    adcWrite(0x20, 0x0A);
    adcWrite(0x21, 0x2A);
    adcUpdate(0x08, 0x01, 0x00);  // slave
    adcWrite(0x40, 0x43);         // analog: VDDA 3.3 V, VMID 5 kOhm start
    adcWrite(0x41, 0x70);         // MIC1/2 bias 2.87 V
    adcWrite(0x42, 0x70);         // MIC3/4 bias 2.87 V
    adcWrite(0x07, 0x20);         // OSR
    adcWrite(0x02, 0xC1);         // MCLK 4.096 MHz at 16 kHz: adc_div 1, doubler, DLL
    adcSelectMics();
    const uint8_t clocks = readFrom(ADC, 0x01);
    adcWrite(0x11, (readFrom(ADC, 0x11) & 0x1C) | 0x60);  // 16-bit, standard I2S
    // Start.
    adcWrite(0x01, clocks);
    adcWrite(0x06, 0x00);  // power up
    adcWrite(0x40, 0x43);
    for (uint8_t r = 0x47; r <= 0x4A; r++) adcWrite(r, 0x08);
    adcSelectMics();
    adcWrite(0x40, 0x43);
    adcWrite(0x00, 0x71);
    adcWrite(0x00, 0x41);
    return true;
}

void writeSilence(int ms) {
    static int16_t zeros[256 * SLOTS] = {0};
    int frames = BUS_RATE * ms / 1000;
    while (frames > 0) {
        const int n = frames > 256 ? 256 : frames;
        size_t done;
        i2s_write(PORT, zeros, n * FRAME_BYTES, &done, portMAX_DELAY);
        frames -= n;
    }
}

void ampOff() {
    writeSilence(120);  // flush the DMA buffers before the amplifier goes off
    amp(false);
    i2s_zero_dma_buffer(PORT);
    for (float& v : upHist) v = 0;
    ampOn = false;
    outLevel = 0;
}

// Drains the ring into I2S. The I2S write blocks, which paces this task at the sample rate.
void player(void*) {
    static int16_t st[256 * SLOTS];
    uint32_t firstMs = 0, idleSince = 0, underruns = 0, played = 0;
    bool waiting = false;
    float smooth = 0;
    for (;;) {
        if (flushReq.exchange(false)) {
            const uint32_t to = flushTo.load();
            if ((int32_t)(to - tail.load()) > 0) {
                Serial.printf("[audio] stop: %u ms of queued speech dropped\n", (unsigned)((to - tail.load()) * 1000 / RATE));
                tail.store(to);
            }
            waiting = false;
        }
        if (musicFlushReq.exchange(false)) musicTail.store(musicHead.load());
        // Speech first; music only while no speech is queued.
        const uint32_t speech = head.load() - tail.load();
        const uint32_t music = musicHead.load() - musicTail.load();
        const bool fromMusic = speech == 0 && music > 0;
        const uint32_t avail = fromMusic ? music : speech;
        if (!ampOn) {
            if (avail == 0) {
                waiting = false;
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            if (!waiting) {
                waiting = true;
                firstMs = millis();
            }
            if (avail < PREBUFFER && millis() - firstMs < PREBUFFER_MS) {
                vTaskDelay(pdMS_TO_TICKS(5));
                continue;
            }
            waiting = false;
            amp(true);
            ampOn = true;
            writeSilence(AMP_WAKE_MS);  // let the amplifier wake before the first word
        }
        if (avail == 0) {  // a gap in the stream, or the end of it
            if (!idleSince) {
                idleSince = millis();
                underruns++;
            }
            if (millis() - idleSince > AMP_OFF_AFTER_MS) {
                // Every gap but the last was the network falling behind the speech.
                Serial.printf("[audio] played %u ms, %u gaps\n", (unsigned)(played * 1000 / BUS_RATE), (unsigned)(underruns - 1));
                played = 0;
                underruns = 0;
                ampOff();
                idleSince = 0;
                smooth = 0;
            } else {
                writeSilence(10);
                smooth *= 0.7f;
                outLevel = (uint8_t)smooth;
            }
            continue;
        }
        idleSince = 0;
        // Music is at the bus rate; speech goes through the interpolator, two bus frames per sample.
        const uint32_t n = fromMusic ? (avail > 256 ? 256 : avail) : (avail > 128 ? 128 : avail);
        uint32_t frames = n;
        float sum = 0;
        if (fromMusic) {
            const uint32_t t = musicTail.load();
            for (uint32_t i = 0; i < n; i++) {
                const int16_t v = musicRing[(t + i) % MUSIC_QUEUE];
                for (int k = 0; k < SLOTS; k++) st[SLOTS * i + k] = v;
                sum += (float)v * v;
            }
            musicTail.store(t + n);
        } else {
            const uint32_t t = tail.load();
            for (uint32_t i = 0; i < n; i++) {
                const int16_t v = ring[(t + i) % RING];
                sum += (float)v * v;
                memmove(upHist, upHist + 1, sizeof upHist - sizeof(float));
                upHist[2 * HB - 1] = v;
                // The sample HB-1 back, then the point halfway to the next one.
                float mid = 0;
                for (int k = 0; k < HB; k++) mid += 2 * HB_TAP[k] * (upHist[HB - 1 - k] + upHist[HB + k]);
                const int16_t a = (int16_t)upHist[HB - 1];
                const int16_t b = (int16_t)(mid > 32767.f ? 32767.f : mid < -32768.f ? -32768.f : mid);
                for (int k = 0; k < SLOTS; k++) {
                    st[SLOTS * (2 * i) + k] = a;
                    st[SLOTS * (2 * i + 1) + k] = b;
                }
            }
            tail.store(t + n);
            frames = 2 * n;
        }
        lastWasMusic = fromMusic;
        played += frames;
        // Loudness for the animation: RMS on a rough log scale, smoothed.
        const float rms = sqrtf(sum / n);
        const float lvl = rms < 50 ? 0 : fminf(255.f, (log10f(rms) - 1.7f) * 120.f);
        smooth = lvl > smooth ? lvl : smooth * 0.85f + lvl * 0.15f;
        outLevel = (uint8_t)smooth;
        if (fromMusic) musicMs = millis();
        else soundMs = millis();
        size_t done;
        i2s_write(PORT, st, frames * FRAME_BYTES, &done, portMAX_DELAY);
    }
}

void tone(float hz, int ms, float amp) {
    static int16_t buf[256];
    const int total = RATE * ms / 1000, fade = RATE / 200;  // 5 ms fades
    for (int i = 0; i < total;) {
        int n = 0;
        for (; n < 256 && i < total; n++, i++) {
            float env = 1;
            if (i < fade) env = (float)i / fade;
            if (total - i < fade) env = (float)(total - i) / fade;
            buf[n] = (int16_t)(sinf(2 * PI * hz * i / RATE) * amp * env * 32767);
        }
        play(buf, n);
    }
}

}  // namespace

bool begin() {
    amp(false);
    ring = (int16_t*)ps_malloc(RING * sizeof(int16_t));
    musicRing = (int16_t*)ps_malloc(MUSIC_QUEUE * sizeof(int16_t));
    micBus = (int16_t*)ps_malloc(MIC_MAX_FRAMES * 2 * FRAME_BYTES);
    micWork = (int16_t*)ps_calloc(SLOTS * (2 * HB_SPAN + 2 * MIC_MAX_FRAMES), sizeof(int16_t));
    if (!ring || !musicRing || !micBus || !micWork) return false;

    i2s_config_t cfg = {};
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_RX);
    cfg.sample_rate = BUS_RATE;
    cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    cfg.channel_format = I2S_CHANNEL_FMT_MULTIPLE;
    cfg.chan_mask = (i2s_channel_t)(I2S_TDM_ACTIVE_CH0 | I2S_TDM_ACTIVE_CH1 | I2S_TDM_ACTIVE_CH2 | I2S_TDM_ACTIVE_CH3);
    cfg.total_chan = SLOTS;
    cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    cfg.intr_alloc_flags = 0;
    cfg.dma_buf_count = 6;  // 6 x 256 frames: 48 ms at 32 kHz each way, in DMA-capable RAM that TLS also needs
    cfg.dma_buf_len = 256;
    cfg.use_apll = false;
    cfg.tx_desc_auto_clear = true;
    cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    if (i2s_driver_install(PORT, &cfg, 0, nullptr) != ESP_OK) return false;
    i2s_pin_config_t pins = {};
    pins.mck_io_num = PIN_MCLK;
    pins.bck_io_num = PIN_BCLK;
    pins.ws_io_num = PIN_WS;
    pins.data_out_num = PIN_DOUT;
    pins.data_in_num = PIN_DIN;
    if (i2s_set_pin(PORT, &pins) != ESP_OK) return false;
    delay(10);  // MCLK running before the codec is set up

    if (!codecInit()) return false;
    write(0x32, volumeReg(volume));
    if (!adcInit()) Serial.println("[audio] ES7210 (microphones) not answering");
    adcMute(!micOn);
    xTaskCreatePinnedToCore(player, "speaker", 4096, nullptr, 5, nullptr, 0);
    ready = true;
    return true;
}

void dump() {
    Serial.print("[audio] ES8311");
    for (uint8_t r : {0x00, 0x01, 0x02, 0x06, 0x09, 0x0A, 0x0D, 0x0E, 0x12, 0x13, 0x14, 0x31, 0x32, 0x37, 0xFD})
        Serial.printf(" %02x=%02x", r, read(r));
    Serial.print("\n[audio] ES7210");
    for (uint8_t r : {0x00, 0x01, 0x02, 0x06, 0x08, 0x11, 0x12, 0x14, 0x15, 0x40, 0x43, 0x44, 0x4B, 0x4C})
        Serial.printf(" %02x=%02x", r, readFrom(ADC, r));
    Serial.printf("\n[audio] amp %s, queued %u\n", ampOn ? "on" : "off", (unsigned)(head.load() - tail.load()));
}

void setVolume(uint8_t percent) {
    volume = percent > 100 ? 100 : percent;
    if (ready) write(0x32, volumeReg(volume));
}

void setMic(bool on) {
    micOn = on;
    if (ready) adcMute(!on);
}

// Reads 2 x frames bus-rate frames and decimates each slot to 16 kHz with the half-band filter. The filter's
// history carries over between calls (delay: HB_SPAN bus samples, under 0.5 ms, the same for every slot, so the
// echo reference stays aligned with the microphone).
size_t readMic(int16_t* slots, size_t frames, uint32_t waitMs) {
    if (!ready || !micOn) return 0;
    if (frames > MIC_MAX_FRAMES) frames = MIC_MAX_FRAMES;
    const size_t want = 2 * frames * FRAME_BYTES;
    size_t got = 0;
    i2s_read(PORT, micBus, want, &got, pdMS_TO_TICKS(waitMs));
    if (got != want) return 0;  // a short read only happens when the bus stalls; drop it
    const size_t in = 2 * frames, carry = 2 * HB_SPAN, stride = carry + 2 * MIC_MAX_FRAMES;
    for (int s = 0; s < SLOTS; s++) {
        int16_t* w = micWork + s * stride;
        for (size_t i = 0; i < in; i++) w[carry + i] = micBus[SLOTS * i + s];
        for (size_t m = 0; m < frames; m++) {
            const int16_t* c = w + HB_SPAN + 2 * m;  // centre: HB_SPAN samples behind, so HB_SPAN ahead are there
            float y = 0.5f * c[0];
            for (int k = 0; k < HB; k++) y += HB_TAP[k] * (c[-(2 * k + 1)] + c[2 * k + 1]);
            slots[SLOTS * m + s] = (int16_t)(y > 32767.f ? 32767.f : y < -32768.f ? -32768.f : y);
        }
        memmove(w, w + in, carry * sizeof(int16_t));
    }
    return frames;
}

size_t play(const int16_t* mono, size_t n) {
    if (!ready) return 0;
    const uint32_t h = head.load(), t = tail.load();
    const uint32_t space = RING - (h - t);
    if (n > space) n = space;
    for (size_t i = 0; i < n; i++) ring[(h + i) % RING] = mono[i];
    head.store(h + n);
    return n;
}

void stop() {
    flushTo = head.load();
    flushReq = true;
}

// The amplifier also stays on for music; that isn't "playing" for the rest of the device.
bool playing() { return head.load() != tail.load() || (ampOn && !lastWasMusic); }

bool speaking() { return head.load() != tail.load() || millis() - soundMs < 200; }

uint32_t queuedPos() { return head.load(); }
uint32_t playedPos() { return tail.load(); }

uint32_t lastSoundMs() { return soundMs; }

size_t musicSpace() { return MUSIC_QUEUE - (musicHead.load() - musicTail.load()); }

size_t playMusic(const int16_t* mono, size_t n) {
    if (!ready) return 0;
    const uint32_t h = musicHead.load();
    const size_t space = musicSpace();
    if (n > space) n = space;
    for (size_t i = 0; i < n; i++) musicRing[(h + i) % MUSIC_QUEUE] = mono[i];
    musicHead.store(h + n);
    return n;
}

void stopMusic() { musicFlushReq = true; }

uint32_t musicPlayedPos() { return musicTail.load(); }

uint32_t lastMusicMs() { return musicMs; }

uint8_t level() { return outLevel; }

void chime(Chime c) {
    switch (c) {
        case Chime::Listen: tone(880, 70, 0.18f); tone(1320, 90, 0.18f); break;
        case Chime::Done: tone(1320, 70, 0.14f); tone(880, 90, 0.14f); break;
        case Chime::Error: tone(330, 220, 0.2f); break;
        case Chime::Alarm:
            for (int i = 0; i < 3; i++) {
                tone(1568, 140, 0.35f);
                tone(0, 90, 0);  // silence
            }
            break;
        case Chime::VolumeUp: tone(1319, 70, 0.2f); break;    // high: louder
        case Chime::VolumeDown: tone(784, 70, 0.2f); break;   // low: quieter
        case Chime::Attention: tone(988, 120, 0.25f); tone(0, 60, 0); tone(1319, 120, 0.25f); tone(0, 60, 0); tone(1568, 180, 0.25f); break;
    }
}

}  // namespace audio

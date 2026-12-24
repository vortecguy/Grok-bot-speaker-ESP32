#include "Notices.h"

#include <LittleFS.h>

#include <atomic>
#include <cstdlib>

#include "Audio.h"
#include "Memory.h"

namespace notices {
namespace {

constexpr const char* DIR = "/notices";
constexpr const char* INFO = "/notices/info.txt";  // the voice and wording the clips were recorded with
constexpr uint32_t FIRST_TRY_MS = 30000;            // after start-up: let the rest settle first
constexpr uint32_t RETRY_MS = 10 * 60 * 1000UL;     // after a recording that didn't get them all
constexpr int QUIET = 400;                          // trimmed from each end of a clip
constexpr size_t N = (size_t)Id::Count;
constexpr uint16_t ALL = (1u << N) - 1;

const char* const TEXT[N] = {
    "I'm not connected to WiFi.",
    "I'm not signed in. Add your xAI API key on the settings page.",
    "xAI didn't accept the API key. Check it on the settings page.",
    "I can't reach xAI. Check the internet connection.",
    "xAI isn't responding. Try again in a minute.",
    "The connection to xAI dropped.",
    "xAI is getting too many requests. Try again in a minute.",
    "xAI returned an error. Try again in a minute.",
    "The microphone is off. Double-tap the button to turn it on.",
    "I'm updating my software. I'll be back in about a minute.",
    "My software update is finished.",
    "The software update didn't install. I'm still on the previous version.",
    "The new software didn't work, so I went back to the previous version.",
};

const char INSTRUCTIONS[] =
    "You record short status messages for a voice assistant device. Each message you receive contains one sentence "
    "in quotes: say exactly that sentence, word for word, in a calm and friendly tone. Say nothing else: no greeting, "
    "no comment, no question. Say xAI as 'x A I'.";

std::atomic<uint16_t> have{0};      // the clips on file, one bit per Id
std::atomic<uint32_t> gen{0};       // changes with the voice: a recording for an older one is thrown away
uint32_t recGen = 0;
String loadedFor;                   // the voice the clips are checked for
bool tried = false;
uint32_t lastTry = 0;
// The recording session's lines (the prompts) and which notice each is.
String prompts[N];
const char* lines[N];
uint8_t lineId[N];

String path(size_t i) { return String(DIR) + "/" + i + ".pcm"; }

String signature(const String& voice) {
    uint32_t h = 5381;
    for (const char* t : TEXT)
        for (const char* p = t; *p; p++) h = h * 33 + (uint8_t)*p;
    return voice + " " + String(h, HEX);
}

// Checks the clips on file against the voice: different voice or wording, and they are all deleted.
void refresh(const String& voice) {
    memory::Files fs;
    if (!fs.ok) return;
    const String sig = signature(voice);
    String stored;
    if (File f = LittleFS.open(INFO, "r")) {
        stored = f.readString();
        f.close();
    }
    uint16_t h = 0;
    if (stored == sig) {
        for (size_t i = 0; i < N; i++)
            if (LittleFS.exists(path(i))) h |= 1u << i;
    } else {
        for (size_t i = 0; i < N; i++) LittleFS.remove(path(i));
        LittleFS.mkdir(DIR);
        if (File f = LittleFS.open(INFO, "w")) {
            f.print(sig);
            f.close();
        }
        if (stored.length()) Serial.println("[notices] the voice changed: recording them again");
    }
    have = h;
    Serial.printf("[notices] %u of %u recorded for the voice %s\n", (unsigned)__builtin_popcount(h), (unsigned)N,
                  voice.c_str());
}

// A line's audio from the recording session (on the grok task): trimmed of silence and saved.
void onClip(uint8_t line, const int16_t* pcm, size_t n) {
    if (recGen != gen.load() || line >= N) return;
    const size_t id = lineId[line];
    size_t a = 0, b = n;
    while (a < n && std::abs(pcm[a]) < QUIET) a++;
    while (b > a && std::abs(pcm[b - 1]) < QUIET) b--;
    a = a > audio::RATE / 20 ? a - audio::RATE / 20 : 0;  // keep 50 ms before the first sound
    b = std::min(n, b + audio::RATE / 5);                  // and 200 ms after the last
    if (b - a < audio::RATE / 2) {
        Serial.printf("[notices] '%s': too short (%u ms), not kept\n", TEXT[id], (unsigned)((b - a) * 1000 / audio::RATE));
        return;
    }
    memory::Files fs;
    if (!fs.ok) return;
    File f = LittleFS.open(path(id), "w");
    if (!f) return;
    const size_t bytes = (b - a) * 2;
    const bool ok = f.write((const uint8_t*)(pcm + a), bytes) == bytes;
    f.close();
    if (!ok) {
        LittleFS.remove(path(id));
        return;
    }
    have |= 1u << id;
    Serial.printf("[notices] recorded '%s' (%.1f s)\n", TEXT[id], (b - a) / (float)audio::RATE);
}

void record(const String& apiKey, const String& voice) {
    uint8_t n = 0;
    const uint16_t h = have;
    for (size_t i = 0; i < N; i++) {
        if (h & (1u << i)) continue;
        prompts[n] = String("\"") + TEXT[i] + "\"";
        lines[n] = prompts[n].c_str();
        lineId[n] = i;
        n++;
    }
    grok::Session s;
    s.apiKey = apiKey;
    s.voice = voice;
    s.instructions = INSTRUCTIONS;
    s.webSearch = false;
    s.chimes = false;
    s.bargeIn = false;
    s.lines = lines;
    s.nLines = n;
    s.onClip = onClip;
    recGen = gen;
    if (grok::start(s)) Serial.printf("[notices] recording %u in Grok's voice\n", n);
}

void play(Id id, bool toneIfMissing) {
    const size_t i = (size_t)id;
    if (i >= N) return;
    Serial.printf("[notices] %s\n", TEXT[i]);
    bool played = false;
    if (have & (1u << i)) {
        memory::Files fs;
        if (fs.ok) {
            if (File f = LittleFS.open(path(i), "r")) {
                const size_t bytes = f.size() & ~(size_t)1;
                int16_t* pcm = (int16_t*)ps_malloc(bytes);
                if (pcm && f.read((uint8_t*)pcm, bytes) == bytes) {
                    audio::play(pcm, bytes / 2);
                    played = true;
                }
                free(pcm);
                f.close();
            }
        }
    }
    if (!played && toneIfMissing) audio::chime(audio::Chime::Error);  // not recorded yet
}

}  // namespace

void loop(bool canRecord, const String& apiKey, const String& voice) {
    if (voice != loadedFor) {
        if (grok::recording()) grok::end();  // it's for the old voice
        gen++;
        loadedFor = voice;
        refresh(voice);
        tried = false;
    }
    if (have == ALL || !canRecord || grok::recording() || millis() < FIRST_TRY_MS) return;
    if (tried && millis() - lastTry < RETRY_MS) return;
    tried = true;
    lastTry = millis();
    record(apiKey, voice);
}

void say(Id id) { play(id, true); }

bool recorded(Id id) { return (size_t)id < N && (have & (1u << (size_t)id)); }

void sayFault(grok::Fault f) {  // the error tone has already played
    switch (f) {
        case grok::Fault::None: return;
        case grok::Fault::CantReach: return play(Id::CantReach, false);
        case grok::Fault::BadKey: return play(Id::BadKey, false);
        case grok::Fault::TooBusy: return play(Id::TooBusy, false);
        case grok::Fault::ServiceError: return play(Id::ServiceError, false);
        case grok::Fault::NoAnswer: return play(Id::NoAnswer, false);
        case grok::Fault::Dropped: return play(Id::Dropped, false);
    }
}

}  // namespace notices

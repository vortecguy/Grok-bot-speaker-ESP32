#include "Memory.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <vector>

namespace memory {
namespace {

constexpr const char* NOTES_FILE = "/notes.json";
constexpr const char* LAST_FILE = "/last.txt";
constexpr size_t MAX_NOTES = 40, MAX_NOTE = 200;
constexpr size_t MAX_TRANSCRIPT = 8000;  // characters kept of a conversation: the end of a long one

SemaphoreHandle_t lock = nullptr;
bool mounted = false;  // the file system works (it is mounted only while in use: ~2 KB of internal RAM, which
                       // the TLS connection to xAI needs)
std::vector<String> notes;
String current;          // this conversation so far
bool userSpoke = false;  // only conversations the user took part in are kept (not a lone reminder)

struct Lock {
    Lock() { xSemaphoreTake(lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(lock); }
};

struct Fs {  // mounted for as long as this lives
    bool ok;
    Fs() : ok(mounted && LittleFS.begin(false)) {}
    ~Fs() {
        if (ok) LittleFS.end();
    }
};

String result(const String& msg) {
    JsonDocument d;
    d["result"] = msg;
    String s;
    serializeJson(d, s);
    return s;
}

void saveNotes() {  // with the lock held
    Fs fs;
    if (!fs.ok) return;
    JsonDocument d;
    JsonArray a = d.to<JsonArray>();
    for (const String& n : notes) a.add(n);
    File f = LittleFS.open(NOTES_FILE, "w");
    if (!f) return;
    serializeJson(d, f);
    f.close();
}

String readLast() {  // with the lock held
    Fs fs;
    if (!fs.ok || !LittleFS.exists(LAST_FILE)) return String();
    File f = LittleFS.open(LAST_FILE, "r");
    if (!f) return String();
    String s = f.readString();
    f.close();
    return s;
}

void trimFront(String& s) {  // keeps the last MAX_TRANSCRIPT characters, from the start of a line
    if (s.length() <= MAX_TRANSCRIPT) return;
    int cut = s.length() - MAX_TRANSCRIPT;
    const int nl = s.indexOf('\n', cut);
    if (nl >= 0) cut = nl + 1;
    s = "(earlier part left out)\n" + s.substring(cut);
}

String startedText() {
    const time_t now = time(nullptr);
    if (now < 1700000000) return String();
    char b[48];
    strftime(b, sizeof b, "%A, %B %d at %H:%M", localtime(&now));
    return b;
}

String lower(String s) {
    s.toLowerCase();
    return s;
}

}  // namespace

Files::Files() {
    xSemaphoreTake(lock, portMAX_DELAY);
    ok = mounted && LittleFS.begin(false);
}

Files::~Files() {
    if (ok) LittleFS.end();
    xSemaphoreGive(lock);
}

void begin() {
    lock = xSemaphoreCreateMutex();
    mounted = LittleFS.begin(true);  // formats the empty partition on first use
    if (!mounted) {
        Serial.println("[memory] file system not available: nothing is kept between conversations");
        return;
    }
    File f = LittleFS.open(NOTES_FILE, "r");
    if (f) {
        JsonDocument d;
        if (!deserializeJson(d, f))
            for (JsonVariant v : d.as<JsonArray>()) notes.push_back(v.as<String>());
        f.close();
    }
    Serial.printf("[memory] %u notes, last conversation %s\n", (unsigned)notes.size(),
                  LittleFS.exists(LAST_FILE) ? "kept" : "none");
    LittleFS.end();
}

String instructions() {
    Lock l;
    String s =
        " Conversations don't carry over on their own. When the user tells you a lasting fact about themselves or "
        "their home (where they live, names of family or pets, preferences) or asks you to remember something, save "
        "it with remember; use forget when asked to. If the user asks to continue the last conversation, or refers "
        "to something said in an earlier one, call recall_last_conversation first.";
    if (!notes.empty()) {
        s += " What you know about the user from earlier conversations:";
        for (const String& n : notes) s += " " + n + (n.endsWith(".") ? "" : ".");
    }
    return s;
}

String functionsJson() {
    return R"JSON({"type":"function","name":"remember","description":"Save a lasting fact about the user or their home so you know it in future conversations, e.g. where they live or a family member's name. One short sentence in the third person, e.g. 'The user lives in Dallas, Texas.'","parameters":{"type":"object","properties":{"fact":{"type":"string"}},"required":["fact"]}},
{"type":"function","name":"forget","description":"Remove saved facts that contain a word or phrase, or all of them with 'all'.","parameters":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}},
{"type":"function","name":"recall_last_conversation","description":"Read the transcript of the previous conversation on this device, to continue it or answer questions about it.","parameters":{"type":"object","properties":{}}})JSON";
}

bool call(const String& name, const String& args, String& out) {
    JsonDocument a;
    deserializeJson(a, args);
    if (name == "remember") {
        String fact = a["fact"] | "";
        fact.trim();
        if (fact.isEmpty()) return out = result("Error: say what to remember."), true;
        if (fact.length() > MAX_NOTE) fact = fact.substring(0, MAX_NOTE);
        Lock l;
        for (const String& n : notes)
            if (n.equalsIgnoreCase(fact)) return out = result("Already saved."), true;
        if (notes.size() >= MAX_NOTES) notes.erase(notes.begin());  // the oldest goes
        notes.push_back(fact);
        saveNotes();
        out = result(mounted ? "Saved." : "Saved until the device restarts (no storage).");
        return true;
    }
    if (name == "forget") {
        const String what = lower(a["text"] | "");
        Lock l;
        size_t gone = 0;
        if (what == "all") {
            gone = notes.size();
            notes.clear();
        } else if (what.length()) {
            for (size_t i = 0; i < notes.size();) {
                if (lower(notes[i]).indexOf(what) >= 0) {
                    notes.erase(notes.begin() + i);
                    gone++;
                } else {
                    i++;
                }
            }
        }
        if (gone) saveNotes();
        out = result(gone ? "Forgot " + String(gone) + (gone == 1 ? " fact." : " facts.")
                          : String("Nothing saved matches that."));
        return true;
    }
    if (name == "recall_last_conversation") {
        Lock l;  // the file system is mounted and unmounted under the lock
        const String last = readLast();
        if (last.isEmpty()) return out = result("There is no earlier conversation saved."), true;
        // Continuing it: the old conversation becomes the start of this one, so it carries on next time too.
        current = last + "--- continued ---\n" + current;
        trimFront(current);
        out = result("The previous conversation:\n" + last);
        return true;
    }
    return false;
}

void heard(const char* who, const char* text) {
    if (!text || !*text) return;
    Lock l;
    if (current.isEmpty()) {
        const String when = startedText();
        if (when.length()) current = "Conversation on " + when + "\n";
    }
    current += String(who) + ": " + text + "\n";
    if (!strcmp(who, "User")) userSpoke = true;
    trimFront(current);
}

void conversationEnded() {
    Lock l;
    Fs fs;
    if (userSpoke && fs.ok) {
        File f = LittleFS.open(LAST_FILE, "w");
        if (f) {
            f.print(current);
            f.close();
        }
    }
    current = "";
    userSpoke = false;
}

void eraseAll() {
    Lock l;
    notes.clear();
    current = "";
    userSpoke = false;
    Fs fs;
    if (!fs.ok) return;
    LittleFS.remove(NOTES_FILE);
    LittleFS.remove(LAST_FILE);
    Serial.println("[memory] erased");
}

}  // namespace memory

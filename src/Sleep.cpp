#include "Sleep.h"

#include <Preferences.h>
#include <time.h>

namespace sleepmode {

namespace {

constexpr int DEFAULT_WAKE = 7 * 60;
constexpr time_t VALID = 1700000000;  // before this the clock isn't set

int fromMin = -1, toMin = -1;
time_t sleepUntil = 0;  // "I'm going to bed": on until then
time_t awakeUntil = 0;  // "good morning" during the sleep hours: off until then
bool loaded = false;
Preferences prefs;

void load() {
    if (loaded) return;
    loaded = true;
    prefs.begin("sleep", false);
    sleepUntil = (time_t)prefs.getLong64("until", 0);
    awakeUntil = (time_t)prefs.getLong64("awake", 0);
}

void save() {
    prefs.putLong64("until", (int64_t)sleepUntil);
    prefs.putLong64("awake", (int64_t)awakeUntil);
}

int minuteOfDay(time_t t) {
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_hour * 60 + lt.tm_min;
}

// The next time the clock shows `minutes` after `t` (today or tomorrow), local time.
time_t next(time_t t, int minutes) {
    struct tm lt;
    localtime_r(&t, &lt);
    lt.tm_hour = minutes / 60;
    lt.tm_min = minutes % 60;
    lt.tm_sec = 0;
    lt.tm_isdst = -1;
    time_t at = mktime(&lt);
    if (at <= t) {
        lt.tm_mday += 1;
        lt.tm_isdst = -1;
        at = mktime(&lt);
    }
    return at;
}

bool inHours(time_t t) {
    if (fromMin < 0 || toMin < 0 || fromMin == toMin) return false;
    const int m = minuteOfDay(t);
    return fromMin < toMin ? (m >= fromMin && m < toMin) : (m >= fromMin || m < toMin);  // across midnight
}

String clock(time_t t) { return timeText(minuteOfDay(t)); }

}  // namespace

int parseTime(const String& in) {
    String s = in;
    s.trim();
    s.toLowerCase();
    if (s.isEmpty()) return -1;
    const bool pm = s.endsWith("pm"), am = s.endsWith("am");
    if (pm || am) {
        s.remove(s.length() - 2);
        s.trim();
    }
    const int colon = s.indexOf(':');
    const String hs = colon < 0 ? s : s.substring(0, colon), ms = colon < 0 ? String("0") : s.substring(colon + 1);
    for (const String* p : {&hs, &ms})
        for (char c : *p)
            if (c < '0' || c > '9') return -1;
    if (hs.isEmpty() || ms.isEmpty()) return -1;
    int h = hs.toInt();
    const int m = ms.toInt();
    if (pm || am) {
        if (h < 1 || h > 12) return -1;
        h = h % 12 + (pm ? 12 : 0);
    }
    if (h > 23 || m > 59) return -1;
    return h * 60 + m;
}

String timeText(int minutes) {
    if (minutes < 0) return "";
    char b[6];
    snprintf(b, sizeof b, "%d:%02d", minutes / 60, minutes % 60);
    return b;
}

void configure(int from, int to) {
    load();
    fromMin = from;
    toMin = to;
}

bool asleep() {
    load();
    const time_t now = time(nullptr);
    if (now < VALID) return false;
    if (sleepUntil && now < sleepUntil) return true;
    return inHours(now) && now >= awakeUntil;
}

String start(const String& until) {
    load();
    const time_t now = time(nullptr);
    if (now < VALID) return "The clock isn't set yet, so sleep mode can't start.";
    int wake = parseTime(until);
    if (wake < 0) wake = toMin >= 0 ? toMin : DEFAULT_WAKE;
    sleepUntil = next(now, wake);
    awakeUntil = 0;
    save();
    Serial.printf("[sleep] on until %s\n", clock(sleepUntil).c_str());
    return "Sleep mode is on until " + clock(sleepUntil) +
           ". The device stays quiet: no meeting alerts or update announcements. Timers and reminders still ring.";
}

String stop() {
    load();
    const time_t now = time(nullptr);
    const bool was = asleep();
    sleepUntil = 0;
    // During the sleep hours: off until they end, so they don't switch it back on at once.
    awakeUntil = now >= VALID && inHours(now) ? next(now, toMin) : 0;
    save();
    if (was) Serial.println("[sleep] off");
    return was ? String("Sleep mode is off.") : String("Sleep mode wasn't on.");
}

String describe() {
    load();
    const time_t now = time(nullptr);
    String s;
    if (now >= VALID && asleep()) {
        const time_t end = sleepUntil && now < sleepUntil ? sleepUntil : next(now, toMin);
        s = "Sleep mode is on until " + clock(end) + ".";
    } else {
        s = "Sleep mode is off.";
    }
    if (fromMin >= 0 && toMin >= 0 && fromMin != toMin)
        s += " Sleep hours are set from " + timeText(fromMin) + " to " + timeText(toMin) + ".";
    else
        s += " No sleep hours are set (they can be set on the settings page).";
    return s;
}

}  // namespace sleepmode

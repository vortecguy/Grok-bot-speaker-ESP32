// Sleep mode: the speaker keeps quiet while the user sleeps. It is on during the sleep hours set on the settings page
// (for example 22:00 to 7:00), and from "I'm going to bed" (Grok's sleep_mode tool) until the wake-up time. "Good
// morning" or a tap on the button ends it early, until the next sleep hours.
//
// While it is on: no meeting alerts and no update announcements (an update that installed is announced once sleep
// mode ends), and the light stays off instead of showing muted or an error. Timers and reminders the user set still
// ring, and "Hey Grok" still works. The state is kept in NVS, so a restart at night (an automatic update) keeps it.
#pragma once

#include <Arduino.h>

namespace sleepmode {

// Sleep hours as minutes after midnight, local time; -1 for either: none.
void configure(int fromMin, int toMin);
bool asleep();
// "I'm going to bed": on until `until` ("7:30", local, the next time it comes), or else the end of the sleep hours,
// or else 7:00. Returns what to tell the user.
String start(const String& until);
String stop();      // "good morning" or a tap: off until the next sleep hours
String describe();  // for Grok: on until when, or off, and the sleep hours
// "22:30" -> 1350; "" or anything else -> -1.
int parseTime(const String& s);
String timeText(int minutes);  // 1350 -> "22:30"; -1 -> ""

}  // namespace sleepmode

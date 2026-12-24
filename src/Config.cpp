#include "Config.h"

#include <Preferences.h>

Config config;

namespace {
constexpr const char* NS = "grokbot";
}

void Config::load() {
    Preferences p;
    p.begin(NS, true);
    if (p.isKey("key")) apiKey = p.getString("key", apiKey);
    if (p.isKey("name")) agentName = p.getString("name", agentName);
    if (p.isKey("voice")) voice = p.getString("voice", voice);
    if (p.isKey("persona")) persona = p.getString("persona", persona);
    if (p.isKey("loc")) location = p.getString("loc", location);
    if (p.isKey("tz")) timezone = p.getString("tz", timezone);
    if (p.isKey("cal")) calendarUrl = p.getString("cal", calendarUrl);
    if (p.isKey("haurl")) haUrl = p.getString("haurl", haUrl);
    if (p.isKey("hatok")) haToken = p.getString("hatok", haToken);
    if (p.isKey("devname")) deviceName = p.getString("devname", deviceName);
    if (p.isKey("house")) houseCode = p.getString("house", houseCode);
    if (p.isKey("musurl")) musicUrl = p.getString("musurl", musicUrl);
    if (p.isKey("mustok")) musicToken = p.getString("mustok", musicToken);
    allowDropIn = p.getBool("dropin", allowDropIn);
    meetingLeadMin = p.getUChar("lead", meetingLeadMin);
    sleepFrom = p.getShort("slpfrom", sleepFrom);
    sleepTo = p.getShort("slpto", sleepTo);
    use24h = p.getBool("h24", use24h);
    volume = p.getUChar("vol", volume);
    // "follow2": the default went from 8 to 16 s, so a stored 8 under the old key is not carried over.
    followUpSec = p.getUChar("follow2", followUpSec);
    muted = p.getBool("muted", muted);
    wakeWord = p.getBool("wake", wakeWord);
    chimes = p.getBool("chimes", chimes);
    // "search2": the default went from off to on, so an off saved under the old key is not carried over.
    webSearch = p.getBool("search2", webSearch);
    bargeIn = p.getBool("barge", bargeIn);
    const bool oldTuya = p.isKey("tuyadc") || p.isKey("tuyaid") || p.isKey("tuyasec");
    p.end();
    // The direct Tuya connection is gone (Home Assistant replaces it): erase its keys, the secret included, at
    // the first start of this firmware rather than at the next save.
    if (oldTuya) {
        p.begin(NS, false);
        for (const char* k : {"tuyadc", "tuyaid", "tuyasec"})
            if (p.isKey(k)) p.remove(k);
        p.end();
    }
    if (agentName.length() == 0) agentName = "Grok";
    if (voice.length() == 0) voice = "ara";
}

void Config::save() const {
    Preferences p;
    p.begin(NS, false);
    p.putString("key", apiKey);
    p.putString("name", agentName);
    p.putString("voice", voice);
    p.putString("persona", persona);
    p.putString("loc", location);
    p.putString("tz", timezone);
    p.putBool("h24", use24h);
    p.putUChar("vol", volume);
    p.putUChar("follow2", followUpSec);
    p.putBool("muted", muted);
    p.putBool("wake", wakeWord);
    p.putBool("chimes", chimes);
    p.putBool("search2", webSearch);
    p.putBool("barge", bargeIn);
    p.putString("cal", calendarUrl);
    p.putString("haurl", haUrl);
    p.putString("hatok", haToken);
    p.putUChar("lead", meetingLeadMin);
    p.putShort("slpfrom", sleepFrom);
    p.putShort("slpto", sleepTo);
    p.putString("devname", deviceName);
    p.putString("house", houseCode);
    p.putBool("dropin", allowDropIn);
    p.putString("musurl", musicUrl);
    p.putString("mustok", musicToken);
    p.end();
}

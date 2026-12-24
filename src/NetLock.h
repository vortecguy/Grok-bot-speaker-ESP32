// One background HTTPS request at a time. Each TLS session takes about 40-50 KB of internal RAM, and the Grok
// conversation needs its own, so the calendar fetch, the key check and the firmware check take turns.
#pragma once

#include <Arduino.h>

namespace net {

inline SemaphoreHandle_t mutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

struct Guard {
    Guard() { xSemaphoreTake(mutex(), portMAX_DELAY); }
    ~Guard() { xSemaphoreGive(mutex()); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

}  // namespace net

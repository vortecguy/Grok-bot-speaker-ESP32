/* Grok Bot Speaker: SpeexDSP's memory where src/Echo.cpp says, and its messages to the ESP32's console (its stderr
   isn't linked in this build). */
#include <esp_heap_caps.h>
#include <rom/ets_sys.h>
#include <stdlib.h>

/* Where the next states go: internal RAM is faster (the echo canceller, ~2.6 ms a frame there) but scarce (TLS
   needs it), so the caller picks: speexdsp_alloc_caps is set by src/Echo.cpp around each init. */
extern unsigned speexdsp_alloc_caps;
#define OVERRIDE_SPEEX_ALLOC
static inline void *speex_alloc(int size)
{
   void *p = heap_caps_calloc(size, 1, speexdsp_alloc_caps);
   return p ? p : calloc(size, 1);
}
#define OVERRIDE_SPEEX_ALLOC_SCRATCH
static inline void *speex_alloc_scratch(int size) { return speex_alloc(size); }
#define OVERRIDE_SPEEX_REALLOC
static inline void *speex_realloc(void *ptr, int size) { return heap_caps_realloc(ptr, size, MALLOC_CAP_8BIT); }
#define OVERRIDE_SPEEX_FREE
static inline void speex_free(void *ptr) { heap_caps_free(ptr); }
#define OVERRIDE_SPEEX_FREE_SCRATCH
static inline void speex_free_scratch(void *ptr) { heap_caps_free(ptr); }

#define OVERRIDE_SPEEX_FATAL
static inline void _speex_fatal(const char *str, const char *file, int line)
{
   ets_printf("[speexdsp] fatal: %s (%s:%d)\n", str, file, line);
   abort();
}

#define OVERRIDE_SPEEX_WARNING
static inline void speex_warning(const char *str) { ets_printf("[speexdsp] %s\n", str); }

#define OVERRIDE_SPEEX_WARNING_INT
static inline void speex_warning_int(const char *str, int val) { ets_printf("[speexdsp] %s %d\n", str, val); }

#define OVERRIDE_SPEEX_NOTIFY
static inline void speex_notify(const char *str) { ets_printf("[speexdsp] %s\n", str); }

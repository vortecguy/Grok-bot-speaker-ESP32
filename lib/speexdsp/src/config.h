/* Grok Bot Speaker: SpeexDSP's floating-point build in single precision. The ESP32-S3's FPU does 32-bit floats
   only, and double maths in software took most of a core. Included first by every source (HAVE_CONFIG_H); with
   -fsingle-precision-constant for the literals. */
#include <math.h>
#define sqrt sqrtf
#define exp expf
#define floor floorf
#define pow powf
#define log logf
#define log10 log10f
#define cos cosf
#define sin sinf
#define atan atanf
#define fabs fabsf

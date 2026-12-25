// Runs inside Apple's -[CMMotionManager deviceMotionNoSim] in place of the sensor lookup. Fills the
// structure the original code then makes a CMDeviceMotion from. No data, no calls to libraries.
#include <stdint.h>
#include "MotionCuesData.h"

typedef struct { float x, y, z; } F3;
typedef struct __attribute__((packed)) {        // from the method's type encoding and the original code
    double timestamp;
    double qw, qx, qy, qz;
    F3     acceleration, rotation, field;
    int32_t a; uint8_t b[4]; float c; uint8_t d[4]; int32_t e;     // 88 bytes from qw on
    float  internal[4];
} Sample;
_Static_assert(sizeof(Sample) == 8 + 88 + 16, "layout");

static inline __attribute__((always_inline)) double num(int32_t v) { __asm__("" : "+r"(v)); return v; }

__attribute__((section("__TEXT,__text"), noinline)) int motion_cues_sample(Sample *out) {
    MotionCuesData d;
#ifdef TEST_SOURCE
    { extern int test_source(MotionCuesData *); int (*volatile f)(MotionCuesData *) = (void *)TEST_SOURCE; if (f(&d)) return 0; }
#else
    volatile uint64_t name[2];                  // written one by one, or it becomes a constant elsewhere
    name[0] = MCD_NAME_0;
    name[1] = MCD_NAME_1;
    uint64_t size = sizeof(d);
    uint64_t rax = 0x2000000 | 274;             // sysctlbyname
    uint8_t failed;
    register void *old_size __asm__("r10") = &size;
    register uint64_t new_value __asm__("r8") = 0, new_size __asm__("r9") = 0;
    __asm__ volatile("syscall\n\tsetc %1" : "+a"(rax), "=r"(failed)
                     : "D"(name), "S"((uint64_t)MCD_NAME_LENGTH), "d"(&d), "r"(old_size), "r"(new_value), "r"(new_size)
                     : "rcx", "r11", "memory", "cc");
    if (failed || size != sizeof(d))
        return 0;
#endif
    for (unsigned i = 0; i < sizeof(*out) / 4; i++)
        ((volatile uint32_t *)out)[i] = 0;

    double m = num(1000000);
    out->acceleration = (F3){ (float)(num(d.acceleration[0]) / m), (float)(num(d.acceleration[1]) / m), (float)(num(d.acceleration[2]) / m) };
    out->rotation = (F3){ (float)(num(d.rotation[0]) / m), (float)(num(d.rotation[1]) / m), (float)(num(d.rotation[2]) / m) };
    out->qz = num(d.heading_z) / m;
    out->qw = num(d.heading_w) / m;
    out->timestamp = (double)(int64_t)d.time_us / m;
    return 1;
}

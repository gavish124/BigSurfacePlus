//
//  MotionCuesData.h
//
//  What the motion driver hands to Motion Cues through a sysctl.
//
#ifndef MotionCuesData_h
#define MotionCuesData_h

#include <stdint.h>

#define MCD_NAME        "kern.surfmotion"
#define MCD_NAME_LENGTH 15
#define MCD_NAME_0      0x7275732e6e72656bull       // the same as two numbers
#define MCD_NAME_1      0x006e6f69746f6d66ull

typedef struct __attribute__((packed)) {
    uint64_t time_us;           // of the last sample, since startup
    int32_t  acceleration[3];   // gravity minus movement, in millionths of g: x right, y forward, z up
    int32_t  rotation[3];       // around these axes, in millionths of rad/s
    int32_t  heading_z;         // quaternion of the heading, in millionths
    int32_t  heading_w;
} MotionCuesData;

#endif /* MotionCuesData_h */

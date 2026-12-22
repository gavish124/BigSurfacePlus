//
//  SurfaceThermalGovernor.hpp
//  SurfaceBattery
//
//  Chooses the sustained CPU power limit (RAPL PL1) from the hottest board sensor.
//  No kernel dependencies, so it can be tested in user space.
//

#ifndef SurfaceThermalGovernor_hpp
#define SurfaceThermalGovernor_hpp

#include <stdint.h>

// Measured on a Surface Pro 9: the EC clamps the CPU to 397 MHz when the board sensors reach
// about 3350 raw and releases it near 3265. Under full load on the charger, 13-14 W holds the
// board near 3290. The EC refreshes the sensors only every 15-20 s, and a cut shows up in them
// up to a minute later. The other values were chosen by hand.
#define THERMAL_TARGET_DEFAULT  3310    // start lowering PL1 here (raw)
#define THERMAL_DOWN_DIV        10      // cut 1 W + 1 W per this many raw above target
#define THERMAL_DOWN_MAX_W      3
#define THERMAL_FORCE_TICKS     6       // act at least this often even if the sensor value has not changed
#define THERMAL_PL1_HOLD_W      15      // normal lower bound: the base power of the i7-1265U
#define THERMAL_PL1_MIN_W       8       // lower bound when still too hot at the normal one
#define THERMAL_EMERGENCY       20      // this far above target: use the second bound

// Fan profile by board temperature (raw). The fan works before CPU power is cut at the target.
#define FAN_NORMAL              2
#define FAN_BETTER_AT           3275
#define FAN_BEST_AT             3295
#define FAN_HYSTERESIS          15      // go back only this far below

// base: 1 battery saver or 2 normal. cur: profile in use, 0 = none yet.
static inline uint8_t surfaceFanProfile(uint32_t hot, uint8_t cur, uint8_t base) {
    if (hot >= FAN_BEST_AT || (cur == 4 && hot > FAN_BEST_AT - FAN_HYSTERESIS))
        return 4;
    if (hot >= FAN_BETTER_AT || (cur >= 3 && hot > FAN_BETTER_AT - FAN_HYSTERESIS))
        return 3;
    return base;
}

class SurfaceThermalGovernor {
    uint32_t target {0};
    uint32_t last {0};      // last value seen
    uint32_t prev {0};      // value at the last action
    uint32_t idle_ticks {0};

    // Watts to give back. Close to the target only while the board is not warming up.
    uint32_t raise(uint32_t hot) const {
        uint32_t below = target - hot;
        if (below >= 40) return 4;
        if (below >= 25) return 2;
        if (below >= 10 && hot <= prev) return 1;
        return 0;
    }

public:
    void init(uint32_t t) { target = t; last = prev = idle_ticks = 0; }

    // Limits in RAPL units, upw = units per watt. Returns the new limit.
    uint32_t step(uint32_t hot, uint32_t cur, uint32_t max, uint32_t upw) {
        bool fresh = hot != last;
        last = hot;
        if (!fresh && ++idle_ticks < THERMAL_FORCE_TICKS)
            return cur;
        idle_ticks = 0;
        if (!prev)
            prev = hot;
        uint32_t next = cur;
        if (hot >= target) {
            // Do not cut again while an earlier cut is already working.
            if (hot >= prev) {
                uint32_t cut = 1 + (hot - target) / THERMAL_DOWN_DIV;
                cut = (cut < THERMAL_DOWN_MAX_W ? cut : THERMAL_DOWN_MAX_W) * upw;
                uint32_t floor = (hot >= target + THERMAL_EMERGENCY ? THERMAL_PL1_MIN_W : THERMAL_PL1_HOLD_W) * upw;
                if (floor > max)
                    floor = max;
                if (cur > floor)
                    next = cur > floor + cut ? cur - cut : floor;
            }
        } else {
            next = cur + raise(hot) * upw;
            if (next > max)
                next = max;
        }
        prev = hot;
        return next;
    }
};

#endif /* SurfaceThermalGovernor_hpp */

//
//  MotionLevel.hpp
//
//  Turns samples in the frame of the screen (x right, y up along the screen, z out of it) into a level
//  frame (x right, y forward, z up), whatever way the screen leans. Whole numbers only, for the kernel.
//
#ifndef MotionLevel_hpp
#define MotionLevel_hpp

#include "MotionCuesData.h"

namespace MotionCues {

static const int64_t One = 1000000;     // everything is in millionths

static inline int64_t mul(int64_t a, int64_t b) { return a * b / One; }

static inline int64_t squareRoot(int64_t v) {       // of a number in millionths
    if (v <= 0)
        return 0;
    uint64_t n = (uint64_t)v * One, bit = 1ull << 62, r = 0;
    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (int64_t)r;
}

static inline int64_t limit(int64_t v, int64_t most) { return v > most ? most : v < -most ? -most : v; }

static inline int32_t dot(const int64_t *a, const int64_t *b) {
    return (int32_t)((a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / One);
}

// linear: movement in millionths of g, rate: millionths of a degree per second, q: orientation (x y z w).
// Fills all but the time. false if the orientation is not usable (not known yet, or standing on its side).
static bool level(const int32_t *linear, const int32_t *rate, const int32_t *q, MotionCuesData *out) {
    int64_t c[4], n = 0;
    for (int i = 0; i < 4; i++) {
        c[i] = limit(q[i], 2 * One);
        n += mul(c[i], c[i]);
    }
    n = squareRoot(n);
    if (n < One / 2 || n > One * 3 / 2)
        return false;
    int64_t x = c[0] * One / n, y = c[1] * One / n, z = c[2] * One / n, w = c[3] * One / n;

    int64_t up[3] = { 2 * (mul(x, z) - mul(y, w)), 2 * (mul(y, z) + mul(x, w)), One - 2 * (mul(x, x) + mul(y, y)) };
    int64_t r = squareRoot(One - mul(up[0], up[0]));
    if (r < One / 5)
        return false;
    int64_t right[3] = { r, -mul(up[0], up[1]) * One / r, -mul(up[0], up[2]) * One / r };
    int64_t forward[3] = { mul(up[1], right[2]) - mul(up[2], right[1]), mul(up[2], right[0]) - mul(up[0], right[2]),
                           mul(up[0], right[1]) - mul(up[1], right[0]) };

    int64_t a[3], g[3];
    for (int i = 0; i < 3; i++) {
        a[i] = limit(linear[i], 20 * One);
        g[i] = limit(rate[i], 2100 * One) * 3141593 / (180 * One);
    }
    // Apple's accelerations are gravity minus movement
    out->acceleration[0] = -dot(a, right);
    out->acceleration[1] = -dot(a, forward);
    out->acceleration[2] = -dot(a, up);
    out->rotation[0] = dot(g, right);
    out->rotation[1] = dot(g, forward);
    out->rotation[2] = dot(g, up);

    // Where the level x axis points in the world, as a rotation around z
    int64_t east[3] = { One - 2 * (mul(y, y) + mul(z, z)), 2 * (mul(x, y) - mul(z, w)), 2 * (mul(x, z) + mul(y, w)) };
    int64_t north[3] = { 2 * (mul(x, y) + mul(z, w)), One - 2 * (mul(x, x) + mul(z, z)), 2 * (mul(y, z) - mul(x, w)) };
    int64_t hx = dot(right, east), hy = dot(right, north), h = squareRoot(mul(hx, hx) + mul(hy, hy));
    int64_t cosine = h > One / 100 ? limit(hx * One / h, One) : One;
    out->heading_w = (int32_t)squareRoot((One + cosine) / 2);
    out->heading_z = (int32_t)squareRoot((One - cosine) / 2);
    if (hy < 0)
        out->heading_z = -out->heading_z;
    return true;
}

}

#endif /* MotionLevel_hpp */

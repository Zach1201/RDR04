#ifndef FACE_FLOAT_H
#define FACE_FLOAT_H

#include <stdint.h>
#include <float.h>

/* PCSX2 face replay: chop each intermediate toward zero without changing
   the host FP environment. Keep out-of-range values on the rejection path.
   This models ordinary finite inputs, not VU denormals or saturation. */
static inline float face_chop(double x) {
    union { float f; uint32_t u; } v;
    if (!(x >= -FLT_MAX && x <= FLT_MAX)) {
        v.u=0x7fc00000u;
        return v.f;
    }
    v.f=(float)x;
    if (x < 0 ? v.f < x : v.f > x) --v.u;
    return v.f;
}
#endif

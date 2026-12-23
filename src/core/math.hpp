#pragma once
#include "types.hpp"

namespace m {

inline constexpr float PI      = 3.14159265358979323846f;
inline constexpr float TWO_PI  = 6.28318530717958647692f;
inline constexpr float HALF_PI = 1.57079632679489661923f;
inline constexpr float DEG2RAD = PI / 180.0f;
inline constexpr float RAD2DEG = 180.0f / PI;

static inline float fabsf(float x) {
    return x < 0.0f ? -x : x;
}

static inline float sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
#if defined(__riscv)
    float out;
    __asm__ volatile("fsqrt.s %0, %1" : "=f"(out) : "f"(x));
    return out;
#elif defined(__aarch64__)
    float out;
    __asm__ volatile("fsqrt %s0, %s1" : "=w"(out) : "w"(x));
    return out;
#elif defined(__x86_64__)
    float out;
    __asm__ volatile("sqrtss %1, %0" : "=x"(out) : "x"(x));
    return out;
#else
    return __builtin_sqrtf(x);
#endif
}

static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

float sinf(float x);
float cosf(float x);
float atan2f(float y, float x);
float wrap_angle(float a);

} // namespace m

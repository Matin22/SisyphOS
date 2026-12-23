#include "math.hpp"

namespace m {

static float sin_reduced(float x) {
    float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666666667f +
               x2 * (0.00833333333f +
               x2 * (-0.00019841270f +
               x2 * 0.00000275573f))));
}

float sinf(float x) {
    double xd = static_cast<double>(x);
    constexpr double inv_two_pi = 0.15915494309189533577;
    constexpr double two_pi_d   = 6.28318530717958647692;
    double q = xd * inv_two_pi;
    int64_t k = static_cast<int64_t>(q >= 0.0 ? (q + 0.5) : (q - 0.5));
    xd -= static_cast<double>(k) * two_pi_d;
    float r = static_cast<float>(xd);
    if (r > HALF_PI) {
        r = PI - r;
    } else if (r < -HALF_PI) {
        r = -PI - r;
    }
    return sin_reduced(r);
}

float cosf(float x) {
    return sinf(x + HALF_PI);
}

static float atan_unit(float z) {
    float z2 = z * z;
    return z * (0.9998660f + z2 * (-0.3302995f +
               z2 * (0.1801410f + z2 * (-0.0851330f +
               z2 * 0.0208351f))));
}

float atan2f(float y, float x) {
    float ax = fabsf(x);
    float ay = fabsf(y);
    if (ax == 0.0f && ay == 0.0f) {
        return 0.0f;
    }
    float res = (ax >= ay) ? atan_unit(ay / ax) : (HALF_PI - atan_unit(ax / ay));
    if (x < 0.0f) res = PI - res;
    if (y < 0.0f) res = -res;
    return res;
}

float wrap_angle(float a) {
    while (a > PI) a -= TWO_PI;
    while (a < -PI) a += TWO_PI;
    return a;
}

} // namespace m

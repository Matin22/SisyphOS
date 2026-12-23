#pragma once
#include "types.hpp"

inline constexpr int TRACK_N_SAMPLES = 96;
inline constexpr int TRACK_COUNT     = 3;

struct Track {
    int         id;
    const char *name;
    float       half_width;
    Vec2        center[TRACK_N_SAMPLES];
    Vec2        tangent[TRACK_N_SAMPLES];
    Vec2        normal[TRACK_N_SAMPLES];
    Vec2        outer[TRACK_N_SAMPLES];
    Vec2        inner[TRACK_N_SAMPLES];
    Vec2        start_pos;
    float       start_theta;

    void  load(int track_id);
    float raycast(float ox, float oy, float dx, float dy,
                  float max_dist, float *hit_x, float *hit_y) const;
    bool  collide_circle(float *x, float *y, float radius,
                         float *out_nx, float *out_ny) const;
    int   find_segment(float x, float y, int hint_seg) const;

#ifndef SISYPHOS_HEADLESS_TRAINER
    void  draw() const;
#endif
};

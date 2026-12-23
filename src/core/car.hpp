#pragma once
#include "types.hpp"
#include "track.hpp"

inline constexpr int   CAR_NUM_SENSORS = 7;
inline constexpr float CAR_SENSOR_MAX  = 240.0f;
inline constexpr int   SKID_MAX        = 512;
inline constexpr int   SPARK_MAX       = 64;

struct CarInput {
    float throttle;   // -1..+1
    float steer;      // -1 (left)..+1 (right)
    bool  handbrake;
};

struct SkidSeg {
    float x0, y0, x1, y1, life;
};

struct Spark {
    float x, y, vx, vy, life;
};

struct Car {
    float    x, y, vx, vy, theta, omega, steer_vis;
    float    speed, v_fwd, v_lat, slip_deg;
    bool     drifting, throttling, has_prev_rear, passed_halfway, wall_hit;
    Vec2     prev_rl, prev_rr;

    /* Contiguous 7-ray lidar input vector ready for neural engine */
    float    sensors[CAR_NUM_SENSORS];
    Vec2     sensor_hits[CAR_NUM_SENSORS];

    int      lap_count;
    int      cur_seg;
    uint32_t drift_streak_ms;
    uint64_t lap_start_ms;
    uint64_t cur_lap_ms;
    uint64_t best_lap_ms;

    SkidSeg  skids[SKID_MAX];
    int      skid_head;
    Spark    sparks[SPARK_MAX];
    int      spark_head;
    uint32_t rng_state;

    void reset(const Track &t, uint64_t now_ms);
    void step(const Track &t, CarInput in, float dt, uint64_t now_ms);
    void sense(const Track &t);

#ifndef SISYPHOS_HEADLESS_TRAINER
    void draw(bool show_rays) const;
#endif
};

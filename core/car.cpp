#include "car.hpp"
#include "math.hpp"
#ifndef SISYPHOS_HEADLESS_TRAINER
#include "gfx.hpp"
#endif

namespace {

constexpr float SENSOR_ANGLES_DEG[CAR_NUM_SENSORS] = {
    -75.0f, -45.0f, -20.0f, 0.0f, 20.0f, 45.0f, 75.0f
};

uint32_t xorshift32(uint32_t &state) {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

float rand_signed(uint32_t &state) {
    return static_cast<float>(xorshift32(state) & 0xFFFFU) / 32767.5f - 1.0f;
}

#ifndef SISYPHOS_HEADLESS_TRAINER
uint32_t scale_color(uint32_t color, float f) {
    if (f <= 0.0f) return 0U;
    if (f > 1.0f) f = 1.0f;
    uint32_t r = static_cast<uint32_t>(static_cast<float>((color >> 16) & 0xFFU) * f);
    uint32_t g = static_cast<uint32_t>(static_cast<float>((color >> 8)  & 0xFFU) * f);
    uint32_t b = static_cast<uint32_t>(static_cast<float>(color & 0xFFU) * f);
    return (r << 16) | (g << 8) | b;
}
#endif

} // namespace

void Car::sense(const Track &t) {
    float nose_x = x + m::cosf(theta) * 10.0f;
    float nose_y = y + m::sinf(theta) * 10.0f;
    for (int i = 0; i < CAR_NUM_SENSORS; ++i) {
        float ang = theta + SENSOR_ANGLES_DEG[i] * m::DEG2RAD;
        float dx = m::cosf(ang);
        float dy = m::sinf(ang);
        float hx = 0.0f, hy = 0.0f;
        float dist = t.raycast(nose_x, nose_y, dx, dy, CAR_SENSOR_MAX, &hx, &hy);
        sensors[i] = m::clampf(dist / CAR_SENSOR_MAX, 0.0f, 1.0f);
        sensor_hits[i] = { hx, hy };
    }
}

void Car::reset(const Track &t, uint64_t now_ms) {
    memset(this, 0, sizeof(*this));
    x = t.start_pos.x;
    y = t.start_pos.y;
    theta = t.start_theta;
    cur_seg = 0;
    lap_start_ms = now_ms;
    rng_state = 0x515F0501U;
    sense(t);
}

void Car::step(const Track &t, CarInput in, float dt, uint64_t now_ms) {
    auto spawn_spark = [&](float sx, float sy, float svx, float svy, float slife) {
        Spark &s = sparks[spark_head];
        spark_head = (spark_head + 1) % SPARK_MAX;
        s = { sx, sy, svx, svy, slife };
    };
    auto push_skid = [&](float x0, float y0, float x1, float y1) {
        SkidSeg &s = skids[skid_head];
        skid_head = (skid_head + 1) % SKID_MAX;
        s = { x0, y0, x1, y1, 1.0f };
    };

    float ct = m::cosf(theta);
    float st = m::sinf(theta);
    float fx = ct, fy = st;
    float rx = -st, ry = ct;

    v_fwd = vx * fx + vy * fy;
    v_lat = vx * rx + vy * ry;

    constexpr float accel = 340.0f;
    constexpr float brake = 420.0f;
    constexpr float max_rev = -95.0f;
    throttling = (in.throttle > 0.1f);

    if (in.throttle > 0.0f) {
        v_fwd += ((v_fwd < -5.0f) ? brake : accel) * in.throttle * dt;
    } else if (in.throttle < 0.0f) {
        v_fwd += ((v_fwd > 5.0f) ? brake : accel * 0.65f) * in.throttle * dt;
    }

    float drag = 0.28f + 0.0029f * m::fabsf(v_fwd);
    v_fwd *= m::clampf(1.0f - drag * dt, 0.0f, 1.0f);
    if (in.handbrake) {
        v_fwd *= m::clampf(1.0f - 0.60f * dt, 0.0f, 1.0f);
    }
    if (v_fwd < max_rev) v_fwd = max_rev;

    steer_vis = m::lerpf(steer_vis, in.steer, m::clampf(14.0f * dt, 0.0f, 1.0f));
    float steer_dir = (v_fwd >= -2.0f) ? 1.0f : -1.0f;
    float speed_factor = m::clampf(m::fabsf(v_fwd) / 38.0f, 0.0f, 1.0f);
    float turn_rate = in.handbrake ? 3.85f : 3.05f;
    float target_omega = in.steer * steer_dir * turn_rate * speed_factor;
    omega = m::lerpf(omega, target_omega, m::clampf(11.0f * dt, 0.0f, 1.0f));

    float lat_damp = 1.65f;
    if (!in.handbrake) {
        float slide_factor = m::clampf((m::fabsf(v_fwd) - 120.0f) / 140.0f, 0.0f, 1.0f);
        lat_damp = m::lerpf(6.8f, 3.3f, m::fabsf(in.steer) * slide_factor);
    }
    v_lat *= m::clampf(1.0f - lat_damp * dt, 0.0f, 1.0f);

    if (in.handbrake && m::fabsf(in.steer) > 0.1f && v_fwd > 70.0f) {
        v_lat -= in.steer * 68.0f * dt;
    }

    vx = fx * v_fwd + rx * v_lat;
    vy = fy * v_fwd + ry * v_lat;
    x += vx * dt;
    y += vy * dt;
    theta = m::wrap_angle(theta + omega * dt);

    float nx = 0.0f, ny = 0.0f;
    constexpr float car_radius = 9.0f;
    wall_hit = false;
    if (t.collide_circle(&x, &y, car_radius, &nx, &ny)) {
        wall_hit = true;
        float vn = vx * nx + vy * ny;
        if (vn < 0.0f) {
            float tx = -ny, ty = nx;
            float vt = vx * tx + vy * ty;
            float impact = -vn;
            vn = impact * 0.25f;
            vt *= 0.82f;
            vx = nx * vn + tx * vt;
            vy = ny * vn + ty * vt;
            omega *= 0.5f;

            int num = impact > 80.0f ? 6 : 3;
            float px = x - nx * car_radius;
            float py = y - ny * car_radius;
            for (int i = 0; i < num; ++i) {
                float spd = 50.0f + impact * 0.5f;
                float svx = (nx * 0.6f + rand_signed(rng_state) * 0.8f) * spd;
                float svy = (ny * 0.6f + rand_signed(rng_state) * 0.8f) * spd;
                float sl  = 0.55f + 0.35f * (static_cast<float>(xorshift32(rng_state) & 0xFFU) / 255.0f);
                spawn_spark(px, py, svx, svy, sl);
            }
        }
    }

    ct = m::cosf(theta);
    st = m::sinf(theta);
    fx = ct; fy = st;
    rx = -st; ry = ct;
    v_fwd = vx * fx + vy * fy;
    v_lat = vx * rx + vy * ry;
    speed = m::sqrtf(vx * vx + vy * vy);
    slip_deg = (speed > 12.0f) ? (m::atan2f(v_lat, m::fabsf(v_fwd) + 0.001f) * m::RAD2DEG) : 0.0f;

    drifting = (m::fabsf(v_lat) > 28.0f && speed > 38.0f) ||
               (in.handbrake && speed > 45.0f && m::fabsf(v_lat) > 12.0f);
    if (drifting) {
        drift_streak_ms += static_cast<uint32_t>(dt * 1000.0f + 0.5f);
    } else {
        drift_streak_ms = 0;
    }

    Vec2 rl = { x - fx * 7.5f - rx * 4.8f, y - fy * 7.5f - ry * 4.8f };
    Vec2 rr = { x - fx * 7.5f + rx * 4.8f, y - fy * 7.5f + ry * 4.8f };
    if (drifting && has_prev_rear) {
        push_skid(prev_rl.x, prev_rl.y, rl.x, rl.y);
        push_skid(prev_rr.x, prev_rr.y, rr.x, rr.y);
    }
    prev_rl = rl;
    prev_rr = rr;
    has_prev_rear = drifting;

    if (in.throttle > 0.5f && (xorshift32(rng_state) & 3U) == 0U) {
        float ex = x - fx * 11.0f;
        float ey = y - fy * 11.0f;
        float jx = rand_signed(rng_state) * 24.0f;
        float jy = rand_signed(rng_state) * 24.0f;
        spawn_spark(ex, ey, -fx * 65.0f + vx * 0.2f + jx, -fy * 65.0f + vy * 0.2f + jy, 0.30f);
    }

    const float skid_decay = dt * 0.165f;
    for (int i = 0; i < SKID_MAX; ++i) {
        if (skids[i].life > 0.0f) {
            skids[i].life -= skid_decay;
            if (skids[i].life < 0.0f) skids[i].life = 0.0f;
        }
    }
    for (int i = 0; i < SPARK_MAX; ++i) {
        Spark &s = sparks[i];
        if (s.life > 0.0f) {
            s.x += s.vx * dt;
            s.y += s.vy * dt;
            s.vx *= (1.0f - 2.0f * dt);
            s.vy *= (1.0f - 2.0f * dt);
            s.life -= dt * 2.2f;
            if (s.life < 0.0f) s.life = 0.0f;
        }
    }

    int prev_seg = cur_seg;
    int new_seg = t.find_segment(x, y, prev_seg);
    cur_seg = new_seg;
    if (new_seg >= TRACK_N_SAMPLES / 3 && new_seg <= (TRACK_N_SAMPLES * 2) / 3) {
        passed_halfway = true;
    }
    cur_lap_ms = now_ms - lap_start_ms;
    if (passed_halfway && prev_seg > TRACK_N_SAMPLES - 12 && new_seg < 12) {
        if (best_lap_ms == 0 || cur_lap_ms < best_lap_ms) {
            best_lap_ms = cur_lap_ms;
        }
        ++lap_count;
        lap_start_ms = now_ms;
        cur_lap_ms = 0;
        passed_halfway = false;
    }

    sense(t);
}

#ifndef SISYPHOS_HEADLESS_TRAINER
void Car::draw(bool show_rays) const {
    for (int i = 0; i < SKID_MAX; ++i) {
        const SkidSeg &s = skids[i];
        if (s.life > 0.02f) {
            gfx::line(static_cast<int>(s.x0), static_cast<int>(s.y0),
                      static_cast<int>(s.x1), static_cast<int>(s.y1),
                      scale_color(gfx::COL_SKID, s.life * 0.85f));
        }
    }

    float ct = m::cosf(theta);
    float st = m::sinf(theta);
    float fx = ct, fy = st;
    float rx = -st, ry = ct;

    if (show_rays) {
        int nx = static_cast<int>(x + fx * 10.0f);
        int ny = static_cast<int>(y + fy * 10.0f);
        for (int i = 0; i < CAR_NUM_SENSORS; ++i) {
            int hx = static_cast<int>(sensor_hits[i].x);
            int hy = static_cast<int>(sensor_hits[i].y);
            bool close = (sensors[i] < 0.22f);
            gfx::dashed_line(nx, ny, hx, hy, close ? gfx::COL_HOT : gfx::COL_RAY, 3, 5);
            gfx::fill_circle(hx, hy, 2, close ? gfx::COL_HOT : gfx::COL_RAY_HIT);
        }
    }

    for (int i = 0; i < SPARK_MAX; ++i) {
        const Spark &s = sparks[i];
        if (s.life > 0.02f) {
            uint32_t col = scale_color(gfx::COL_HOT, s.life);
            int sx = static_cast<int>(s.x), sy = static_cast<int>(s.y);
            gfx::pixel_add(sx, sy, col);
            gfx::pixel_add(sx + 1, sy, col);
            gfx::pixel_add(sx, sy + 1, col);
        }
    }

    uint32_t core = drifting ? gfx::COL_HOT : gfx::COL_BRIGHT;
    uint32_t halo = drifting ? gfx::COL_HOT : gfx::COL_PRIMARY;
    auto lx = [&](float lf, float lr) { return static_cast<int>(x + fx * lf + rx * lr); };
    auto ly = [&](float lf, float lr) { return static_cast<int>(y + fy * lf + ry * lr); };

    int nose_x = lx(12.0f, 0.0f),   nose_y = ly(12.0f, 0.0f);
    int fl_x   = lx(7.0f, -5.0f),   fl_y   = ly(7.0f, -5.0f);
    int fr_x   = lx(7.0f,  5.0f),   fr_y   = ly(7.0f,  5.0f);
    int rl_x   = lx(-10.0f, -6.0f), rl_y   = ly(-10.0f, -6.0f);
    int rr_x   = lx(-10.0f,  6.0f), rr_y   = ly(-10.0f,  6.0f);

    gfx::line_glow(nose_x, nose_y, fl_x, fl_y, core, halo);
    gfx::line_glow(nose_x, nose_y, fr_x, fr_y, core, halo);
    gfx::line_glow(fl_x, fl_y, rl_x, rl_y, core, halo);
    gfx::line_glow(fr_x, fr_y, rr_x, rr_y, core, halo);
    gfx::line_glow(rl_x, rl_y, rr_x, rr_y, core, halo);

    gfx::line(lx(3.5f, -2.5f), ly(3.5f, -2.5f), lx(3.5f, 2.5f), ly(3.5f, 2.5f), gfx::COL_PRIMARY);
    gfx::line(lx(3.5f, -2.5f), ly(3.5f, -2.5f), lx(-4.5f, -3.2f), ly(-4.5f, -3.2f), gfx::COL_PRIMARY);
    gfx::line(lx(3.5f, 2.5f),  ly(3.5f, 2.5f),  lx(-4.5f, 3.2f),  ly(-4.5f, 3.2f),  gfx::COL_PRIMARY);
    gfx::line(lx(-4.5f, -3.2f), ly(-4.5f, -3.2f), lx(-4.5f, 3.2f), ly(-4.5f, 3.2f), gfx::COL_PRIMARY);
    gfx::line(lx(-11.5f, -6.8f), ly(-11.5f, -6.8f), lx(-11.5f, 6.8f), ly(-11.5f, 6.8f), core);

    float wa = theta + steer_vis * 0.45f;
    float wfx = m::cosf(wa) * 3.0f;
    float wfy = m::sinf(wa) * 3.0f;
    float wlx = x + fx * 5.0f - rx * 6.0f, wly = y + fy * 5.0f - ry * 6.0f;
    float wrx = x + fx * 5.0f + rx * 6.0f, wry = y + fy * 5.0f + ry * 6.0f;
    gfx::line(static_cast<int>(wlx - wfx), static_cast<int>(wly - wfy),
              static_cast<int>(wlx + wfx), static_cast<int>(wly + wfy), gfx::COL_BRIGHT);
    gfx::line(static_cast<int>(wrx - wfx), static_cast<int>(wry - wfy),
              static_cast<int>(wrx + wfx), static_cast<int>(wry + wfy), gfx::COL_BRIGHT);

    if (throttling) {
        float flen = 4.5f + 4.0f * m::clampf(speed / 260.0f, 0.0f, 1.0f);
        gfx::line_glow(lx(-11.5f, -2.0f), ly(-11.5f, -2.0f),
                       lx(-11.5f - flen, 0.0f), ly(-11.5f - flen, 0.0f),
                       gfx::COL_HOT, gfx::COL_HOT);
        gfx::line_glow(lx(-11.5f,  2.0f), ly(-11.5f,  2.0f),
                       lx(-11.5f - flen, 0.0f), ly(-11.5f - flen, 0.0f),
                       gfx::COL_HOT, gfx::COL_HOT);
    }
}
#endif

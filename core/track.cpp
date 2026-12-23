#include "track.hpp"
#include "math.hpp"
#ifndef SISYPHOS_HEADLESS_TRAINER
#include "gfx.hpp"
#endif

namespace {

struct TrackDef {
    const char *name;
    float       half_width;
    int         num_pts;
    const Vec2 *pts;
};

constexpr Vec2 PTS_LOOP[] = {
    { 310.0f, 448.0f }, { 540.0f, 448.0f }, { 668.0f, 382.0f },
    { 660.0f, 212.0f }, { 542.0f, 130.0f }, { 395.0f, 178.0f },
    { 230.0f, 132.0f }, { 130.0f, 232.0f }, { 148.0f, 388.0f },
};

constexpr Vec2 PTS_MONZA[] = {
    { 270.0f, 452.0f }, { 535.0f, 452.0f }, { 676.0f, 392.0f },
    { 676.0f, 210.0f }, { 535.0f, 138.0f }, { 395.0f, 118.0f },
    { 255.0f, 138.0f }, { 126.0f, 212.0f }, { 126.0f, 392.0f },
};

constexpr Vec2 PTS_CYBER_S[] = {
    { 255.0f, 456.0f }, { 555.0f, 456.0f }, { 676.0f, 388.0f },
    { 668.0f, 214.0f }, { 550.0f, 126.0f }, { 400.0f, 224.0f },
    { 250.0f, 126.0f }, { 130.0f, 214.0f }, { 124.0f, 388.0f },
};

constexpr TrackDef TRACK_DEFS[TRACK_COUNT] = {
    { "01 // SISYPHUS LOOP", 46.0f, static_cast<int>(sizeof(PTS_LOOP) / sizeof(PTS_LOOP[0])), PTS_LOOP },
    { "02 // VECTOR MONZA",  44.0f, static_cast<int>(sizeof(PTS_MONZA) / sizeof(PTS_MONZA[0])), PTS_MONZA },
    { "03 // CYBERNETIC S",  36.0f, static_cast<int>(sizeof(PTS_CYBER_S) / sizeof(PTS_CYBER_S[0])), PTS_CYBER_S },
};

Vec2 catmull_rom(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return {
        0.5f * ((2.0f * p1.x) +
                (-p0.x + p2.x) * t +
                (2.0f * p0.x - 5.0f * p1.x + 4.0f * p2.x - p3.x) * t2 +
                (-p0.x + 3.0f * p1.x - 3.0f * p2.x + p3.x) * t3),
        0.5f * ((2.0f * p1.y) +
                (-p0.y + p2.y) * t +
                (2.0f * p0.y - 5.0f * p1.y + 4.0f * p2.y - p3.y) * t2 +
                (-p0.y + 3.0f * p1.y - 3.0f * p2.y + p3.y) * t3),
    };
}

float ray_segment_intersect(float ox, float oy, float dx, float dy,
                            Vec2 a, Vec2 b, float max_dist) {
    float sx = b.x - a.x;
    float sy = b.y - a.y;
    float denom = dx * sy - dy * sx;
    if (m::fabsf(denom) < 1e-6f) {
        return max_dist;
    }
    float qpx = a.x - ox;
    float qpy = a.y - oy;
    float t = (qpx * sy - qpy * sx) / denom;
    float u = (qpx * dy - qpy * dx) / denom;
    if (t >= 0.0f && t < max_dist && u >= 0.0f && u <= 1.0f) {
        return t;
    }
    return max_dist;
}

bool resolve_circle_segment(float *x, float *y, float radius,
                            Vec2 a, Vec2 b, float *sum_nx, float *sum_ny) {
    float abx = b.x - a.x;
    float aby = b.y - a.y;
    float ab_len2 = abx * abx + aby * aby;
    float u = 0.0f;
    if (ab_len2 > 1e-6f) {
        u = m::clampf(((*x - a.x) * abx + (*y - a.y) * aby) / ab_len2, 0.0f, 1.0f);
    }
    float cx = a.x + abx * u;
    float cy = a.y + aby * u;
    float dx = *x - cx;
    float dy = *y - cy;
    float d2 = dx * dx + dy * dy;
    if (d2 < radius * radius) {
        float d = m::sqrtf(d2);
        float nx = 0.0f, ny = -1.0f;
        if (d > 1e-4f) {
            nx = dx / d;
            ny = dy / d;
        }
        float push = radius - d;
        *x += nx * push;
        *y += ny * push;
        *sum_nx += nx;
        *sum_ny += ny;
        return true;
    }
    return false;
}

} // namespace

void Track::load(int track_id) {
    if (track_id < 0) track_id = 0;
    track_id %= TRACK_COUNT;
    const TrackDef &def = TRACK_DEFS[track_id];

    id = track_id;
    name = def.name;
    half_width = def.half_width;

    int np = def.num_pts;
    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        float u = static_cast<float>(i) * static_cast<float>(np) / static_cast<float>(TRACK_N_SAMPLES);
        int seg = static_cast<int>(u);
        float lt = u - static_cast<float>(seg);
        Vec2 p0 = def.pts[(seg - 1 + np) % np];
        Vec2 p1 = def.pts[seg % np];
        Vec2 p2 = def.pts[(seg + 1) % np];
        Vec2 p3 = def.pts[(seg + 2) % np];
        center[i] = catmull_rom(p0, p1, p2, p3, lt);
    }

    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        Vec2 prev = center[(i - 1 + TRACK_N_SAMPLES) % TRACK_N_SAMPLES];
        Vec2 next = center[(i + 1) % TRACK_N_SAMPLES];
        float tx = next.x - prev.x;
        float ty = next.y - prev.y;
        float len = m::sqrtf(tx * tx + ty * ty);
        if (len < 1e-4f) {
            tx = 1.0f;
            ty = 0.0f;
            len = 1.0f;
        }
        tx /= len;
        ty /= len;
        tangent[i] = { tx, ty };
        float nx = -ty;
        float ny = tx;
        normal[i] = { nx, ny };
        outer[i] = { center[i].x + nx * def.half_width, center[i].y + ny * def.half_width };
        inner[i] = { center[i].x - nx * def.half_width, center[i].y - ny * def.half_width };
    }

    start_pos = center[0];
    start_theta = m::atan2f(tangent[0].y, tangent[0].x);
}

float Track::raycast(float ox, float oy, float dx, float dy,
                     float max_dist, float *hit_x, float *hit_y) const {
    float best = max_dist;
    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        int j = (i + 1) % TRACK_N_SAMPLES;
        float d1 = ray_segment_intersect(ox, oy, dx, dy, outer[i], outer[j], best);
        if (d1 < best) best = d1;
        float d2 = ray_segment_intersect(ox, oy, dx, dy, inner[i], inner[j], best);
        if (d2 < best) best = d2;
    }
    if (hit_x) *hit_x = ox + dx * best;
    if (hit_y) *hit_y = oy + dy * best;
    return best;
}

bool Track::collide_circle(float *x, float *y, float radius,
                           float *out_nx, float *out_ny) const {
    bool hit = false;
    float snx = 0.0f, sny = 0.0f;
    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        int j = (i + 1) % TRACK_N_SAMPLES;
        if (resolve_circle_segment(x, y, radius, outer[i], outer[j], &snx, &sny)) hit = true;
        if (resolve_circle_segment(x, y, radius, inner[i], inner[j], &snx, &sny)) hit = true;
    }
    if (hit && out_nx && out_ny) {
        float len = m::sqrtf(snx * snx + sny * sny);
        if (len > 1e-4f) {
            *out_nx = snx / len;
            *out_ny = sny / len;
        } else {
            *out_nx = 0.0f;
            *out_ny = -1.0f;
        }
    }
    return hit;
}

int Track::find_segment(float x, float y, int hint_seg) const {
    int best_i = hint_seg;
    float best_d2 = 1e30f;

    if (hint_seg >= 0 && hint_seg < TRACK_N_SAMPLES) {
        for (int off = -10; off <= 10; ++off) {
            int i = (hint_seg + off + TRACK_N_SAMPLES) % TRACK_N_SAMPLES;
            float dx = x - center[i].x;
            float dy = y - center[i].y;
            float d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_i = i;
            }
        }
        float thresh = half_width + 20.0f;
        if (best_d2 < thresh * thresh) {
            return best_i;
        }
    }

    best_d2 = 1e30f;
    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        float dx = x - center[i].x;
        float dy = y - center[i].y;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_i = i;
        }
    }
    return best_i;
}

#ifndef SISYPHOS_HEADLESS_TRAINER
void Track::draw() const {
    for (int x = 40; x < gfx::FB_W; x += 60) {
        for (int y = 52; y < 544; y += 8) {
            gfx::pixel_max(x, y, gfx::COL_GRATICULE);
        }
    }
    for (int y = 60; y < 544; y += 60) {
        for (int x = 20; x < gfx::FB_W - 20; x += 8) {
            gfx::pixel_max(x, y, gfx::COL_GRATICULE);
        }
    }
    for (int x = 100; x < gfx::FB_W - 20; x += 120) {
        for (int y = 120; y < 540; y += 120) {
            gfx::pixel_max(x - 2, y, gfx::COL_DIM);
            gfx::pixel_max(x + 2, y, gfx::COL_DIM);
            gfx::pixel_max(x, y - 2, gfx::COL_DIM);
            gfx::pixel_max(x, y + 2, gfx::COL_DIM);
        }
    }

    for (int i = 0; i < TRACK_N_SAMPLES; ++i) {
        int j = (i + 1) % TRACK_N_SAMPLES;
        if ((i & 1) == 0) {
            gfx::dashed_line(static_cast<int>(center[i].x), static_cast<int>(center[i].y),
                             static_cast<int>(center[j].x), static_cast<int>(center[j].y),
                             gfx::COL_DIM, 4, 4);
        }
        gfx::line_glow(static_cast<int>(outer[i].x), static_cast<int>(outer[i].y),
                       static_cast<int>(outer[j].x), static_cast<int>(outer[j].y),
                       gfx::COL_PRIMARY, gfx::COL_GLOW);
        gfx::line_glow(static_cast<int>(inner[i].x), static_cast<int>(inner[i].y),
                       static_cast<int>(inner[j].x), static_cast<int>(inner[j].y),
                       gfx::COL_PRIMARY, gfx::COL_GLOW);
        if (i != 0 && (i % 8) == 0) {
            Vec2 o = outer[i], n = normal[i], in = inner[i];
            gfx::line(static_cast<int>(o.x), static_cast<int>(o.y),
                      static_cast<int>(o.x + n.x * 5.0f), static_cast<int>(o.y + n.y * 5.0f),
                      gfx::COL_DIM);
            gfx::line(static_cast<int>(in.x), static_cast<int>(in.y),
                      static_cast<int>(in.x - n.x * 5.0f), static_cast<int>(in.y - n.y * 5.0f),
                      gfx::COL_DIM);
        }
    }

    Vec2 o0 = outer[0], i0 = inner[0], tg = tangent[0];
    constexpr int checks = 8;
    for (int k = 0; k < checks; ++k) {
        float f0 = static_cast<float>(k) / static_cast<float>(checks);
        float f1 = static_cast<float>(k + 1) / static_cast<float>(checks);
        float ax = m::lerpf(i0.x, o0.x, f0), ay = m::lerpf(i0.y, o0.y, f0);
        float bx = m::lerpf(i0.x, o0.x, f1), by = m::lerpf(i0.y, o0.y, f1);
        if ((k & 1) == 0) {
            gfx::line_glow(static_cast<int>(ax), static_cast<int>(ay),
                           static_cast<int>(bx), static_cast<int>(by),
                           gfx::COL_BRIGHT, gfx::COL_PRIMARY);
        } else {
            gfx::line(static_cast<int>(ax + tg.x * 4.0f), static_cast<int>(ay + tg.y * 4.0f),
                      static_cast<int>(bx + tg.x * 4.0f), static_cast<int>(by + tg.y * 4.0f),
                      gfx::COL_BRIGHT);
        }
    }
    for (int c = 0; c < 2; ++c) {
        int seg = 2 + c;
        Vec2 p = center[seg], tang = tangent[seg], norm = normal[seg];
        int tx = static_cast<int>(p.x + tang.x * 6.0f);
        int ty = static_cast<int>(p.y + tang.y * 6.0f);
        int lx = static_cast<int>(p.x - tang.x * 4.0f + norm.x * 8.0f);
        int ly = static_cast<int>(p.y - tang.y * 4.0f + norm.y * 8.0f);
        int rx = static_cast<int>(p.x - tang.x * 4.0f - norm.x * 8.0f);
        int ry = static_cast<int>(p.y - tang.y * 4.0f - norm.y * 8.0f);
        gfx::line(lx, ly, tx, ty, gfx::COL_DIM);
        gfx::line(rx, ry, tx, ty, gfx::COL_DIM);
    }
}
#endif

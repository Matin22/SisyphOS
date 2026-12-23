#include "types.hpp"
#include "hal.hpp"
#include "gfx.hpp"
#include "math.hpp"
#include "track.hpp"
#include "car.hpp"
#include "neat_rt.hpp"

extern "C" const uint8_t g_neat_blob_start[];
extern "C" const uint8_t g_neat_blob_end[];

namespace {

constexpr uint64_t FRAME_US = 16667ULL;
constexpr float    FIXED_DT = 1.0f / 60.0f;

enum class DriveMode : uint8_t {
    NeatAI = 0,
    Manual = 1,
};

Track         g_track;
Car           g_car;
neat::Runtime g_neat;

void fmt_uint(char *out, int width, uint32_t v) {
    for (int i = width - 1; i >= 0; --i) {
        out[i] = static_cast<char>('0' + (v % 10U));
        v /= 10U;
    }
    out[width] = '\0';
}

void fmt_time(char *buf, uint64_t ms) {
    if (ms == 0) {
        buf[0] = '-'; buf[1] = '-'; buf[2] = ':';
        buf[3] = '-'; buf[4] = '-'; buf[5] = '.';
        buf[6] = '-'; buf[7] = '-'; buf[8] = '\0';
        return;
    }
    fmt_uint(buf + 0, 2, static_cast<uint32_t>((ms / 60000ULL) % 100ULL));
    buf[2] = ':';
    fmt_uint(buf + 3, 2, static_cast<uint32_t>((ms / 1000ULL) % 60ULL));
    buf[5] = '.';
    fmt_uint(buf + 6, 2, static_cast<uint32_t>((ms / 10ULL) % 100ULL));
    buf[8] = '\0';
}

void fmt_speed(char *buf, float speed_px) {
    int kmh = static_cast<int>(speed_px * 0.65f + 0.5f);
    if (kmh < 0) kmh = 0;
    if (kmh > 999) kmh = 999;
    fmt_uint(buf, 3, static_cast<uint32_t>(kmh));
}

void fmt_slip(char *buf, float slip_deg) {
    int s = static_cast<int>(m::fabsf(slip_deg) + 0.5f);
    if (s > 99) s = 99;
    buf[0] = (slip_deg < -0.5f) ? '-' : ((slip_deg > 0.5f) ? '+' : ' ');
    fmt_uint(buf + 1, 2, static_cast<uint32_t>(s));
    buf[3] = '\0';
}

CarInput eval_neat(const Car &c) {
    CarInput out{};
    g_neat.evaluate_car(c.sensors, c.speed, c.slip_deg, out.steer, out.throttle, out.handbrake);
    return out;
}

void reset_car(uint64_t now_ms) {
    g_car.reset(g_track, now_ms);
    gfx::clear(0);
}

void draw_hud(const Track &t, const Car &c, bool show_rays, DriveMode mode) {
    char buf[32];

    gfx::fill_rect(0, 0, gfx::FB_W, 44, gfx::COL_HUD_BG);
    gfx::line(0, 44, gfx::FB_W - 1, 44, gfx::COL_HUD_BORDER);
    gfx::line(0, 45, gfx::FB_W - 1, 45, gfx::COL_GLOW);

    /* "SISYPHOS v0.4 // <ARCH> C++" */
    const char *pfx = "SISYPHOS v0.4 // ";
    int p = 0;
    for (; pfx[p]; ++p) buf[p] = pfx[p];
    const char *an = hal::arch_name();
    for (int j = 0; an[j]; ++j) buf[p++] = an[j];
    const char *sfx = " C++";
    for (int j = 0; sfx[j]; ++j) buf[p++] = sfx[j];
    buf[p] = '\0';

    gfx::draw_str(12, 8, buf, gfx::COL_BRIGHT);
    gfx::draw_str(12, 24, t.name, gfx::COL_PRIMARY);

    gfx::draw_str(248, 8, "LAP", gfx::COL_DIM);
    fmt_uint(buf, 2, static_cast<uint32_t>(c.lap_count + 1));
    gfx::draw_str(280, 8, buf, gfx::COL_BRIGHT);

    gfx::draw_str(248, 24, "CUR", gfx::COL_DIM);
    fmt_time(buf, c.cur_lap_ms > 0 ? c.cur_lap_ms : 1ULL);
    gfx::draw_str(280, 24, buf, gfx::COL_PRIMARY);

    gfx::draw_str(368, 24, "BEST", gfx::COL_DIM);
    fmt_time(buf, c.best_lap_ms);
    gfx::draw_str(408, 24, buf, gfx::COL_BRIGHT);

    gfx::draw_str(506, 8, "SPD", gfx::COL_DIM);
    fmt_speed(buf, c.speed);
    gfx::draw_str(538, 8, buf, gfx::COL_BRIGHT);
    gfx::draw_str(568, 8, "KMH", gfx::COL_DIM);

    gfx::draw_str(506, 24, "SLIP", gfx::COL_DIM);
    fmt_slip(buf, c.slip_deg);
    gfx::draw_str(546, 24, buf, c.drifting ? gfx::COL_HOT : gfx::COL_PRIMARY);
    gfx::draw_str(574, 24, "DEG", gfx::COL_DIM);

    if (c.drifting) {
        gfx::fill_rect(684, 6, 92, 16, gfx::COL_HOT);
        gfx::draw_str(706, 10, "DRIFT!", gfx::COL_BG);
    } else {
        gfx::rect(684, 6, 92, 16, gfx::COL_HUD_BORDER);
        gfx::draw_str(710, 10, "GRIP  ", gfx::COL_DIM);
    }
    gfx::draw_str(694, 26, show_rays ? "LIDAR:ON " : "LIDAR:OFF", gfx::COL_DIM);

    gfx::fill_rect(0, 548, gfx::FB_W, gfx::FB_H - 548, gfx::COL_HUD_BG);
    gfx::line(0, 547, gfx::FB_W - 1, 547, gfx::COL_HUD_BORDER);
    gfx::line(0, 546, gfx::FB_W - 1, 546, gfx::COL_GLOW);

    gfx::draw_str(12, 558, "LIDAR IN:", gfx::COL_DIM);
    const char *mode_str = (mode == DriveMode::NeatAI) ? "NN: NEAT AI" : "NN: MANUAL ";
    uint32_t mode_col = (mode == DriveMode::NeatAI) ? gfx::COL_PRIMARY : gfx::COL_DIM;
    gfx::draw_str(12, 574, mode_str, mode_col);

    for (int i = 0; i < CAR_NUM_SENSORS; ++i) {
        int bx = 108 + i * 24;
        gfx::rect(bx, 554, 16, 28, gfx::COL_HUD_BORDER);
        int fill_h = static_cast<int>(c.sensors[i] * 24.0f + 0.5f);
        if (fill_h < 0) fill_h = 0;
        if (fill_h > 24) fill_h = 24;
        if (fill_h > 0) {
            uint32_t col = (c.sensors[i] < 0.22f) ? gfx::COL_HOT : gfx::COL_PRIMARY;
            gfx::fill_rect(bx + 2, 580 - fill_h, 12, fill_h, col);
        }
        char lbl[3] = { 'S', static_cast<char>('0' + i), '\0' };
        gfx::draw_str(bx, 585, lbl, gfx::COL_DIM);
    }

    gfx::draw_str(290, 559, "WASD:DRIVE  SPACE:DRIFT  M:MODE  B:BRAIN", gfx::COL_PRIMARY);
    gfx::draw_str(290, 576, "R:RESET  T/1-3:TRACK  V:RAYS  Q:QUIT", gfx::COL_DIM);
}

} // namespace

extern "C" void kernel_main() {
    hal::init();

    hal::uart_puts("\n========================================\n");
    hal::uart_puts("  SISYPHOS v0.4 // ");
    hal::uart_puts(hal::arch_name());
    hal::uart_puts(" FREESTANDING C++ OS\n");
    hal::uart_puts("========================================\n");

    const size_t blob_len = static_cast<size_t>(g_neat_blob_end - g_neat_blob_start);
    if (g_neat.load(g_neat_blob_start, blob_len)) {
        hal::uart_puts("NEAT BLOB OK: G");
        hal::uart_put_dec(static_cast<int64_t>(g_neat.hdr.generation));
        hal::uart_puts(" N=");
        hal::uart_put_dec(static_cast<int64_t>(g_neat.hdr.num_nodes));
        hal::uart_puts(" C=");
        hal::uart_put_dec(static_cast<int64_t>(g_neat.hdr.num_conns));
        hal::uart_puts(" (");
        hal::uart_put_dec(static_cast<int64_t>(blob_len));
        hal::uart_puts(" B)\n");
    } else {
        hal::uart_puts("[WARN] NEAT BLOB INVALID\n");
    }

    int track_id = 0;
    bool show_rays = true;
    bool show_brain = g_neat.loaded;
    DriveMode mode = g_neat.loaded ? DriveMode::NeatAI : DriveMode::Manual;

    g_track.load(track_id);
    reset_car(hal::time_ms());

    hal::uart_puts("TRACK 01 READY: ");
    hal::uart_puts(g_track.name);
    hal::uart_puts("\n");

    uint64_t last_us = hal::time_us();
    float accum = 0.0f;

    for (;;) {
        uint64_t frame_start_us = hal::time_us();
        float elapsed = static_cast<float>(frame_start_us - last_us) * 1e-6f;
        last_us = frame_start_us;
        if (elapsed > 0.1f) elapsed = 0.1f;
        if (elapsed < 0.0f) elapsed = 0.0f;
        accum += elapsed;

        hal::poll_input();
        uint64_t now_ms = frame_start_us / 1000ULL;

        if (hal::key_pressed(hal::Key::Q)) {
            hal::uart_puts("SISYPHOS SHUTDOWN\n");
            hal::shutdown();
        }
        if (hal::key_pressed(hal::Key::R)) {
            reset_car(now_ms);
        }
        if (hal::key_pressed(hal::Key::T)) {
            track_id = (track_id + 1) % TRACK_COUNT;
            g_track.load(track_id);
            reset_car(now_ms);
        }
        if (hal::key_pressed(hal::Key::Num1)) {
            track_id = 0;
            g_track.load(track_id);
            reset_car(now_ms);
        }
        if (hal::key_pressed(hal::Key::Num2)) {
            track_id = 1;
            g_track.load(track_id);
            reset_car(now_ms);
        }
        if (hal::key_pressed(hal::Key::Num3)) {
            track_id = 2;
            g_track.load(track_id);
            reset_car(now_ms);
        }
        if (hal::key_pressed(hal::Key::V)) {
            show_rays = !show_rays;
        }
        if (hal::key_pressed(hal::Key::B)) {
            show_brain = !show_brain;
        }
        if (hal::key_pressed(hal::Key::M)) {
            if (g_neat.loaded) {
                mode = (mode == DriveMode::NeatAI) ? DriveMode::Manual : DriveMode::NeatAI;
            } else {
                mode = DriveMode::Manual;
            }
            reset_car(now_ms);
        }

        CarInput human_in{};
        if (hal::key_down(hal::Key::W) || hal::key_down(hal::Key::Up))    human_in.throttle += 1.0f;
        if (hal::key_down(hal::Key::S) || hal::key_down(hal::Key::Down))  human_in.throttle -= 1.0f;
        if (hal::key_down(hal::Key::D) || hal::key_down(hal::Key::Right)) human_in.steer    += 1.0f;
        if (hal::key_down(hal::Key::A) || hal::key_down(hal::Key::Left))  human_in.steer    -= 1.0f;
        human_in.handbrake = hal::key_down(hal::Key::Space);

        while (accum >= FIXED_DT) {
            if (mode == DriveMode::NeatAI) {
                g_car.step(g_track, eval_neat(g_car), FIXED_DT, now_ms);
            } else {
                g_car.step(g_track, human_in, FIXED_DT, now_ms);
            }
            accum -= FIXED_DT;
        }

        gfx::decay_phosphor();
        g_track.draw();
        if (show_brain && g_neat.loaded && mode == DriveMode::NeatAI) {
            struct BrainRect { int x, y, w, h; };
            static constexpr BrainRect RECTS[TRACK_COUNT] = {
                { 255, 248, 290, 124 }, // 01 // SISYPHUS LOOP
                { 255, 232, 290, 132 }, // 02 // VECTOR MONZA
                { 255, 278, 290, 114 }, // 03 // CYBERNETIC S
            };
            const BrainRect &br = RECTS[track_id % TRACK_COUNT];
            g_neat.draw_brain(br.x, br.y, br.w, br.h);
        }
        g_car.draw(show_rays);
        draw_hud(g_track, g_car, show_rays, mode);
        gfx::present();

        while ((hal::time_us() - frame_start_us) < FRAME_US) {}
    }
}

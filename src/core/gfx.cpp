#include "gfx.hpp"
#include "font8x8.hpp"

namespace gfx {

alignas(4096) static uint32_t g_fb_scanout[FB_W * FB_H];
alignas(4096) static uint32_t g_fb_back[FB_W * FB_H];

uint32_t *scanout_ptr() {
    return g_fb_scanout;
}

void clear(uint32_t color) {
    uint64_t c64 = (static_cast<uint64_t>(color) << 32) | static_cast<uint64_t>(color);
    auto *p = reinterpret_cast<uint64_t *>(g_fb_back);
    constexpr size_t count = (FB_W * FB_H) / 2;
    for (size_t i = 0; i < count; ++i) {
        p[i] = c64;
    }
}

void decay_phosphor() {
    /* Fast 64-bit SWAR phosphor trail decay (~75% per frame) */
    auto *p = reinterpret_cast<uint64_t *>(g_fb_back);
    constexpr uint64_t m1 = 0x007F7F7F007F7F7FULL;
    constexpr uint64_t m2 = 0x003F3F3F003F3F3FULL;
    constexpr size_t count = (FB_W * FB_H) / 2;
    for (size_t i = 0; i < count; ++i) {
        uint64_t v = p[i];
        if (v != 0ULL) {
            p[i] = ((v >> 1) & m1) + ((v >> 2) & m2);
        }
    }
}

void present() {
    /* Full-brightness copy (no scanlines) + crisp 2px P1 green bezel */
    auto *src = reinterpret_cast<const uint64_t *>(g_fb_back);
    auto *dst = reinterpret_cast<uint64_t *>(g_fb_scanout);
    constexpr uint64_t bg64 = (static_cast<uint64_t>(COL_BG) << 32) | static_cast<uint64_t>(COL_BG);
    constexpr size_t count = (FB_W * FB_H) / 2;
    for (size_t i = 0; i < count; ++i) {
        dst[i] = src[i] | bg64;
    }

    for (int x = 0; x < FB_W; ++x) {
        g_fb_scanout[x] = COL_HUD_BORDER;
        g_fb_scanout[(FB_H - 1) * FB_W + x] = COL_HUD_BORDER;
        if (x > 0 && x < FB_W - 1) {
            g_fb_scanout[FB_W + x] = COL_GLOW;
            g_fb_scanout[(FB_H - 2) * FB_W + x] = COL_GLOW;
        }
    }
    for (int y = 0; y < FB_H; ++y) {
        g_fb_scanout[y * FB_W] = COL_HUD_BORDER;
        g_fb_scanout[y * FB_W + (FB_W - 1)] = COL_HUD_BORDER;
        if (y > 0 && y < FB_H - 1) {
            g_fb_scanout[y * FB_W + 1] = COL_GLOW;
            g_fb_scanout[y * FB_W + (FB_W - 2)] = COL_GLOW;
        }
    }
}

static inline uint32_t sat_add_rgb(uint32_t a, uint32_t b) {
    uint32_t r  = ((a >> 16) & 0xFFU) + ((b >> 16) & 0xFFU);
    uint32_t g  = ((a >> 8)  & 0xFFU) + ((b >> 8)  & 0xFFU);
    uint32_t bl = (a & 0xFFU) + (b & 0xFFU);
    if (r > 255U) r = 255U;
    if (g > 255U) g = 255U;
    if (bl > 255U) bl = 255U;
    return (r << 16) | (g << 8) | bl;
}

static inline uint32_t max_rgb(uint32_t a, uint32_t b) {
    uint32_t r1 = (a >> 16) & 0xFFU, r2 = (b >> 16) & 0xFFU;
    uint32_t g1 = (a >> 8)  & 0xFFU, g2 = (b >> 8)  & 0xFFU;
    uint32_t b1 = a & 0xFFU,         b2 = b & 0xFFU;
    uint32_t r  = r1 > r2 ? r1 : r2;
    uint32_t g  = g1 > g2 ? g1 : g2;
    uint32_t bl = b1 > b2 ? b1 : b2;
    return (r << 16) | (g << 8) | bl;
}

void pixel(int x, int y, uint32_t color) {
    if (static_cast<unsigned>(x) < FB_W && static_cast<unsigned>(y) < FB_H) {
        g_fb_back[y * FB_W + x] = color;
    }
}

void pixel_max(int x, int y, uint32_t color) {
    if (static_cast<unsigned>(x) < FB_W && static_cast<unsigned>(y) < FB_H) {
        size_t idx = static_cast<size_t>(y) * FB_W + static_cast<size_t>(x);
        g_fb_back[idx] = max_rgb(g_fb_back[idx], color);
    }
}

void pixel_add(int x, int y, uint32_t color) {
    if (static_cast<unsigned>(x) < FB_W && static_cast<unsigned>(y) < FB_H) {
        size_t idx = static_cast<size_t>(y) * FB_W + static_cast<size_t>(x);
        g_fb_back[idx] = sat_add_rgb(g_fb_back[idx], color);
    }
}

static inline int iabs(int v) { return v < 0 ? -v : v; }

void line(int x0, int y0, int x1, int y1, uint32_t color) {
    int dx = iabs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pixel_max(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void line_glow(int x0, int y0, int x1, int y1, uint32_t core, uint32_t halo) {
    int dx = iabs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pixel_max(x0, y0, core);
        pixel_max(x0 + 1, y0, halo);
        pixel_max(x0 - 1, y0, halo);
        pixel_max(x0, y0 + 1, halo);
        pixel_max(x0, y0 - 1, halo);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void dashed_line(int x0, int y0, int x1, int y1, uint32_t color, int dash_len, int gap_len) {
    int dx = iabs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int period = dash_len + gap_len;
    int step = 0;
    for (;;) {
        if ((step % period) < dash_len) {
            pixel_max(x0, y0, color);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        ++step;
    }
}

void fill_circle(int cx, int cy, int r, uint32_t color) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int py = cy + dy;
        if (static_cast<unsigned>(py) >= FB_H) continue;
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r2) {
                int px = cx + dx;
                if (static_cast<unsigned>(px) < FB_W) {
                    g_fb_back[py * FB_W + px] = color;
                }
            }
        }
    }
}

void rect(int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    line(x, y, x + w - 1, y, color);
    line(x, y + h - 1, x + w - 1, y + h - 1, color);
    line(x, y, x, y + h - 1, color);
    line(x + w - 1, y, x + w - 1, y + h - 1, color);
}

void fill_rect(int x, int y, int w, int h, uint32_t color) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w;
    int y1 = y + h > FB_H ? FB_H : y + h;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = g_fb_back + py * FB_W;
        for (int px = x0; px < x1; ++px) {
            row[px] = color;
        }
    }
}

void draw_char(int x, int y, char c, uint32_t color) {
    if (c < 32 || c > 126) return;
    const uint8_t *glyph = FONT8X8[static_cast<int>(c) - 32];
    for (int row = 0; row < 8; ++row) {
        uint8_t bits = glyph[row];
        if (bits == 0) continue;
        for (int col = 0; col < 8; ++col) {
            if (bits & (0x80U >> col)) {
                pixel(x + col, y + row, color);
            }
        }
    }
}

void draw_str(int x, int y, const char *s, uint32_t color) {
    while (*s) {
        draw_char(x, y, *s, color);
        x += 8;
        ++s;
    }
}

} // namespace gfx

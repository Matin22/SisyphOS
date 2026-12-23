#pragma once
#include "types.hpp"

namespace gfx {

inline constexpr int FB_W = 800;
inline constexpr int FB_H = 600;

/* Strictly P1 Phosphor Green CRT + warm amber drift accent */
inline constexpr uint32_t COL_BG         = 0x00020804U;
inline constexpr uint32_t COL_GRATICULE  = 0x000A2213U;
inline constexpr uint32_t COL_HUD_BG     = 0x00030C06U;
inline constexpr uint32_t COL_HUD_BORDER = 0x001B6D3CU;
inline constexpr uint32_t COL_GLOW       = 0x000F522BU;
inline constexpr uint32_t COL_PRIMARY    = 0x0035FF85U;
inline constexpr uint32_t COL_BRIGHT     = 0x00D0FFE4U;
inline constexpr uint32_t COL_HOT        = 0x00FFB347U;
inline constexpr uint32_t COL_DIM        = 0x001D7A43U;
inline constexpr uint32_t COL_RAY        = 0x00165E34U;
inline constexpr uint32_t COL_RAY_HIT    = 0x0085FFBAU;
inline constexpr uint32_t COL_SKID       = 0x0024B860U;

uint32_t *scanout_ptr();
void      clear(uint32_t color);
void      decay_phosphor();
void      present();

void pixel(int x, int y, uint32_t color);
void pixel_max(int x, int y, uint32_t color);
void pixel_add(int x, int y, uint32_t color);

void line(int x0, int y0, int x1, int y1, uint32_t color);
void line_glow(int x0, int y0, int x1, int y1, uint32_t core, uint32_t halo);
void dashed_line(int x0, int y0, int x1, int y1, uint32_t color, int dash_len, int gap_len);

void fill_circle(int cx, int cy, int r, uint32_t color);
void rect(int x, int y, int w, int h, uint32_t color);
void fill_rect(int x, int y, int w, int h, uint32_t color);

void draw_char(int x, int y, char c, uint32_t color);
void draw_str(int x, int y, const char *s, uint32_t color);

} // namespace gfx

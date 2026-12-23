#pragma once

#ifdef SISYPHOS_HEADLESS_TRAINER
#include <cstddef>
#include <cstdint>
#include <cstring>
#else
using uint8_t   = unsigned char;
using int8_t    = signed char;
using uint16_t  = unsigned short;
using int16_t   = signed short;
using uint32_t  = unsigned int;
using int32_t   = signed int;
using uint64_t  = unsigned long long;
using int64_t   = signed long long;
using size_t    = __SIZE_TYPE__;
using uintptr_t = __UINTPTR_TYPE__;

extern "C" {
void  *memset(void *dst, int c, size_t n);
void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
int    strcmp(const char *a, const char *b);
size_t strlen(const char *s);
}
#endif

struct Vec2 {
    float x;
    float y;
};

static inline constexpr uint16_t bswap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

static inline constexpr uint32_t bswap32(uint32_t v) {
    return ((v & 0x000000FFU) << 24) |
           ((v & 0x0000FF00U) << 8)  |
           ((v & 0x00FF0000U) >> 8)  |
           ((v & 0xFF000000U) >> 24);
}

static inline constexpr uint64_t bswap64(uint64_t v) {
    return (static_cast<uint64_t>(bswap32(static_cast<uint32_t>(v & 0xFFFFFFFFULL))) << 32) |
           static_cast<uint64_t>(bswap32(static_cast<uint32_t>(v >> 32)));
}

#include "types.hpp"

extern "C" {

void *memset(void *dst, int c, size_t n) {
    auto *p = static_cast<uint8_t *>(dst);
    uint8_t v = static_cast<uint8_t>(c);
    while (n && (reinterpret_cast<uintptr_t>(p) & 7U) != 0U) {
        *p++ = v;
        --n;
    }
    if (n >= 8U) {
        uint64_t pat = v;
        pat |= pat << 8;
        pat |= pat << 16;
        pat |= pat << 32;
        auto *p64 = reinterpret_cast<uint64_t *>(p);
        while (n >= 8U) {
            *p64++ = pat;
            n -= 8U;
        }
        p = reinterpret_cast<uint8_t *>(p64);
    }
    while (n--) {
        *p++ = v;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
    auto *d = static_cast<uint8_t *>(dst);
    auto *s = static_cast<const uint8_t *>(src);
    /* Only use 64-bit copies when both pointers are 8-byte aligned (safe on AArch64 MMU-off) */
    if (((reinterpret_cast<uintptr_t>(d) | reinterpret_cast<uintptr_t>(s)) & 7U) == 0U) {
        auto *d64 = reinterpret_cast<uint64_t *>(d);
        auto *s64 = reinterpret_cast<const uint64_t *>(s);
        while (n >= 8U) {
            *d64++ = *s64++;
            n -= 8U;
        }
        d = reinterpret_cast<uint8_t *>(d64);
        s = reinterpret_cast<const uint8_t *>(s64);
    }
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    auto *d = static_cast<uint8_t *>(dst);
    auto *s = static_cast<const uint8_t *>(src);
    if (d < s) {
        while (n--) {
            *d++ = *s++;
        }
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
    }
    return dst;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        ++a;
        ++b;
    }
    return static_cast<int>(static_cast<unsigned char>(*a)) -
           static_cast<int>(static_cast<unsigned char>(*b));
}

size_t strlen(const char *s) {
    size_t len = 0;
    while (s[len]) {
        ++len;
    }
    return len;
}

} // extern "C"

#include "hal.hpp"
#include "gfx.hpp"
#include "ramfb.hpp"

namespace {

constexpr uint16_t COM1 = 0x3F8;
constexpr uint16_t KBD_DATA = 0x60;
constexpr uint16_t KBD_STAT = 0x64;

bool g_key_down[static_cast<size_t>(hal::Key::Count)];
bool g_key_pressed[static_cast<size_t>(hal::Key::Count)];
bool g_ext_prefix = false;
uint64_t g_tsc_per_us = 2500ULL;
uint64_t g_tsc_boot = 0ULL;

static inline uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outb(uint16_t port, uint8_t v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline void outw(uint16_t port, uint16_t v) {
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint64_t rdtsc() {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return (static_cast<uint64_t>(hi) << 32) | static_cast<uint64_t>(lo);
}

void calibrate_tsc() {
    /* Use PIT channel 2 one-shot (~10 ms = 11932 ticks at 1.193182 MHz) */
    uint8_t gate = inb(0x61);
    outb(0x61, static_cast<uint8_t>((gate & 0xFD) | 0x01)); // speaker off, gate on
    outb(0x43, 0xB0);                                       // ch2, lobyte/hibyte, mode 0
    constexpr uint16_t pit_ticks = 11932U;                  // ~10.000 ms
    outb(0x42, static_cast<uint8_t>(pit_ticks & 0xFFU));
    outb(0x42, static_cast<uint8_t>(pit_ticks >> 8));

    uint64_t t0 = rdtsc();
    while ((inb(0x61) & 0x20U) == 0U) {} // wait for OUT2 high
    uint64_t t1 = rdtsc();

    uint64_t per_us = (t1 - t0) / 10000ULL;
    g_tsc_per_us = per_us > 100ULL ? per_us : 2500ULL;
    g_tsc_boot = rdtsc();
}

hal::Key map_scancode_set1(uint8_t code, bool ext) {
    if (ext) {
        switch (code) {
            case 0x48: return hal::Key::Up;
            case 0x50: return hal::Key::Down;
            case 0x4B: return hal::Key::Left;
            case 0x4D: return hal::Key::Right;
            default:   return hal::Key::None;
        }
    }
    switch (code) {
        case 0x02: return hal::Key::Num1;
        case 0x03: return hal::Key::Num2;
        case 0x04: return hal::Key::Num3;
        case 0x10: return hal::Key::Q;
        case 0x11: return hal::Key::W;
        case 0x13: return hal::Key::R;
        case 0x14: return hal::Key::T;
        case 0x1E: return hal::Key::A;
        case 0x1F: return hal::Key::S;
        case 0x20: return hal::Key::D;
        case 0x2F: return hal::Key::V;
        case 0x30: return hal::Key::B;
        case 0x32: return hal::Key::M;
        case 0x39: return hal::Key::Space;
        default:   return hal::Key::None;
    }
}

void poll_ps2() {
    while ((inb(KBD_STAT) & 0x01U) != 0U) {
        uint8_t sc = inb(KBD_DATA);
        if (sc == 0xE0U) {
            g_ext_prefix = true;
            continue;
        }
        bool released = (sc & 0x80U) != 0U;
        uint8_t code = static_cast<uint8_t>(sc & 0x7FU);
        hal::Key k = map_scancode_set1(code, g_ext_prefix);
        g_ext_prefix = false;
        if (k != hal::Key::None) {
            size_t idx = static_cast<size_t>(k);
            if (!released) {
                if (!g_key_down[idx]) g_key_pressed[idx] = true;
                g_key_down[idx] = true;
            } else {
                g_key_down[idx] = false;
            }
        }
    }
}

void poll_uart_fallback() {
    while ((inb(COM1 + 5) & 0x01U) != 0U) {
        uint8_t ch = inb(COM1);
        hal::Key k = hal::Key::None;
        if (ch == 'r' || ch == 'R') k = hal::Key::R;
        else if (ch == 't' || ch == 'T') k = hal::Key::T;
        else if (ch == 'v' || ch == 'V') k = hal::Key::V;
        else if (ch == 'm' || ch == 'M') k = hal::Key::M;
        else if (ch == 'b' || ch == 'B') k = hal::Key::B;
        else if (ch == 'q' || ch == 'Q') k = hal::Key::Q;
        else if (ch == '1') k = hal::Key::Num1;
        else if (ch == '2') k = hal::Key::Num2;
        else if (ch == '3') k = hal::Key::Num3;
        if (k != hal::Key::None) {
            g_key_pressed[static_cast<size_t>(k)] = true;
        }
    }
}

} // namespace

namespace hal {

const char *arch_name() { return "X86_64"; }
uint32_t   *framebuffer() { return gfx::scanout_ptr(); }

void memory_barrier() {
    __asm__ volatile("mfence" ::: "memory");
}

void uart_putc(char c) {
    if (c == '\n') {
        while ((inb(COM1 + 5) & 0x20U) == 0U) {}
        outb(COM1, '\r');
    }
    while ((inb(COM1 + 5) & 0x20U) == 0U) {}
    outb(COM1, static_cast<uint8_t>(c));
}

void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

void uart_put_hex(uint64_t v) {
    static constexpr char hex[] = "0123456789ABCDEF";
    uart_puts("0x");
    for (int i = 60; i >= 0; i -= 4) uart_putc(hex[(v >> i) & 0xFU]);
}

void uart_put_dec(int64_t v) {
    char buf[24];
    int idx = 0;
    uint64_t u;
    if (v < 0) {
        uart_putc('-');
        u = static_cast<uint64_t>(-(v + 1)) + 1ULL;
    } else {
        u = static_cast<uint64_t>(v);
    }
    if (u == 0) { uart_putc('0'); return; }
    while (u > 0) { buf[idx++] = static_cast<char>('0' + (u % 10ULL)); u /= 10ULL; }
    while (idx > 0) uart_putc(buf[--idx]);
}

uint64_t time_us() {
    return (rdtsc() - g_tsc_boot) / g_tsc_per_us;
}

uint64_t time_ms() {
    return time_us() / 1000ULL;
}

void init() {
    outb(COM1 + 1, 0x00); // disable COM1 interrupts
    outb(COM1 + 3, 0x80); // DLAB on
    outb(COM1 + 0, 0x03); // 38400 baud
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); // 8N1
    outb(COM1 + 2, 0xC7); // FIFO enable

    calibrate_tsc();
    memset(g_key_down, 0, sizeof(g_key_down));
    memset(g_key_pressed, 0, sizeof(g_key_pressed));

    /* Drain any stale PS/2 bytes */
    while ((inb(KBD_STAT) & 0x01U) != 0U) (void)inb(KBD_DATA);

    if (!drv::ramfb_init_ioport(gfx::scanout_ptr(), gfx::FB_W, gfx::FB_H)) {
        uart_puts("[FATAL] Display init failed\n");
        shutdown();
    }
    uart_puts("PS2-KBD OK @ 0x60/0x64\n");
}

void poll_input() {
    poll_ps2();
    poll_uart_fallback();
}

bool key_down(Key k) {
    return g_key_down[static_cast<size_t>(k)];
}

bool key_pressed(Key k) {
    size_t idx = static_cast<size_t>(k);
    bool p = g_key_pressed[idx];
    g_key_pressed[idx] = false;
    return p;
}

[[noreturn]] void shutdown() {
    outw(0x604, 0x2000);   // QEMU pc (PIIX4) ACPI poweroff
    outw(0xB004, 0x2000);  // Bochs / older QEMU fallback
    for (;;) { __asm__ volatile("cli; hlt"); }
}

} // namespace hal

#include "hal.hpp"
#include "gfx.hpp"
#include "ramfb.hpp"
#include "virtio_kbd.hpp"

namespace {

constexpr uint64_t PL011_BASE     = 0x09000000ULL;
constexpr uint64_t FW_CFG_BASE    = 0x09020000ULL;
constexpr uint64_t VIRTIO_BASE    = 0x0A000000ULL;
constexpr uint64_t VIRTIO_STRIDE  = 0x200ULL;
constexpr int      VIRTIO_SLOTS   = 32;

bool g_key_down[static_cast<size_t>(hal::Key::Count)];
bool g_key_pressed[static_cast<size_t>(hal::Key::Count)];
uint64_t g_cntfrq = 62500000ULL;

int uart_getc_nonblock() {
    auto *fr = reinterpret_cast<volatile uint32_t *>(PL011_BASE + 0x18ULL);
    if ((*fr & (1U << 4)) != 0U) return -1; // RXFE
    return static_cast<int>(*reinterpret_cast<volatile uint32_t *>(PL011_BASE + 0x00ULL) & 0xFFU);
}

void trigger_uart_key(int ch) {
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

uint64_t read_cntpct() {
    uint64_t v;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(v));
    return v;
}

} // namespace

namespace hal {

const char *arch_name() { return "ARM64"; }
uint32_t   *framebuffer() { return gfx::scanout_ptr(); }

void memory_barrier() {
    __asm__ volatile("dsb sy; isb" ::: "memory");
}

void uart_putc(char c) {
    auto *dr = reinterpret_cast<volatile uint32_t *>(PL011_BASE + 0x00ULL);
    auto *fr = reinterpret_cast<volatile uint32_t *>(PL011_BASE + 0x18ULL);
    if (c == '\n') {
        while ((*fr & (1U << 5)) != 0U) {} // TXFF
        *dr = '\r';
    }
    while ((*fr & (1U << 5)) != 0U) {}
    *dr = static_cast<uint32_t>(static_cast<uint8_t>(c));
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
    uint64_t ticks = read_cntpct();
    uint64_t f = g_cntfrq ? g_cntfrq : 62500000ULL;
    return (ticks / f) * 1000000ULL + ((ticks % f) * 1000000ULL) / f;
}

uint64_t time_ms() {
    return time_us() / 1000ULL;
}

void init() {
    uint64_t freq = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq > 0) g_cntfrq = freq;

    memset(g_key_down, 0, sizeof(g_key_down));
    memset(g_key_pressed, 0, sizeof(g_key_pressed));

    if (!drv::ramfb_init_mmio(FW_CFG_BASE, gfx::scanout_ptr(), gfx::FB_W, gfx::FB_H)) {
        uart_puts("[FATAL] Display init failed\n");
        shutdown();
    }
    drv::virtio_kbd_init(VIRTIO_BASE, VIRTIO_STRIDE, VIRTIO_SLOTS);
}

void poll_input() {
    drv::virtio_kbd_poll(g_key_down, g_key_pressed);
    int ch;
    while ((ch = uart_getc_nonblock()) >= 0) {
        trigger_uart_key(ch);
    }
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
    /* PSCI 0.2/1.0 SYSTEM_OFF via HVC (method="hvc" verified in AArch64 virt DTB) */
    register uint64_t x0 __asm__("x0") = 0x84000008ULL;
    __asm__ volatile("hvc #0" : "+r"(x0) :: "memory");
    for (;;) { __asm__ volatile("wfe"); }
}

} // namespace hal

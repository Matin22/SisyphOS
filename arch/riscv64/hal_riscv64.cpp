#include "hal.hpp"
#include "gfx.hpp"
#include "ramfb.hpp"
#include "virtio_kbd.hpp"

namespace {

constexpr uint64_t UART_BASE      = 0x10000000ULL;
constexpr uint64_t CLINT_MTIME    = 0x0200BFF8ULL;
constexpr uint64_t FW_CFG_BASE    = 0x10100000ULL;
constexpr uint64_t VIRTIO_BASE    = 0x10001000ULL;
constexpr uint64_t VIRTIO_STRIDE  = 0x1000ULL;
constexpr int      VIRTIO_SLOTS   = 8;
constexpr uint64_t VIRT_TEST_BASE = 0x00100000ULL;
constexpr uint32_t VIRT_TEST_PASS = 0x5555U;

bool g_key_down[static_cast<size_t>(hal::Key::Count)];
bool g_key_pressed[static_cast<size_t>(hal::Key::Count)];

int uart_getc_nonblock() {
    if ((*reinterpret_cast<volatile uint8_t *>(UART_BASE + 5) & 0x01U) == 0U) return -1;
    return *reinterpret_cast<volatile uint8_t *>(UART_BASE + 0);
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

} // namespace

namespace hal {

const char *arch_name() { return "RV64"; }
uint32_t   *framebuffer() { return gfx::scanout_ptr(); }

void memory_barrier() {
    __asm__ volatile("fence rw, rw" ::: "memory");
}

void uart_putc(char c) {
    auto *thr = reinterpret_cast<volatile uint8_t *>(UART_BASE + 0);
    auto *lsr = reinterpret_cast<volatile uint8_t *>(UART_BASE + 5);
    if (c == '\n') {
        while ((*lsr & 0x20U) == 0U) {}
        *thr = '\r';
    }
    while ((*lsr & 0x20U) == 0U) {}
    *thr = static_cast<uint8_t>(c);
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
    return (*reinterpret_cast<volatile uint64_t *>(CLINT_MTIME)) / 10ULL;
}

uint64_t time_ms() {
    return (*reinterpret_cast<volatile uint64_t *>(CLINT_MTIME)) / 10000ULL;
}

void init() {
    *reinterpret_cast<volatile uint8_t *>(UART_BASE + 1) = 0x00;
    *reinterpret_cast<volatile uint8_t *>(UART_BASE + 3) = 0x03;
    *reinterpret_cast<volatile uint8_t *>(UART_BASE + 2) = 0x07;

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
    *reinterpret_cast<volatile uint32_t *>(VIRT_TEST_BASE) = VIRT_TEST_PASS;
    memory_barrier();
    for (;;) { __asm__ volatile("wfi"); }
}

} // namespace hal

extern "C" void rv64_trap(uint64_t mcause, uint64_t mepc, uint64_t mtval) {
    hal::uart_puts("\n[TRAP] mcause=");
    hal::uart_put_hex(mcause);
    hal::uart_puts(" mepc=");
    hal::uart_put_hex(mepc);
    hal::uart_puts(" mtval=");
    hal::uart_put_hex(mtval);
    hal::uart_puts("\n");
    for (;;) { __asm__ volatile("wfi"); }
}

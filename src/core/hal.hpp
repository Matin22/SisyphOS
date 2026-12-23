#pragma once
#include "types.hpp"

namespace hal {

enum class Key : uint8_t {
    None = 0,
    W, A, S, D,
    Up, Down, Left, Right,
    Space,
    R, T, V, M, B, Q,
    Num1, Num2, Num3,
    Count
};

void        init();
const char *arch_name();
uint32_t   *framebuffer();
uint64_t    time_us();
uint64_t    time_ms();
void        poll_input();
bool        key_down(Key k);
bool        key_pressed(Key k);
void        uart_putc(char c);
void        uart_puts(const char *s);
void        uart_put_hex(uint64_t v);
void        uart_put_dec(int64_t v);
[[noreturn]] void shutdown();
void        memory_barrier();

} // namespace hal

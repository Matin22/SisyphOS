#pragma once
#include "types.hpp"
#include "hal.hpp"

namespace drv {

bool virtio_kbd_init(uint64_t mmio_base, uint64_t stride, int slots);
void virtio_kbd_poll(bool *key_down, bool *key_pressed);

} // namespace drv

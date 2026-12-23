#pragma once
#include "types.hpp"

namespace drv {

bool ramfb_init_mmio(uint64_t fw_cfg_base, uint32_t *fb_phys, uint32_t width, uint32_t height);
#if defined(__x86_64__)
bool ramfb_init_ioport(uint32_t *fb_phys, uint32_t width, uint32_t height);
#endif

} // namespace drv

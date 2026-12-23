#include "ramfb.hpp"
#include "hal.hpp"

namespace drv {
namespace {

constexpr uint16_t FW_CFG_FILE_DIR  = 0x0019U;
constexpr uint32_t FW_CFG_DMA_ERR   = 0x01U;
constexpr uint32_t FW_CFG_DMA_SEL   = 0x08U;
constexpr uint32_t FW_CFG_DMA_WRITE = 0x10U;
constexpr uint32_t DRM_XRGB8888     = 0x34325258U;

struct FwCfgDma {
    uint32_t control;
    uint32_t length;
    uint64_t address;
};

struct RamfbCfg {
    uint64_t addr;
    uint32_t fourcc;
    uint32_t flags;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
};

static_assert(sizeof(FwCfgDma) == 16, "FwCfgDma must be 16 bytes");
static_assert(__builtin_offsetof(RamfbCfg, stride) == 24, "RamfbCfg layout mismatch");

alignas(16) FwCfgDma g_dma;
alignas(16) RamfbCfg g_cfg;

bool finish_ramfb_dma(uint16_t sel, uint32_t *fb_phys, uint32_t width, uint32_t height,
                      void (*trigger_dma)(uint64_t dma_addr)) {
    g_cfg.addr   = bswap64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(fb_phys)));
    g_cfg.fourcc = bswap32(DRM_XRGB8888);
    g_cfg.flags  = 0U;
    g_cfg.width  = bswap32(width);
    g_cfg.height = bswap32(height);
    g_cfg.stride = bswap32(width * 4U);

    uint32_t ctl  = (static_cast<uint32_t>(sel) << 16) | FW_CFG_DMA_SEL | FW_CFG_DMA_WRITE;
    g_dma.control = bswap32(ctl);
    g_dma.length  = bswap32(28U); // exact RAMFBCfg size (no trailing struct pad)
    g_dma.address = bswap64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_cfg)));

    hal::memory_barrier();
    trigger_dma(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_dma)));

    volatile uint32_t *dma_ctl = &g_dma.control;
    for (uint32_t timeout = 10000000U; timeout > 0U; --timeout) {
        hal::memory_barrier();
        uint32_t c = *dma_ctl;
        if (c == 0U) {
            hal::uart_puts("RAMFB ");
            hal::uart_put_dec(static_cast<int64_t>(width));
            hal::uart_putc('x');
            hal::uart_put_dec(static_cast<int64_t>(height));
            hal::uart_puts(" XRGB8888 OK\n");
            return true;
        }
        if ((bswap32(c) & FW_CFG_DMA_ERR) != 0U) {
            hal::uart_puts("[ERR] ramfb DMA failed ctl=");
            hal::uart_put_hex(bswap32(c));
            hal::uart_puts("\n");
            return false;
        }
    }
    hal::uart_puts("[ERR] ramfb DMA timeout\n");
    return false;
}

uint32_t read_be32(uint8_t (*read_byte)()) {
    uint32_t b0 = read_byte();
    uint32_t b1 = read_byte();
    uint32_t b2 = read_byte();
    uint32_t b3 = read_byte();
    return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}

uint16_t read_be16(uint8_t (*read_byte)()) {
    uint16_t b0 = read_byte();
    uint16_t b1 = read_byte();
    return static_cast<uint16_t>((b0 << 8) | b1);
}

bool find_ramfb_file(uint8_t (*read_byte)(), uint16_t &out_sel) {
    uint32_t count = read_be32(read_byte);
    if (count > 1024U) return false;
    for (uint32_t i = 0; i < count; ++i) {
        (void)read_be32(read_byte); // size
        uint16_t sel = read_be16(read_byte);
        (void)read_be16(read_byte); // reserved
        char name[56];
        for (int j = 0; j < 56; ++j) {
            name[j] = static_cast<char>(read_byte());
        }
        name[55] = '\0';
        if (strcmp(name, "etc/ramfb") == 0) {
            out_sel = sel;
            return true;
        }
    }
    return false;
}

uint64_t g_mmio_base = 0;
uint8_t mmio_read_byte() {
    return *reinterpret_cast<volatile uint8_t *>(g_mmio_base + 0x00ULL);
}
void mmio_trigger_dma(uint64_t dma_addr) {
    *reinterpret_cast<volatile uint32_t *>(g_mmio_base + 0x10ULL) = bswap32(static_cast<uint32_t>(dma_addr >> 32));
    *reinterpret_cast<volatile uint32_t *>(g_mmio_base + 0x14ULL) = bswap32(static_cast<uint32_t>(dma_addr & 0xFFFFFFFFULL));
}

#if defined(__x86_64__)
static inline uint8_t x86_inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void x86_outw(uint16_t port, uint16_t v) {
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline void x86_outl(uint16_t port, uint32_t v) {
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}
uint8_t ioport_read_byte() {
    return x86_inb(0x511);
}
void ioport_trigger_dma(uint64_t dma_addr) {
    x86_outl(0x514, bswap32(static_cast<uint32_t>(dma_addr >> 32)));
    x86_outl(0x518, bswap32(static_cast<uint32_t>(dma_addr & 0xFFFFFFFFULL)));
}
#endif

} // namespace

bool ramfb_init_mmio(uint64_t fw_cfg_base, uint32_t *fb_phys, uint32_t width, uint32_t height) {
    g_mmio_base = fw_cfg_base;
    /* QEMU fw_cfg MMIO region is DEVICE_BIG_ENDIAN */
    *reinterpret_cast<volatile uint16_t *>(g_mmio_base + 0x08ULL) = bswap16(FW_CFG_FILE_DIR);
    hal::memory_barrier();

    uint16_t sel = 0;
    if (!find_ramfb_file(mmio_read_byte, sel)) {
        hal::uart_puts("[ERR] fw_cfg: etc/ramfb not found\n");
        return false;
    }
    return finish_ramfb_dma(sel, fb_phys, width, height, mmio_trigger_dma);
}

#if defined(__x86_64__)
bool ramfb_init_ioport(uint32_t *fb_phys, uint32_t width, uint32_t height) {
    /* x86 fw_cfg IO selector port 0x510 is little-endian */
    x86_outw(0x510, FW_CFG_FILE_DIR);
    hal::memory_barrier();

    uint16_t sel = 0;
    if (!find_ramfb_file(ioport_read_byte, sel)) {
        hal::uart_puts("[ERR] fw_cfg(io): etc/ramfb not found\n");
        return false;
    }
    return finish_ramfb_dma(sel, fb_phys, width, height, ioport_trigger_dma);
}
#endif

} // namespace drv

#include "virtio_kbd.hpp"

namespace drv {
namespace {

constexpr uint32_t VIRTIO_MAGIC          = 0x74726976U;
constexpr uint32_t VIRTIO_VERSION_MODERN = 2U;
constexpr uint32_t VIRTIO_ID_INPUT       = 18U;
constexpr uint32_t VQ_SIZE               = 64U;
constexpr uint32_t EV_KEY                = 1U;
constexpr uint16_t VIRTQ_DESC_F_WRITE    = 2U;

constexpr uint32_t REG_MAGIC             = 0x000;
constexpr uint32_t REG_VERSION           = 0x004;
constexpr uint32_t REG_DEVICE_ID         = 0x008;
constexpr uint32_t REG_DEV_FEATURES      = 0x010;
constexpr uint32_t REG_DEV_FEATURES_SEL  = 0x014;
constexpr uint32_t REG_DRV_FEATURES      = 0x020;
constexpr uint32_t REG_DRV_FEATURES_SEL  = 0x024;
constexpr uint32_t REG_QUEUE_SEL         = 0x030;
constexpr uint32_t REG_QUEUE_NUM_MAX     = 0x034;
constexpr uint32_t REG_QUEUE_NUM         = 0x038;
constexpr uint32_t REG_QUEUE_READY       = 0x044;
constexpr uint32_t REG_QUEUE_NOTIFY      = 0x050;
constexpr uint32_t REG_INT_STATUS        = 0x060;
constexpr uint32_t REG_INT_ACK           = 0x064;
constexpr uint32_t REG_STATUS            = 0x070;
constexpr uint32_t REG_QUEUE_DESC_LOW    = 0x080;
constexpr uint32_t REG_QUEUE_DESC_HIGH   = 0x084;
constexpr uint32_t REG_QUEUE_DRV_LOW     = 0x090;
constexpr uint32_t REG_QUEUE_DRV_HIGH    = 0x094;
constexpr uint32_t REG_QUEUE_DEV_LOW     = 0x0A0;
constexpr uint32_t REG_QUEUE_DEV_HIGH    = 0x0A4;

struct VirtqDesc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
};

struct VirtqAvail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[VQ_SIZE];
    uint16_t used_event;
};

struct VirtqUsedElem {
    uint32_t id;
    uint32_t len;
};

struct VirtqUsed {
    uint16_t flags;
    uint16_t idx;
    VirtqUsedElem ring[VQ_SIZE];
    uint16_t avail_event;
};

struct VirtioInputEvent {
    uint16_t type;
    uint16_t code;
    uint32_t value;
};

alignas(4096) VirtqDesc        g_desc[VQ_SIZE];
alignas(4096) VirtqAvail       g_avail;
alignas(4096) VirtqUsed        g_used;
alignas(64)   VirtioInputEvent g_events[VQ_SIZE];

uint64_t g_base = 0;
uint16_t g_last_used_idx = 0;
uint16_t g_avail_idx = 0;
bool     g_ready = false;

static inline uint32_t r32(uint64_t base, uint32_t off) {
    return *reinterpret_cast<volatile uint32_t *>(base + off);
}
static inline void w32(uint64_t base, uint32_t off, uint32_t v) {
    *reinterpret_cast<volatile uint32_t *>(base + off) = v;
}

hal::Key map_evdev(uint16_t code) {
    switch (code) {
        case 2:   return hal::Key::Num1;
        case 3:   return hal::Key::Num2;
        case 4:   return hal::Key::Num3;
        case 16:  return hal::Key::Q;
        case 17:  return hal::Key::W;
        case 19:  return hal::Key::R;
        case 20:  return hal::Key::T;
        case 30:  return hal::Key::A;
        case 31:  return hal::Key::S;
        case 32:  return hal::Key::D;
        case 47:  return hal::Key::V;
        case 48:  return hal::Key::B;
        case 50:  return hal::Key::M;
        case 57:  return hal::Key::Space;
        case 103: return hal::Key::Up;
        case 105: return hal::Key::Left;
        case 106: return hal::Key::Right;
        case 108: return hal::Key::Down;
        default:  return hal::Key::None;
    }
}

} // namespace

bool virtio_kbd_init(uint64_t mmio_base, uint64_t stride, int slots) {
    uint64_t found = 0;
    for (int i = 0; i < slots; ++i) {
        uint64_t base = mmio_base + static_cast<uint64_t>(i) * stride;
        if (r32(base, REG_MAGIC) == VIRTIO_MAGIC &&
            r32(base, REG_VERSION) == VIRTIO_VERSION_MODERN &&
            r32(base, REG_DEVICE_ID) == VIRTIO_ID_INPUT) {
            found = base;
            break;
        }
    }
    if (found == 0) {
        hal::uart_puts("[WARN] VIRTIO-KBD not found\n");
        return false;
    }

    g_base = found;
    w32(g_base, REG_STATUS, 0);
    hal::memory_barrier();

    uint32_t status = 1U; // ACK
    w32(g_base, REG_STATUS, status);
    status |= 2U;         // DRIVER
    w32(g_base, REG_STATUS, status);

    w32(g_base, REG_DEV_FEATURES_SEL, 0);
    (void)r32(g_base, REG_DEV_FEATURES);
    w32(g_base, REG_DRV_FEATURES_SEL, 0);
    w32(g_base, REG_DRV_FEATURES, 0);

    w32(g_base, REG_DEV_FEATURES_SEL, 1);
    uint32_t feat_hi = r32(g_base, REG_DEV_FEATURES);
    w32(g_base, REG_DRV_FEATURES_SEL, 1);
    w32(g_base, REG_DRV_FEATURES, feat_hi & 1U); // VIRTIO_F_VERSION_1

    status |= 8U; // FEATURES_OK
    w32(g_base, REG_STATUS, status);
    hal::memory_barrier();
    if ((r32(g_base, REG_STATUS) & 8U) == 0U) {
        hal::uart_puts("[ERR] VIRTIO-KBD FEATURES_OK rejected\n");
        return false;
    }

    w32(g_base, REG_QUEUE_SEL, 0);
    if (r32(g_base, REG_QUEUE_NUM_MAX) < VQ_SIZE) {
        hal::uart_puts("[ERR] VIRTIO-KBD queue too small\n");
        return false;
    }
    w32(g_base, REG_QUEUE_NUM, VQ_SIZE);

    memset(g_desc, 0, sizeof(g_desc));
    memset(&g_avail, 0, sizeof(g_avail));
    memset(&g_used, 0, sizeof(g_used));
    memset(g_events, 0, sizeof(g_events));

    uint64_t desc_addr  = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_desc));
    uint64_t avail_addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_avail));
    uint64_t used_addr  = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_used));

    w32(g_base, REG_QUEUE_DESC_LOW,  static_cast<uint32_t>(desc_addr));
    w32(g_base, REG_QUEUE_DESC_HIGH, static_cast<uint32_t>(desc_addr >> 32));
    w32(g_base, REG_QUEUE_DRV_LOW,   static_cast<uint32_t>(avail_addr));
    w32(g_base, REG_QUEUE_DRV_HIGH,  static_cast<uint32_t>(avail_addr >> 32));
    w32(g_base, REG_QUEUE_DEV_LOW,   static_cast<uint32_t>(used_addr));
    w32(g_base, REG_QUEUE_DEV_HIGH,  static_cast<uint32_t>(used_addr >> 32));

    for (uint32_t i = 0; i < VQ_SIZE; ++i) {
        g_desc[i].addr  = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_events[i]));
        g_desc[i].len   = sizeof(VirtioInputEvent);
        g_desc[i].flags = VIRTQ_DESC_F_WRITE;
        g_desc[i].next  = 0;
        g_avail.ring[i] = static_cast<uint16_t>(i);
    }

    g_last_used_idx = 0;
    g_avail_idx = static_cast<uint16_t>(VQ_SIZE);
    hal::memory_barrier();
    g_avail.idx = g_avail_idx;
    hal::memory_barrier();

    w32(g_base, REG_QUEUE_READY, 1);
    status |= 4U; // DRIVER_OK
    w32(g_base, REG_STATUS, status);
    hal::memory_barrier();
    w32(g_base, REG_QUEUE_NOTIFY, 0);

    g_ready = true;
    hal::uart_puts("VIRTIO-KBD OK @ ");
    hal::uart_put_hex(g_base);
    hal::uart_puts("\n");
    return true;
}

void virtio_kbd_poll(bool *key_down, bool *key_pressed) {
    if (!g_ready) return;
    hal::memory_barrier();
    bool recycled = false;
    volatile uint16_t *used_idx_ptr = &g_used.idx;

    while (g_last_used_idx != *used_idx_ptr) {
        hal::memory_barrier();
        uint16_t slot = static_cast<uint16_t>(g_last_used_idx & (VQ_SIZE - 1U));
        uint32_t id = g_used.ring[slot].id;
        if (id < VQ_SIZE) {
            VirtioInputEvent ev = g_events[id];
            if (ev.type == EV_KEY) {
                hal::Key k = map_evdev(ev.code);
                if (k != hal::Key::None) {
                    size_t idx = static_cast<size_t>(k);
                    if (ev.value == 1U) {
                        if (!key_down[idx]) key_pressed[idx] = true;
                        key_down[idx] = true;
                    } else if (ev.value == 0U) {
                        key_down[idx] = false;
                    } else if (ev.value == 2U) {
                        key_down[idx] = true;
                    }
                }
            }
            g_avail.ring[g_avail_idx & (VQ_SIZE - 1U)] = static_cast<uint16_t>(id);
            ++g_avail_idx;
            recycled = true;
        }
        ++g_last_used_idx;
    }

    if (recycled) {
        hal::memory_barrier();
        g_avail.idx = g_avail_idx;
        hal::memory_barrier();
        w32(g_base, REG_QUEUE_NOTIFY, 0);
    }

    uint32_t isr = r32(g_base, REG_INT_STATUS);
    if (isr != 0U) {
        w32(g_base, REG_INT_ACK, isr);
    }
}

} // namespace drv

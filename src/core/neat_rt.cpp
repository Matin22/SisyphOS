#include "neat_rt.hpp"
#ifndef SISYPHOS_HEADLESS_TRAINER
#include "gfx.hpp"
#endif

namespace neat {

namespace {

constexpr uint32_t BIAS_IDX = NUM_INPUTS;

float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

bool Runtime::load(const uint8_t *blob, size_t len) {
    loaded = false;
    if (blob == nullptr || len < sizeof(BlobHeader)) return false;

    /* memcpy into aligned members: the blob itself may be unaligned (strict-align) */
    memcpy(&hdr, blob, sizeof(BlobHeader));
    if (hdr.magic != MAGIC) return false;
    if (hdr.num_inputs != NUM_INPUTS || hdr.num_outputs != NUM_OUTPUTS) return false;
    if (hdr.num_nodes < NUM_INPUTS + 1 + NUM_OUTPUTS || hdr.num_nodes > MAX_NODES) return false;
    if (hdr.num_conns > MAX_CONNS) return false;

    size_t node_bytes = static_cast<size_t>(hdr.num_nodes) * sizeof(BlobNode);
    size_t conn_bytes = static_cast<size_t>(hdr.num_conns) * sizeof(BlobConn);
    if (len != sizeof(BlobHeader) + node_bytes + conn_bytes) return false;

    memcpy(nodes, blob + sizeof(BlobHeader), node_bytes);
    memcpy(conns, blob + sizeof(BlobHeader) + node_bytes, conn_bytes);

    if (nodes[BIAS_IDX].kind != NODE_BIAS) return false;

    uint16_t prev_out = 0;
    for (uint32_t i = 0; i < hdr.num_conns; ++i) {
        const BlobConn &c = conns[i];
        if (c.in_idx >= c.out_idx || c.out_idx >= hdr.num_nodes) return false;
        /* evaluate() walks conns with a single cursor, so order is mandatory */
        if (c.out_idx < prev_out) return false;
        prev_out = c.out_idx;
    }

    for (uint32_t i = 0; i < MAX_NODES; ++i) activations[i] = 0.0f;
    loaded = true;
    return true;
}

void Runtime::evaluate(const float inputs[NUM_INPUTS], float outputs[NUM_OUTPUTS]) {
    if (!loaded) {
        for (uint32_t i = 0; i < NUM_OUTPUTS; ++i) outputs[i] = 0.0f;
        return;
    }

    for (uint32_t i = 0; i < NUM_INPUTS; ++i) activations[i] = inputs[i];
    activations[BIAS_IDX] = 1.0f;
    for (uint32_t n = BIAS_IDX + 1; n < hdr.num_nodes; ++n) activations[n] = 0.0f;

    uint32_t c = 0;
    for (uint32_t n = BIAS_IDX + 1; n < hdr.num_nodes; ++n) {
        while (c < hdr.num_conns && conns[c].out_idx < n) ++c;
        float sum = 0.0f;
        while (c < hdr.num_conns && conns[c].out_idx == n) {
            sum += conns[c].weight * activations[conns[c].in_idx];
            ++c;
        }
        activations[n] = fast_tanh(sum);
    }

    for (uint32_t i = 0; i < NUM_OUTPUTS; ++i) {
        outputs[i] = activations[hdr.num_nodes - NUM_OUTPUTS + i];
    }
}

void Runtime::evaluate_car(const float sensors[7], float speed, float slip_deg,
                           float &out_steer, float &out_throttle, bool &out_handbrake) {
    float in[NUM_INPUTS];
    for (int i = 0; i < 7; ++i) in[i] = sensors[i];
    in[7] = clampf(speed / 280.0f, 0.0f, 1.0f);
    in[8] = clampf(slip_deg / 90.0f, -1.0f, 1.0f);

    float out[NUM_OUTPUTS];
    evaluate(in, out);

    out_steer     = clampf(out[0], -1.0f, 1.0f);
    out_throttle  = clampf(out[1], -1.0f, 1.0f);
    out_handbrake = out[2] > 0.35f;
}

#ifndef SISYPHOS_HEADLESS_TRAINER

namespace {

char *put_str(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return p;
}

char *put_uint(char *p, uint32_t v) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + v % 10U);
        v /= 10U;
    } while (v != 0U);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

} // namespace

void Runtime::draw_brain(int x, int y, int w, int h) const {
    gfx::fill_rect(x, y, w, h, gfx::COL_HUD_BG);
    gfx::rect(x, y, w, h, gfx::COL_HUD_BORDER);

    if (!loaded) {
        gfx::draw_str(x + 8, y + 5, "NEAT NO BRAIN", gfx::COL_DIM);
        return;
    }

    char buf[48];
    char *p = put_str(buf, "NEAT G");
    p = put_uint(p, hdr.generation);
    p = put_str(p, "  ");
    p = put_uint(p, hdr.num_nodes);
    p = put_str(p, "x");
    p = put_uint(p, hdr.num_conns);
    *p = '\0';
    gfx::draw_str(x + 8, y + 5, buf, gfx::COL_BRIGHT);
    gfx::line(x + 1, y + 16, x + w - 2, y + 16, gfx::COL_HUD_BORDER);

    /* Column layout by layer; reserve left/right margins for input & output labels */
    const int left = x + 32;
    const int span = w - 32 - 38;
    const int top  = y + 19;
    const int area = h - 22;

    int max_layer = 1;
    for (uint32_t i = 0; i < hdr.num_nodes; ++i) {
        if (nodes[i].layer > max_layer) max_layer = nodes[i].layer;
    }

    uint8_t total[256];
    uint8_t seen[256];
    for (int i = 0; i < 256; ++i) total[i] = seen[i] = 0;
    for (uint32_t i = 0; i < hdr.num_nodes; ++i) ++total[nodes[i].layer];

    int px[MAX_NODES];
    int py[MAX_NODES];
    for (uint32_t i = 0; i < hdr.num_nodes; ++i) {
        const int layer = nodes[i].layer;
        const int slot  = seen[layer]++;
        px[i] = left + span * layer / max_layer;
        py[i] = top + (2 * slot + 1) * area / (2 * total[layer]);
    }

    /* Two passes so strong glowing pathways draw cleanly over dim ones */
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t i = 0; i < hdr.num_conns; ++i) {
            const BlobConn &c = conns[i];
            const float s = c.weight * activations[c.in_idx];
            uint32_t color = gfx::COL_DIM;
            if (s > 0.25f) color = gfx::COL_PRIMARY;
            else if (s < -0.5f) color = gfx::COL_HOT;
            const bool strong = (color != gfx::COL_DIM);
            if (strong != (pass == 1)) continue;
            if (strong) {
                gfx::line_glow(px[c.in_idx], py[c.in_idx], px[c.out_idx], py[c.out_idx],
                               color, gfx::COL_GLOW);
            } else {
                gfx::line(px[c.in_idx], py[c.in_idx], px[c.out_idx], py[c.out_idx], color);
            }
        }
    }

    for (uint32_t i = 0; i < hdr.num_nodes; ++i) {
        float a = activations[i];
        if (a < 0.0f) a = -a;
        const int r = a > 0.50f ? 4 : (a > 0.20f ? 3 : 2);
        const uint32_t color = a > 0.75f ? gfx::COL_HOT
                             : (a > 0.15f ? gfx::COL_BRIGHT : gfx::COL_DIM);
        gfx::fill_circle(px[i], py[i], r, color);
    }

    static constexpr const char *IN_LABELS[NUM_INPUTS + 1] = {
        "L0", "L1", "L2", "L3", "L4", "L5", "L6", "SP", "SL", "BI"
    };
    for (uint32_t i = 0; i < NUM_INPUTS + 1; ++i) {
        float a = activations[i];
        if (a < 0.0f) a = -a;
        gfx::draw_str(x + 6, py[i] - 4, IN_LABELS[i],
                      a > 0.50f ? gfx::COL_BRIGHT : gfx::COL_DIM);
    }

    static constexpr const char *OUT_LABELS[NUM_OUTPUTS] = { "STR", "THR", "DRF" };
    for (uint32_t i = 0; i < NUM_OUTPUTS; ++i) {
        const uint32_t n = hdr.num_nodes - NUM_OUTPUTS + i;
        float a = activations[n];
        if (a < 0.0f) a = -a;
        const bool active = (i == 2) ? (activations[n] > 0.35f) : (a > 0.35f);
        gfx::draw_str(px[n] + 9, py[n] - 4, OUT_LABELS[i],
                      active ? gfx::COL_HOT : gfx::COL_BRIGHT);
    }
}

#endif // SISYPHOS_HEADLESS_TRAINER

} // namespace neat

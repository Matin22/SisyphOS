#pragma once
#include "types.hpp"

namespace neat {

inline constexpr uint32_t MAGIC       = 0x5441454EU; // "NEAT"
inline constexpr uint32_t MAX_NODES   = 64;
inline constexpr uint32_t MAX_CONNS   = 256;
inline constexpr uint16_t NUM_INPUTS  = 9; // 7 lidar [0..1] + speed/280 [0..1] + slip/90 [-1..1]
inline constexpr uint16_t NUM_OUTPUTS = 3; // steer [-1..1], throttle [-1..1], handbrake (>0.35)

inline constexpr uint8_t NODE_INPUT  = 0;
inline constexpr uint8_t NODE_BIAS   = 1;
inline constexpr uint8_t NODE_HIDDEN = 2;
inline constexpr uint8_t NODE_OUTPUT = 3;

/* Binary layout: BlobHeader | BlobNode[num_nodes] | BlobConn[num_conns], little-endian.
   Nodes: 0..8 inputs, 9 bias, 10.. hidden (topological), last 3 outputs.
   Conns: enabled only, sorted by out_idx ascending, in_idx < out_idx. */
struct BlobHeader {
    uint32_t magic;
    uint16_t num_inputs;
    uint16_t num_outputs;
    uint16_t num_nodes;
    uint16_t num_conns;
    uint32_t generation;
    float    fitness;
};

struct BlobNode {
    uint8_t  kind;
    uint8_t  layer; // 0 = input/bias, max layer = output
    uint16_t id;
};

struct BlobConn {
    uint16_t in_idx;
    uint16_t out_idx;
    float    weight;
};

static_assert(sizeof(BlobHeader) == 20, "BlobHeader layout");
static_assert(sizeof(BlobNode) == 4, "BlobNode layout");
static_assert(sizeof(BlobConn) == 8, "BlobConn layout");

inline float fast_tanh(float x) {
    if (x < -3.0f) x = -3.0f;
    if (x > 3.0f) x = 3.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

struct Runtime {
    BlobHeader hdr{};
    BlobNode   nodes[MAX_NODES]{};
    BlobConn   conns[MAX_CONNS]{};
    float      activations[MAX_NODES]{};
    bool       loaded = false;

    bool load(const uint8_t *blob, size_t len);
    void evaluate(const float inputs[NUM_INPUTS], float outputs[NUM_OUTPUTS]);
    void evaluate_car(const float sensors[7], float speed, float slip_deg,
                      float &out_steer, float &out_throttle, bool &out_handbrake);
#ifndef SISYPHOS_HEADLESS_TRAINER
    void draw_brain(int x, int y, int w, int h) const;
#endif
};

} // namespace neat

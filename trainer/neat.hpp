// NEAT: NeuroEvolution of Augmenting Topologies (Stanley & Miikkulainen, 2002).
//
// Three ideas make it work:
//   1. Historical markings  - every structural gene gets an "innovation number", so two
//                             different topologies can be lined up gene by gene.
//   2. Speciation           - new structure competes within its own niche first, giving it
//                             time to tune its weights before facing the whole population.
//   3. Complexification     - start minimal and grow only the structure that pays off.
#pragma once

#include "car.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

// Nested namespace: keeps trainer symbols apart from the freestanding runtime's `neat::`.
namespace neat::train {

inline constexpr uint32_t MAX_NODES   = 64;
inline constexpr uint32_t MAX_CONNS   = 256;
inline constexpr uint16_t NUM_INPUTS  = 9; // 7 lidar [0..1] + speed/280 [0..1] + slip/90 [-1..1]
inline constexpr uint16_t NUM_OUTPUTS = 3; // steer, throttle, handbrake (> HANDBRAKE_ON)

inline constexpr uint8_t NODE_INPUT  = 0;
inline constexpr uint8_t NODE_BIAS   = 1;
inline constexpr uint8_t NODE_HIDDEN = 2;
inline constexpr uint8_t NODE_OUTPUT = 3;

inline constexpr uint16_t BIAS_ID        = NUM_INPUTS;
inline constexpr uint16_t FIRST_OUTPUT   = BIAS_ID + 1;
inline constexpr uint16_t FIRST_HIDDEN   = FIRST_OUTPUT + NUM_OUTPUTS; // as a node *id*
inline constexpr float    HANDBRAKE_ON   = 0.35f;

// Rational approximation of tanh; identical in the trainer and the runtime.
inline float fast_tanh(float x) {
    if (x > 3.0f) x = 3.0f;
    if (x < -3.0f) x = -3.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

// ---------------------------------------------------------------- genotype

struct NodeGene {
    uint16_t id;
    uint8_t  kind;
};

struct ConnGene {
    uint16_t in_id;
    uint16_t out_id;
    float    weight;
    uint32_t innov;
    bool     enabled;
};

struct Genome {
    std::vector<NodeGene> nodes;
    std::vector<ConnGene> conns; // always sorted by innov
    float fitness          = 0.0f;
    float adjusted_fitness = 0.0f;
};

struct NeatConfig {
    int pop_size = 160;

    // Compatibility distance: c1*excess/N + c2*disjoint/N + c3*mean_weight_diff.
    float c1 = 1.0f;
    float c2 = 1.0f;
    float c3 = 0.4f;
    float compat_threshold = 3.0f;
    int   target_species   = 10;
    float compat_step      = 0.15f;

    // Selection.
    int   stagnation_limit = 20;
    int   elitism          = 1;
    float survival_frac    = 0.25f;

    // Variation.
    float p_weight_mut   = 0.80f; // per genome
    float p_weight_reset = 0.10f; // per weight, otherwise perturb
    float p_add_conn     = 0.08f;
    float p_add_node     = 0.04f;
    float p_crossover    = 0.75f;
    float p_interspecies = 0.01f;

    uint32_t max_nodes = MAX_NODES;
    uint32_t max_conns = MAX_CONNS;
};

// Hands out historical markings. The same mutation arising twice in one generation
// receives the same numbers, so identical innovations stay aligned.
struct InnovationTracker {
    std::unordered_map<uint32_t, uint32_t> conn_innovs; // (in_id, out_id) -> innov
    std::unordered_map<uint32_t, uint16_t> split_nodes; // split conn innov -> new node id
    uint16_t next_node_id = FIRST_HIDDEN;
    uint32_t next_innov   = 0;

    void     new_generation();
    uint32_t innovation(uint16_t in_id, uint16_t out_id);
};

// ---------------------------------------------------------------- phenotype

struct NetNode {
    uint8_t  kind;
    uint8_t  layer;
    uint16_t id;
};

struct NetConn {
    uint16_t in_idx;
    uint16_t out_idx;
    float    weight;
};

// Topologically sorted network, laid out exactly like the champion blob:
// nodes are [inputs | bias | hidden | outputs], connections are sorted by out_idx.
struct CompiledNet {
    uint16_t num_nodes = 0;
    uint16_t num_conns = 0;
    std::array<NetNode, MAX_NODES> nodes{};
    std::array<NetConn, MAX_CONNS> conns{};

    void     evaluate(const float (&in)[NUM_INPUTS], float (&out)[NUM_OUTPUTS]) const;
    CarInput evaluate_car(const Car &car) const;
};

bool compile_genome(const Genome &g, CompiledNet &out);
bool save_blob(const Genome &g, uint32_t gen, float fitness, const char *path);
bool load_blob(const char *path, CompiledNet &out); // rejects anything off-contract

// ---------------------------------------------------------------- evolution

struct Species {
    Genome              representative; // genomes are compared against this one
    std::vector<size_t> members;        // indices into the population
    float               best_fitness = 0.0f;
    int                 stagnation   = 0;
    int                 spawn_count  = 0;
};

class Population {
public:
    explicit Population(const NeatConfig &config);

    void init(std::mt19937 &rng);
    void evolve(std::mt19937 &rng); // requires `fitness` to be set on every genome

    std::vector<Genome>       &genomes() { return genomes_; }
    const Genome              &best() const;
    size_t                     species_count() const { return species_.size(); }
    float                      compat_threshold() const { return threshold_; }

private:
    float  distance(const Genome &a, const Genome &b) const;
    void   speciate(std::mt19937 &rng);
    void   share_fitness();
    void   drop_stagnant();
    void   allocate_offspring();
    Genome crossover(const Genome &a, const Genome &b, std::mt19937 &rng) const;
    void   mutate(Genome &g, std::mt19937 &rng);
    void   mutate_weights(Genome &g, std::mt19937 &rng) const;
    void   mutate_add_connection(Genome &g, std::mt19937 &rng);
    void   mutate_add_node(Genome &g, std::mt19937 &rng);

    NeatConfig           config_;
    InnovationTracker    tracker_;
    std::vector<Genome>  genomes_;
    std::vector<Species> species_;
    float                threshold_;
};

} // namespace neat::train

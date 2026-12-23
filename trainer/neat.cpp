#include "neat.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace neat::train {
namespace {

// ---------------------------------------------------------------- blob format

constexpr uint32_t MAGIC = 0x5441454EU; // "NEAT"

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
    uint8_t  layer;
    uint16_t id;
};
struct BlobConn {
    uint16_t in_idx;
    uint16_t out_idx;
    float    weight;
};
static_assert(sizeof(BlobHeader) == 20);
static_assert(sizeof(BlobNode) == 4);
static_assert(sizeof(BlobConn) == 8);
static_assert(std::endian::native == std::endian::little, "the blob is little-endian");

// ---------------------------------------------------------------- helpers

constexpr float WEIGHT_LIMIT  = 8.0f;
constexpr float MIN_THRESHOLD = 0.3f;

float uniform(std::mt19937 &rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}
bool chance(std::mt19937 &rng, float p) { return uniform(rng, 0.0f, 1.0f) < p; }
size_t pick(std::mt19937 &rng, size_t n) {
    return std::uniform_int_distribution<size_t>(0, n - 1)(rng);
}

uint32_t edge_key(uint16_t in_id, uint16_t out_id) {
    return (static_cast<uint32_t>(in_id) << 16) | out_id;
}

void insert_by_innov(Genome &g, const ConnGene &gene) {
    auto at = std::lower_bound(g.conns.begin(), g.conns.end(), gene.innov,
                               [](const ConnGene &c, uint32_t innov) { return c.innov < innov; });
    g.conns.insert(at, gene);
}

bool has_node(const Genome &g, uint16_t id) {
    return std::any_of(g.nodes.begin(), g.nodes.end(), [id](const NodeGene &n) { return n.id == id; });
}

// Depth-first search over *all* genes, disabled ones included, so that re-enabling
// a gene later can never close a loop.
bool reaches(const Genome &g, uint16_t from, uint16_t target) {
    std::vector<uint16_t> stack{from};
    std::vector<uint16_t> seen;
    while (!stack.empty()) {
        const uint16_t id = stack.back();
        stack.pop_back();
        if (id == target) return true;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        for (const ConnGene &c : g.conns) {
            if (c.in_id == id) stack.push_back(c.out_id);
        }
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------- innovations

void InnovationTracker::new_generation() {
    conn_innovs.clear();
    split_nodes.clear();
}

uint32_t InnovationTracker::innovation(uint16_t in_id, uint16_t out_id) {
    auto [it, fresh] = conn_innovs.try_emplace(edge_key(in_id, out_id), next_innov);
    if (fresh) ++next_innov;
    return it->second;
}

// ---------------------------------------------------------------- phenotype

void CompiledNet::evaluate(const float (&in)[NUM_INPUTS], float (&out)[NUM_OUTPUTS]) const {
    float value[MAX_NODES] = {};
    std::copy(in, in + NUM_INPUTS, value);
    value[BIAS_ID] = 1.0f;

    // Nodes are in topological order and connections are sorted by target,
    // so a single forward sweep with one cursor evaluates the whole DAG.
    uint16_t c = 0;
    for (uint16_t n = BIAS_ID + 1; n < num_nodes; ++n) {
        float sum = 0.0f;
        for (; c < num_conns && conns[c].out_idx == n; ++c) {
            sum += conns[c].weight * value[conns[c].in_idx];
        }
        value[n] = fast_tanh(sum);
    }
    std::copy(value + num_nodes - NUM_OUTPUTS, value + num_nodes, out);
}

CarInput CompiledNet::evaluate_car(const Car &car) const {
    float in[NUM_INPUTS];
    float out[NUM_OUTPUTS];
    std::copy(car.sensors, car.sensors + CAR_NUM_SENSORS, in);
    in[CAR_NUM_SENSORS]     = std::clamp(car.speed / 280.0f, 0.0f, 1.0f);
    in[CAR_NUM_SENSORS + 1] = std::clamp(car.slip_deg / 90.0f, -1.0f, 1.0f);
    evaluate(in, out);
    return CarInput{.throttle = out[1], .steer = out[0], .handbrake = out[2] > HANDBRAKE_ON};
}

bool compile_genome(const Genome &g, CompiledNet &out) {
    std::vector<uint16_t> hidden;
    for (const NodeGene &n : g.nodes) {
        if (n.kind == NODE_HIDDEN) hidden.push_back(n.id);
    }
    const size_t total = FIRST_OUTPUT + hidden.size() + NUM_OUTPUTS;
    if (total > MAX_NODES) return false;

    // Kahn's algorithm on the hidden subgraph: a node is emitted once all of its
    // hidden predecessors have been. Inputs and bias precede it by construction.
    std::unordered_map<uint16_t, int> pending;
    for (uint16_t id : hidden) pending[id] = 0;
    for (const ConnGene &c : g.conns) {
        if (c.enabled && pending.count(c.in_id) && pending.count(c.out_id)) ++pending[c.out_id];
    }
    std::vector<uint16_t> order;
    for (uint16_t id : hidden) {
        if (pending[id] == 0) order.push_back(id);
    }
    for (size_t head = 0; head < order.size(); ++head) {
        for (const ConnGene &c : g.conns) {
            if (!c.enabled || c.in_id != order[head] || !pending.count(c.out_id)) continue;
            if (--pending[c.out_id] == 0) order.push_back(c.out_id);
        }
    }
    if (order.size() != hidden.size()) return false; // cycle

    std::unordered_map<uint16_t, uint16_t> index; // node id -> position
    uint16_t next = 0;
    auto place = [&](uint16_t id, uint8_t kind) {
        out.nodes[next] = {kind, 0, id};
        index[id]       = next++;
    };
    for (uint16_t id = 0; id < NUM_INPUTS; ++id) place(id, NODE_INPUT);
    place(BIAS_ID, NODE_BIAS);
    for (uint16_t id : order) place(id, NODE_HIDDEN);
    for (uint16_t k = 0; k < NUM_OUTPUTS; ++k) place(FIRST_OUTPUT + k, NODE_OUTPUT);
    out.num_nodes = next;

    uint16_t count = 0;
    for (const ConnGene &c : g.conns) {
        if (!c.enabled) continue;
        const auto in = index.find(c.in_id);
        const auto to = index.find(c.out_id);
        if (count == MAX_CONNS || in == index.end() || to == index.end()) return false;
        if (in->second >= to->second) return false;
        out.conns[count++] = {in->second, to->second, c.weight};
    }
    out.num_conns = count;
    std::sort(out.conns.begin(), out.conns.begin() + count, [](const NetConn &a, const NetConn &b) {
        return a.out_idx != b.out_idx ? a.out_idx < b.out_idx : a.in_idx < b.in_idx;
    });

    // Layer = longest path from the inputs; all outputs share the final layer.
    uint8_t deepest = 0;
    uint16_t c = 0;
    const uint16_t first_output = out.num_nodes - NUM_OUTPUTS;
    for (uint16_t n = BIAS_ID + 1; n < first_output; ++n) {
        while (c < count && out.conns[c].out_idx < n) ++c;
        uint8_t layer = 1;
        for (uint16_t k = c; k < count && out.conns[k].out_idx == n; ++k) {
            layer = std::max<uint8_t>(layer, out.nodes[out.conns[k].in_idx].layer + 1);
        }
        out.nodes[n].layer = layer;
        deepest            = std::max(deepest, layer);
    }
    for (uint16_t n = first_output; n < out.num_nodes; ++n) out.nodes[n].layer = deepest + 1;
    return true;
}

bool save_blob(const Genome &g, uint32_t gen, float fitness, const char *path) {
    CompiledNet net;
    if (!compile_genome(g, net)) return false;

    const std::filesystem::path file(path);
    if (file.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        if (ec) return false;
    }
    std::ofstream os(file, std::ios::binary | std::ios::trunc);
    auto put = [&os](const auto &pod) {
        os.write(reinterpret_cast<const char *>(&pod), sizeof(pod));
    };

    put(BlobHeader{MAGIC, NUM_INPUTS, NUM_OUTPUTS, net.num_nodes, net.num_conns, gen, fitness});
    for (uint16_t i = 0; i < net.num_nodes; ++i) {
        put(BlobNode{net.nodes[i].kind, net.nodes[i].layer, net.nodes[i].id});
    }
    for (uint16_t i = 0; i < net.num_conns; ++i) {
        put(BlobConn{net.conns[i].in_idx, net.conns[i].out_idx, net.conns[i].weight});
    }
    os.close();
    return !os.fail();
}

bool load_blob(const char *path, CompiledNet &out) {
    std::ifstream is(path, std::ios::binary);
    auto get = [&is](auto &pod) {
        return static_cast<bool>(is.read(reinterpret_cast<char *>(&pod), sizeof(pod)));
    };

    BlobHeader h{};
    if (!get(h) || h.magic != MAGIC || h.num_inputs != NUM_INPUTS || h.num_outputs != NUM_OUTPUTS ||
        h.num_nodes < FIRST_OUTPUT + NUM_OUTPUTS || h.num_nodes > MAX_NODES || h.num_conns > MAX_CONNS) {
        return false;
    }
    for (uint16_t i = 0; i < h.num_nodes; ++i) {
        BlobNode n{};
        const uint8_t kind = i < NUM_INPUTS                  ? NODE_INPUT
                             : i == BIAS_ID                  ? NODE_BIAS
                             : i < h.num_nodes - NUM_OUTPUTS ? NODE_HIDDEN
                                                             : NODE_OUTPUT;
        if (!get(n) || n.kind != kind) return false;
        out.nodes[i] = {n.kind, n.layer, n.id};
    }
    uint16_t last_out = BIAS_ID + 1;
    for (uint16_t i = 0; i < h.num_conns; ++i) {
        BlobConn c{};
        if (!get(c) || c.out_idx >= h.num_nodes || c.in_idx >= c.out_idx || c.out_idx < last_out ||
            !std::isfinite(c.weight)) {
            return false;
        }
        last_out     = c.out_idx;
        out.conns[i] = {c.in_idx, c.out_idx, c.weight};
    }
    out.num_nodes = h.num_nodes;
    out.num_conns = h.num_conns;
    return is.peek() == std::ifstream::traits_type::eof();
}

// ---------------------------------------------------------------- population

Population::Population(const NeatConfig &config)
    : config_(config), threshold_(config.compat_threshold) {
    config_.max_nodes = std::min(config_.max_nodes, MAX_NODES);
    config_.max_conns = std::min(config_.max_conns, MAX_CONNS);
}

// Start minimal (Stanley & Miikkulainen, sec. 3.4): no hidden nodes, inputs wired
// straight to outputs. Each genome enables a random 70-100% of those wires.
void Population::init(std::mt19937 &rng) {
    species_.clear();
    threshold_ = config_.compat_threshold;
    tracker_   = InnovationTracker{};
    genomes_.assign(static_cast<size_t>(config_.pop_size), Genome{});

    for (Genome &g : genomes_) {
        for (uint16_t id = 0; id < NUM_INPUTS; ++id) g.nodes.push_back({id, NODE_INPUT});
        g.nodes.push_back({BIAS_ID, NODE_BIAS});
        for (uint16_t k = 0; k < NUM_OUTPUTS; ++k) {
            g.nodes.push_back({static_cast<uint16_t>(FIRST_OUTPUT + k), NODE_OUTPUT});
        }
        const float density = uniform(rng, 0.7f, 1.0f);
        for (uint16_t in = 0; in <= BIAS_ID; ++in) {
            for (uint16_t k = 0; k < NUM_OUTPUTS; ++k) {
                const uint16_t to = FIRST_OUTPUT + k;
                g.conns.push_back({in, to, uniform(rng, -2.0f, 2.0f), tracker_.innovation(in, to),
                                   chance(rng, density)});
            }
        }
    }
}

const Genome &Population::best() const {
    return *std::max_element(genomes_.begin(), genomes_.end(),
                             [](const Genome &a, const Genome &b) { return a.fitness < b.fitness; });
}

// Eq. 1 of the paper. Both gene lists are sorted by innovation number, so a merge
// walk classifies every gene as matching, disjoint (inside the other genome's
// range) or excess (beyond it).
float Population::distance(const Genome &a, const Genome &b) const {
    size_t i = 0, j = 0;
    int matching = 0, disjoint = 0;
    float weight_diff = 0.0f;
    while (i < a.conns.size() && j < b.conns.size()) {
        const ConnGene &x = a.conns[i];
        const ConnGene &y = b.conns[j];
        if (x.innov == y.innov) {
            weight_diff += std::fabs(x.weight - y.weight);
            ++matching, ++i, ++j;
        } else {
            ++disjoint;
            x.innov < y.innov ? ++i : ++j;
        }
    }
    const int excess = static_cast<int>((a.conns.size() - i) + (b.conns.size() - j));

    const size_t longest = std::max(a.conns.size(), b.conns.size());
    const float  n       = longest < 20 ? 1.0f : static_cast<float>(longest);
    const float  w_bar   = matching ? weight_diff / static_cast<float>(matching) : 0.0f;
    return (config_.c1 * static_cast<float>(excess) + config_.c2 * static_cast<float>(disjoint)) / n +
           config_.c3 * w_bar;
}

// Each genome joins the first species whose representative is close enough.
// The threshold then drifts to hold the number of species near the target.
void Population::speciate(std::mt19937 &rng) {
    for (Species &s : species_) s.members.clear();

    for (size_t i = 0; i < genomes_.size(); ++i) {
        auto home = std::find_if(species_.begin(), species_.end(), [&](const Species &s) {
            return distance(genomes_[i], s.representative) < threshold_;
        });
        if (home == species_.end()) {
            species_.push_back({});
            home = std::prev(species_.end());
            home->representative = genomes_[i];
        }
        home->members.push_back(i);
    }
    std::erase_if(species_, [](const Species &s) { return s.members.empty(); });
    for (Species &s : species_) {
        s.representative = genomes_[s.members[pick(rng, s.members.size())]];
    }

    const int count = static_cast<int>(species_.size());
    if (count > config_.target_species) threshold_ += config_.compat_step;
    if (count < config_.target_species) threshold_ -= config_.compat_step;
    threshold_ = std::max(threshold_, MIN_THRESHOLD);
}

// Explicit fitness sharing (sec. 3.3): dividing by species size stops any one niche
// from taking over. Members are also ranked best-first for selection.
void Population::share_fitness() {
    for (Species &s : species_) {
        std::stable_sort(s.members.begin(), s.members.end(), [this](size_t a, size_t b) {
            return genomes_[a].fitness > genomes_[b].fitness;
        });
        for (size_t m : s.members) {
            genomes_[m].adjusted_fitness = genomes_[m].fitness / static_cast<float>(s.members.size());
        }
        const float top = genomes_[s.members.front()].fitness;
        if (top > s.best_fitness) {
            s.best_fitness = top;
            s.stagnation   = 0;
        } else {
            ++s.stagnation;
        }
    }
}

// Niches that stop improving lose the right to reproduce. The two strongest are
// always kept so the search cannot wipe itself out.
void Population::drop_stagnant() {
    std::stable_sort(species_.begin(), species_.end(), [this](const Species &a, const Species &b) {
        return genomes_[a.members.front()].fitness > genomes_[b.members.front()].fitness;
    });
    for (size_t i = species_.size(); i-- > 2;) {
        if (species_[i].stagnation > config_.stagnation_limit) {
            species_.erase(species_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

// Offspring are proportional to a species' summed adjusted fitness. Expects
// species_ ordered strongest first: that one is guaranteed a slot (and its elite),
// and receives the rounding remainder.
void Population::allocate_offspring() {
    std::vector<float> share(species_.size(), 0.0f);
    float total = 0.0f;
    for (size_t i = 0; i < species_.size(); ++i) {
        for (size_t m : species_[i].members) share[i] += genomes_[m].adjusted_fitness;
        total += share[i];
    }

    int left = config_.pop_size;
    for (size_t i = 0; i < species_.size(); ++i) {
        const float frac = total > 0.0f ? share[i] / total : 1.0f / static_cast<float>(species_.size());
        int n = static_cast<int>(frac * static_cast<float>(config_.pop_size));
        if (i == 0) n = std::max(n, 1);
        n = std::min(n, left);
        species_[i].spawn_count = n;
        left -= n;
    }
    species_.front().spawn_count += left;
}

// Matching genes are inherited 50/50; disjoint and excess genes come from the
// fitter parent. The child therefore has the fitter parent's topology (still a DAG).
Genome Population::crossover(const Genome &a, const Genome &b, std::mt19937 &rng) const {
    const Genome &fit   = a.fitness >= b.fitness ? a : b;
    const Genome &other = a.fitness >= b.fitness ? b : a;

    Genome child = fit;
    size_t j = 0;
    for (ConnGene &gene : child.conns) {
        while (j < other.conns.size() && other.conns[j].innov < gene.innov) ++j;
        if (j == other.conns.size() || other.conns[j].innov != gene.innov) continue;

        const bool off_in_either = !gene.enabled || !other.conns[j].enabled;
        if (chance(rng, 0.5f)) gene.weight = other.conns[j].weight;
        gene.enabled = off_in_either ? !chance(rng, 0.75f) : true;
    }
    return child;
}

void Population::mutate(Genome &g, std::mt19937 &rng) {
    if (chance(rng, config_.p_weight_mut)) mutate_weights(g, rng);
    if (chance(rng, config_.p_add_conn)) mutate_add_connection(g, rng);
    if (chance(rng, config_.p_add_node)) mutate_add_node(g, rng);
}

// Mostly small Gaussian nudges (local search), occasionally a fresh value (escape).
void Population::mutate_weights(Genome &g, std::mt19937 &rng) const {
    std::normal_distribution<float> nudge(0.0f, 0.35f);
    for (ConnGene &c : g.conns) {
        c.weight = chance(rng, config_.p_weight_reset) ? uniform(rng, -2.0f, 2.0f)
                                                       : c.weight + nudge(rng);
        c.weight = std::clamp(c.weight, -WEIGHT_LIMIT, WEIGHT_LIMIT);
    }
}

// Wire two unconnected nodes, keeping the graph feed-forward.
void Population::mutate_add_connection(Genome &g, std::mt19937 &rng) {
    if (g.conns.size() >= config_.max_conns) return;

    for (int attempt = 0; attempt < 20; ++attempt) {
        const NodeGene &from = g.nodes[pick(rng, g.nodes.size())];
        const NodeGene &to   = g.nodes[pick(rng, g.nodes.size())];
        if (from.kind == NODE_OUTPUT || to.kind == NODE_INPUT || to.kind == NODE_BIAS) continue;

        const bool exists = std::any_of(g.conns.begin(), g.conns.end(), [&](const ConnGene &c) {
            return c.in_id == from.id && c.out_id == to.id;
        });
        if (exists || reaches(g, to.id, from.id)) continue;

        insert_by_innov(g, {from.id, to.id, uniform(rng, -2.0f, 2.0f),
                            tracker_.innovation(from.id, to.id), true});
        return;
    }
}

// Split a wire: in -> new (weight 1) -> out (old weight). This initially behaves
// almost like the original connection, so the new node is not punished at birth.
void Population::mutate_add_node(Genome &g, std::mt19937 &rng) {
    if (g.nodes.size() >= config_.max_nodes || g.conns.size() + 2 > config_.max_conns) return;

    std::vector<size_t> live;
    for (size_t i = 0; i < g.conns.size(); ++i) {
        if (g.conns[i].enabled) live.push_back(i);
    }
    if (live.empty()) return;

    ConnGene &split     = g.conns[live[pick(rng, live.size())]];
    split.enabled       = false;
    const ConnGene old  = split; // copy: inserting below invalidates `split`

    auto [it, fresh] = tracker_.split_nodes.try_emplace(old.innov, tracker_.next_node_id);
    uint16_t id      = it->second;
    if (fresh) {
        ++tracker_.next_node_id;
    } else if (has_node(g, id)) {
        id = tracker_.next_node_id++; // this genome already split this wire once
    }

    g.nodes.push_back({id, NODE_HIDDEN});
    insert_by_innov(g, {old.in_id, id, 1.0f, tracker_.innovation(old.in_id, id), true});
    insert_by_innov(g, {id, old.out_id, old.weight, tracker_.innovation(id, old.out_id), true});
}

void Population::evolve(std::mt19937 &rng) {
    tracker_.new_generation();
    speciate(rng);
    share_fitness();
    drop_stagnant();
    allocate_offspring();

    std::vector<Genome> next;
    next.reserve(genomes_.size());

    for (const Species &s : species_) {
        // Only the top fraction of each species may breed.
        const size_t size    = s.members.size();
        const auto   cut     = static_cast<size_t>(std::ceil(config_.survival_frac * static_cast<float>(size)));
        const size_t parents = std::clamp<size_t>(cut, std::min<size_t>(2, size), size);
        auto parent = [&](const Species &from, size_t limit) -> const Genome & {
            return genomes_[from.members[pick(rng, limit)]];
        };

        int remaining = s.spawn_count;
        for (size_t e = 0; e < size && e < static_cast<size_t>(config_.elitism) && remaining > 0; ++e) {
            next.push_back(genomes_[s.members[e]]); // champions survive unchanged
            --remaining;
        }
        for (; remaining > 0; --remaining) {
            const Genome &mum = parent(s, parents);
            Genome child      = mum;
            if (chance(rng, config_.p_crossover)) {
                if (chance(rng, config_.p_interspecies)) {
                    const Species &other = species_[pick(rng, species_.size())];
                    child = crossover(mum, parent(other, 1), rng);
                } else {
                    child = crossover(mum, parent(s, parents), rng);
                }
            }
            mutate(child, rng);
            child.fitness = child.adjusted_fitness = 0.0f;
            next.push_back(std::move(child));
        }
    }
    genomes_ = std::move(next);
}

} // namespace neat::train

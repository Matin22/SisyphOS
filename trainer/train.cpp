// Headless NEAT trainer: evolves a driver on all SisyphOS circuits using the very
// same car and track physics as the game.

#include "neat.hpp"
#include "track.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace neat::train;

constexpr int   EPISODE_STEPS = 1800; // 30 s
constexpr float DT            = 1.0f / 60.0f;
constexpr int   STALL_STEPS   = 120; // 2 s without progress ends a training run

using Tracks = std::array<Track, TRACK_COUNT>;

struct Run {
    int   segments   = 0;
    int   laps       = 0;
    int   wall_hits  = 0;
    float speed_sum  = 0.0f;
    float fwd_sum    = 0.0f;
    float max_slip   = 0.0f;
    int   drift_steps = 0; // drifting while advancing
    int   steps      = 0;
};

struct Evaluation {
    std::array<Run, TRACK_COUNT> runs;
};

// Drive one episode. Training stops at the first wall contact or a stall;
// verification always runs the full 30 s.
Run drive(const CompiledNet &net, const Track &track, bool early_stop) {
    Car car;
    car.reset(track, 0);

    Run run;
    int front = car.cur_seg; // furthest segment reached; never moves backwards
    int stalled = 0;
    for (int step = 0; step < EPISODE_STEPS; ++step) {
        const auto now_ms = static_cast<uint64_t>(step + 1) * 1000U / 60U;
        car.step(track, net.evaluate_car(car), DT, now_ms);

        const int  delta    = (car.cur_seg - front + TRACK_N_SAMPLES) % TRACK_N_SAMPLES;
        const bool advanced = delta > 0 && delta <= TRACK_N_SAMPLES / 2;
        if (advanced) {
            run.segments += delta;
            front = car.cur_seg;
        }
        stalled = advanced ? 0 : stalled + 1;

        ++run.steps;
        run.speed_sum += car.speed;
        run.fwd_sum += std::max(car.v_fwd, 0.0f);
        run.max_slip = std::max(run.max_slip, std::fabs(car.slip_deg));
        if (advanced && car.drifting) ++run.drift_steps;
        if (car.wall_hit) ++run.wall_hits;

        if (early_stop && (car.wall_hit || stalled > STALL_STEPS)) break;
    }
    run.laps = car.lap_count;
    return run;
}

float score(const Run &r) {
    const auto progress = static_cast<float>(r.segments); // dominant term
    const float lap_bonus = 25.0f * static_cast<float>(r.segments / TRACK_N_SAMPLES);
    // Averaged over the full episode, so crashing early cannot inflate it.
    const float speed_bonus = 40.0f * r.fwd_sum / (280.0f * EPISODE_STEPS);
    const float drift_bonus = std::min(0.05f * static_cast<float>(r.drift_steps), 0.1f * progress);
    const float wall_penalty = r.wall_hits ? 5.0f : 0.0f;
    return std::max(progress + lap_bonus + speed_bonus + drift_bonus - wall_penalty, 0.0f);
}

// Mean over the circuits, plus the weakest circuit's progress: a generalist beats
// a specialist that aces one track and crashes on another.
float fitness_of(const Evaluation &e) {
    float total = 0.0f;
    int weakest = e.runs[0].segments;
    for (const Run &r : e.runs) {
        total += score(r);
        weakest = std::min(weakest, r.segments);
    }
    return total / TRACK_COUNT + static_cast<float>(weakest);
}

// Genomes are independent, so workers simply pull the next index from a counter.
void evaluate_all(std::vector<Genome> &genomes, std::vector<Evaluation> &results, const Tracks &tracks) {
    results.assign(genomes.size(), {});
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t i; (i = next.fetch_add(1)) < genomes.size();) {
            CompiledNet net;
            if (!compile_genome(genomes[i], net)) {
                genomes[i].fitness = 0.0f;
                continue;
            }
            for (int t = 0; t < TRACK_COUNT; ++t) results[i].runs[t] = drive(net, tracks[t], true);
            genomes[i].fitness = fitness_of(results[i]);
        }
    };
    std::vector<std::thread> pool;
    const unsigned threads = std::max(1U, std::thread::hardware_concurrency());
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (std::thread &t : pool) t.join();
}

int verify(const char *path, const Tracks &tracks) {
    CompiledNet net;
    if (!load_blob(path, net)) {
        std::fprintf(stderr, "error: cannot load champion blob '%s'\n", path);
        return 2;
    }
    std::printf("verify %s (%u nodes, %u conns)\n", path, net.num_nodes, net.num_conns);
    bool pass = true;
    for (const Track &track : tracks) {
        const Run r = drive(net, track, false);
        std::printf("  track %d  laps %d  segments %4d  avg_speed %6.1f  max_slip %5.1f  wall_hits %d\n",
                    track.id, r.laps, r.segments, r.speed_sum / static_cast<float>(r.steps),
                    r.max_slip, r.wall_hits);
        pass = pass && r.laps >= 1 && r.wall_hits == 0;
    }
    std::printf("%s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

struct Options {
    int         gens   = 220;
    int         pop    = 160;
    uint32_t    seed   = 42;
    std::string out    = "assets/champion.neat";
    std::string verify; // non-empty: verify only
};

bool parse(int argc, char **argv, Options &o) {
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc) return false;
        const std::string flag = argv[i];
        const char *value = argv[i + 1];
        if (flag == "--out") {
            o.out = value;
        } else if (flag == "--verify") {
            o.verify = value;
        } else {
            char *end = nullptr;
            const unsigned long n = std::strtoul(value, &end, 10);
            if (end == value || *end != '\0' || value[0] == '-' || n > 1000000UL) return false;
            if (flag == "--gens" && n >= 1) o.gens = static_cast<int>(n);
            else if (flag == "--pop" && n >= 2) o.pop = static_cast<int>(n);
            else if (flag == "--seed") o.seed = static_cast<uint32_t>(n);
            else return false;
        }
    }
    return true;
}

int train(const Options &o, const Tracks &tracks) {
    std::mt19937 rng(o.seed);
    NeatConfig config;
    config.pop_size = o.pop;
    Population population(config);
    population.init(rng);

    Genome champion;
    int champion_gen = 0;
    champion.fitness = -1.0f;
    std::vector<Evaluation> results;

    for (int gen = 1; gen <= o.gens; ++gen) {
        std::vector<Genome> &genomes = population.genomes();
        evaluate_all(genomes, results, tracks);

        const Genome &best = population.best();
        if (best.fitness > champion.fitness) {
            champion = best;
            champion_gen = gen;
        }
        const auto best_index = static_cast<size_t>(&best - genomes.data());
        const Evaluation best_eval = results[best_index];
        const float best_fit = best.fitness;
        const size_t node_count = best.nodes.size();
        const auto conn_count = std::count_if(best.conns.begin(), best.conns.end(),
                                              [](const ConnGene &c) { return c.enabled; });
        float avg = 0.0f;
        for (const Genome &g : genomes) avg += g.fitness;
        avg /= static_cast<float>(genomes.size());

        population.evolve(rng); // invalidates `best`

        if (gen == 1 || gen % 10 == 0 || gen == o.gens) {
            std::printf("gen %4d  species %2zu  best_fit %7.1f  avg_fit %7.1f  nodes %2zu  conns %3td"
                        "  laps %d/%d/%d  thresh %.2f\n",
                        gen, population.species_count(), best_fit, avg, node_count, conn_count,
                        best_eval.runs[0].laps, best_eval.runs[1].laps, best_eval.runs[2].laps,
                        population.compat_threshold());
            std::fflush(stdout);
        }
    }

    if (!save_blob(champion, static_cast<uint32_t>(champion_gen), champion.fitness, o.out.c_str())) {
        std::fprintf(stderr, "error: cannot write '%s'\n", o.out.c_str());
        return 2;
    }
    std::printf("champion: gen %d, fitness %.1f -> %s\n", champion_gen, champion.fitness, o.out.c_str());
    return verify(o.out.c_str(), tracks);
}

} // namespace

int main(int argc, char **argv) {
    Options options;
    if (!parse(argc, argv, options)) {
        std::fprintf(stderr, "usage: %s [--gens N] [--pop N] [--seed N] [--out PATH] [--verify PATH]\n",
                     argv[0]);
        return 2;
    }
    Tracks tracks{};
    for (int i = 0; i < TRACK_COUNT; ++i) tracks[static_cast<size_t>(i)].load(i);

    return options.verify.empty() ? train(options, tracks) : verify(options.verify.c_str(), tracks);
}

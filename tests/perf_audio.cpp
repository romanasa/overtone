// Offline, single-threaded, steady-state benchmark. No devices or Core Audio.
// c++ -O2 -std=c++17 -Wall -Wextra -Werror tests/perf_audio.cpp -o /tmp/perf_audio
// /tmp/perf_audio
#include "../src/audio/Ring.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif

using namespace heq;
using Clock = std::chrono::steady_clock;
constexpr int sourceRate = 48000, frames = 256, seconds = 64;
using Block = std::array<float, 2 * frames>;
static std::array<Block, 16> input;

static void require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL perf_audio: %s\n", message);
        std::exit(1);
    }
}

// Sony WH-1000XM5, Harman Target, by oratory1990 via OPRA. Filter data from
// src/app/Resources/Catalog.json, CC BY-SA 4.0 (see Resources/NOTICE.txt).
static constexpr EQConfig sony{-3.6, 10, {
    {1, 105, 5.5, 0.71, true, 0}, {1, 270, -9.5, 0.71, true, 0},
    {0, 880, -1.4, 3, true, 0}, {0, 1170, 1.9, 2, true, 0},
    {0, 1800, -1.9, 3, true, 0}, {0, 2230, 6, 1.4, true, 0},
    {0, 3200, -5.3, 1.8, true, 0}, {0, 6200, -3.8, 3.3, true, 0},
    {0, 8900, -3, 6, true, 0}, {2, 9000, 3, 0.71, true, 0}
}};

static EQConfig stressProfile() {
    EQConfig cfg{-6, 32, {}};
    for (int i = 0; i < cfg.count; ++i)
        cfg.bands[i] = {0, 30 * std::pow(600.0, i/31.0), i%2 ? 3.0 : -3.0, 2, true, 0};
    return cfg;
}

template<class Process>
static void measure(const char* path, int rate, int bands, Process process) {
    const int blocks = seconds * rate / frames;
    require(blocks * frames == seconds * rate && rate <= sourceRate, "duration");
    std::array<double, seconds * sourceRate / frames> times{};
    Block out{};
    double left = 0, right = 0;
    const auto start = std::clock();
    for (int i = 0; i < blocks; ++i) {
        const auto before = Clock::now();
        process(out);
        times[i] = std::chrono::duration<double, std::micro>(Clock::now() - before).count();
        // Vary the observed frame and consume both channels outside block timing.
        const int j = 2 * (i % frames);
        left += std::abs(out[j]);
        right += std::abs(out[j+1]);
    }
    const auto end = std::clock();
    require(start != std::clock_t(-1) && end > start, "process CPU clock");
    require(left > 0 && right > 0 && std::isfinite(left+right), "stereo output");
    const double cpu = double(end-start) / CLOCKS_PER_SEC;
    std::sort(times.begin(), times.begin()+blocks);
    std::printf("%-11s %5d %5d %7.4f %7.3f %8.2f %8.2f %9.2f %9.2f  %7.5f %7.5f\n",
                path, rate, bands, cpu, 100*cpu/seconds, times[blocks/2],
                times[blocks*99/100], times[blocks-1], 1e6*frames/rate, left/blocks, right/blocks);
}

static void eqOnly(const EQConfig& cfg) {
    Equalizer eq;
    require(eq.configure(cfg), "EQ config");
    size_t next = 0;
    auto process = [&](Block& out) {
        const auto& in = input[next++ % input.size()];
        for (int j = 0; j < 2*frames; j += 2) {
            float l = in[j], r = in[j+1];
            eq.process(l, r);
            out[j] = l;
            out[j+1] = r;
        }
    };
    Block warm{};
    for (int i = 0; i < 256; ++i) process(warm);
    measure("EQ", sourceRate, cfg.count, process);
}

// An extra pass keeps the cost of per-block CPU probes out of the main table.
// A long wall interval without corresponding thread CPU may be scheduling
// delay. These clocks alone cannot identify a specific host or VM cause.
template<class Process>
static void deadlines(int rate, int bands, Process process) {
    const auto threadCPU = [] {
        timespec ts{};
        require(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0, "thread CPU clock");
        return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
    };
    const double period = 1e6 * frames / rate;
    const int blocks = seconds * rate / frames;
    Block out{};
    double worstWall = 0, pairedCPU = 0, worstCPU = 0, sum = 0;
    int late = 0, cpuLate = 0;
    for (int i = 0; i < blocks; ++i) {
        const auto start = Clock::now();
        const auto before = threadCPU();
        process(out);
        const double cpu = threadCPU() - before;
        const double wall = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        if (wall > worstWall) {
            worstWall = wall;
            pairedCPU = cpu;
        }
        worstCPU = std::max(worstCPU, cpu);
        late += wall > period;
        cpuLate += cpu > period;
        sum += std::abs(out[2 * (i % frames)]);
    }
    require(worstCPU > 0 && sum > 0 && std::isfinite(sum), "timing probe");
    std::printf("Probe %d Hz %d bands %d blocks: period %.2f us, max wall %.2f us "
                "(same block thread CPU %.2f us), max thread CPU %.2f us, "
                "over period wall %d, thread CPU %d\n",
                rate, bands, blocks, period, worstWall, pairedCPU, worstCPU, late, cpuLate);
}

static void pipeline(const EQConfig& cfg, int rate) {
    Ring ring{};
    ring.player = 1;
    ring.restart();
    Renderer renderer;
    renderer.ring = &ring;
    renderer.reopen(rate);
    require(renderer.configure(cfg), "renderer config");

    // Fixed-size source bursts at 48 kHz, independent of the reader's clock
    // correction. At 44.1 kHz some output blocks receive two writes.
    int phase = 0;
    size_t next = 0;
    auto process = [&](Block& out) {
        phase += sourceRate;
        while (phase >= rate) {
            ring.write(input[next++ % input.size()].data(), frames);
            phase -= rate;
        }
        renderer.render(out.data(), frames);
    };
    Block warm{};
    for (int i = 0; i < 256; ++i) process(warm);
    const uint32_t before = renderer.blocks;
    require(before > 0, "priming");
    measure("Ring+render", rate, cfg.count, process);
    if (cfg.count) deadlines(rate, cfg.count, process);
    const unsigned passes = cfg.count ? 2 : 1;
    require(renderer.blocks - before == passes * (seconds * rate / frames) &&
            !renderer.underruns && !ring.drops, "missing render, underrun or drop");
}

int main() {
    // Periodic stereo multitone. Keep all signal generation out of measurements.
    int n = 0;
    for (auto& block : input) {
        for (int j = 0; j < 2*frames; j += 2) {
            const double t = 6.283185307179586 * n++ / (frames * input.size());
            block[j] = float(0.15*std::sin(7*t) + 0.1*std::sin(85*t) + 0.08*std::sin(700*t));
            block[j+1] = float(0.1*std::cos(13*t) + 0.12*std::sin(192*t) + 0.05*std::cos(990*t));
        }
    }
    std::printf("Stereo %d Hz, %d frames, %d s/row. CPU%% = process CPU / audio time.\n",
                sourceRate, frames, seconds);
    std::puts("path        outHz bands   CPU_s    CPU%   p50_us   p99_us    max_us period_us   mean|L| mean|R|");
    for (const auto& cfg : {EQConfig{}, sony, stressProfile()}) {
        eqOnly(cfg);
        for (int rate : {48000, 44100}) pipeline(cfg, rate);
    }
    std::printf("Bytes: Ring=%zu Renderer=%zu (includes EQ=%zu Resampler=%zu). "
                "Shared FIR tables excluded.\n",
                sizeof(Ring), sizeof(Renderer), sizeof(Equalizer), sizeof(Resampler));
#if defined(__APPLE__) || defined(__linux__)
    rusage usage{};
    require(getrusage(RUSAGE_SELF, &usage) == 0, "getrusage");
#if defined(__APPLE__)
    const double kib = usage.ru_maxrss / 1024.0;
#else
    const double kib = usage.ru_maxrss;
#endif
    std::printf("Peak RSS of benchmark process including harness: %.0f KiB\n", kib);
#endif
}

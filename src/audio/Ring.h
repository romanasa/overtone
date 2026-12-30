#pragma once
#include <atomic>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include "DSP.h"
#include "Resampler.h"

namespace heq {
constexpr const char *driverService = "local.haleq.bridge";
constexpr const char *playerService = "local.haleq.client";
constexpr uint32_t protocol = 0x48455102;
constexpr uint32_t capacity = 32768;
static_assert(std::atomic<uint32_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

// One HAL writer, one playback reader. No pointers, allocation, or OS locks.
// Unsigned cursor subtraction is defined across the 32-bit rollover.
struct alignas(64) Ring {
    uint32_t version = protocol;
    std::atomic<uint32_t> driver{0}, player{0}, generation{0}, drops{0};
    std::atomic<uint32_t> hardwareVolume{0};
    std::atomic<uint32_t> start{0};
    alignas(64) std::atomic<uint32_t> written{0};
    alignas(64) std::atomic<uint32_t> read{0};
    alignas(64) Frame samples[capacity];

    void restart() noexcept {
        start.store(written.load(std::memory_order_relaxed), std::memory_order_relaxed);
        generation.fetch_add(1, std::memory_order_release);
    }

    void write(const float *p, uint32_t n) noexcept {
        if (!p || !n || !player.load(std::memory_order_acquire)) return;
        uint32_t w = written.load(std::memory_order_relaxed);
        uint32_t used = w - read.load(std::memory_order_acquire);
        if (used > capacity || n > capacity - used) {
            drops.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        uint32_t start = w % capacity, part = std::min(n, capacity - start);
        std::memcpy(samples + start, p, part * sizeof(Frame));
        if (part < n) std::memcpy(samples, p + 2 * part, (n - part) * sizeof(Frame));
        written.store(w + n, std::memory_order_release);
    }
};

// Physical and virtual devices have separate clocks. Process each consumed source
// sample at 48 kHz, interpolate the output and slowly correct buffer drift.
class Renderer {
    Equalizer eq;
    uint32_t gen = 0;
    uint32_t queuedAtLastPoll = 0, largestBurst = 0;
    double phase = 0, correction = 0;
    Resampler resampler;
    bool primed = false;
    static constexpr uint32_t target = 2048;
    // Only the render thread advances the fade. Count source frames so the
    // duration is independent of the output clock and callback size.
    static constexpr uint32_t releaseFrames = 43200; // 900 ms at 48 kHz
    static constexpr uint32_t releaseEnd = releaseFrames + 2 * Resampler::lookahead(44100);
    uint32_t releaseProgress = 0;
    std::atomic<bool> releaseRequested{false}, released{false};

    Frame releaseFrame(Frame f) noexcept {
        auto clean = [](float x) { return std::isfinite(x) ? std::clamp(x, -1.0f, 1.0f) : 0.0f; };
        const Frame dry{clean(f.l), clean(f.r)};
        if (releaseProgress >= releaseFrames) {
            // Flush the longest FIR window before reporting completion.
            if (releaseProgress < releaseEnd) ++releaseProgress;
            return dry;
        }
        eq.process(f.l, f.r);
        // Bypass still includes preamp. Blend the entire processed signal
        // toward unity with complementary weights and flat endpoints.
        const double t = double(++releaseProgress) / releaseFrames;
        const double mix = t * t * (3 - 2 * t);
        return {float((1 - mix) * f.l + mix * dry.l),
                float((1 - mix) * f.r + mix * dry.r)};
    }

    void finishRelease() noexcept {
        releaseProgress = releaseEnd;
        released.store(true, std::memory_order_release);
    }
public:
    Ring *ring = nullptr;
    double rate = 48000;
    std::atomic<bool> enabled{true};
    std::atomic<uint32_t> blocks{0}, peak{0}, underruns{0};

    bool configure(const EQConfig& config) noexcept {
        return eq.configure(config);
    }

    // One-way handoff on explicit stop. The controller also bounds its wait
    // in case the device stops requesting buffers altogether.
    void beginRelease() noexcept { releaseRequested.store(true, std::memory_order_release); }
    bool releaseFinished() const noexcept { return released.load(std::memory_order_acquire); }

    // Call only while the physical output is stopped or rendering silence.
    // Keep the current profile and bypass setting. The next priming pass
    // resets filter history, interpolation and drift at the new device rate.
    void reopen(double newRate) noexcept {
        ring->read.store(ring->written.load(std::memory_order_acquire), std::memory_order_release);
        rate = newRate;
        queuedAtLastPoll = largestBurst = 0;
        primed = false;
        peak.store(0, std::memory_order_relaxed);
    }

    void render(float *out, uint32_t count) noexcept {
        auto &s = *ring;
        auto r = s.read.load(std::memory_order_relaxed);
        uint32_t epoch = s.generation.load(std::memory_order_acquire);
        auto w = s.written.load(std::memory_order_acquire);
        if (epoch != gen) {
            gen = epoch;
            queuedAtLastPoll = largestBurst = 0;
            primed = false;
            // Skip only preceding sessions. Never move the cursor backwards
            // if the player joined an already running device.
            auto boundary = s.start.load(std::memory_order_relaxed);
            if (boundary - r <= w - r) r = boundary;
            s.read.store(r, std::memory_order_release);
        }
        uint32_t avail = w - r;
        if (avail > capacity) {
            s.read.store(w, std::memory_order_release);
            queuedAtLastPoll = largestBurst = 0;
            primed = false;
            avail = 0;
        }
        const auto ahead = Resampler::lookahead(rate);
        const auto need = uint32_t(std::ceil(count * (48000.0 / rate) * 1.003)) + ahead + 3;
        // Measure incoming bursts only while priming, when the reader is
        // stationary. This includes consecutive 512-frame writes made by a
        // single gain-adjusted HAL callback. A later scheduling stall cannot
        // permanently raise the target for an already running stream.
        if (!primed) {
            const auto burst = std::min(capacity/2, avail - queuedAtLastPoll);
            largestBurst = std::max(largestBurst, burst);
            queuedAtLastPoll = avail;
        }
        // One large callback alone leaves no slack as the clocks drift.
        const auto watermark = std::max(target, std::max(need, largestBurst) + 1024u);
        const bool releasing = releaseRequested.load(std::memory_order_acquire);
        if (!primed && avail < watermark) {
            std::memset(out, 0, count * sizeof(Frame));
            peak.store(0, std::memory_order_relaxed);
            if (releasing) finishRelease(); // Paused: no active signal to fade.
            return;
        }
        eq.setEnabled(enabled.load(std::memory_order_relaxed));
        auto next = [&]() noexcept {
            Frame f = s.samples[r++ % capacity];
            if (releasing) return releaseFrame(f);
            eq.process(f.l, f.r);
            return f;
        };
        if (!primed) {
            eq.reset(enabled.load(std::memory_order_relaxed));
            phase = correction = 0;
            resampler.reset(rate, next());
            for (unsigned j = 0; j < ahead; ++j) resampler.push(next());
            primed = true;
        }
        const double error = double(avail) - watermark;
        correction += 0.01 * (std::clamp(error * 0.000001, -0.002, 0.002) - correction);
        const double step = 48000.0 / rate * (1.0 + correction);
        float high = 0;
        for (uint32_t i = 0; i < count; ++i) {
            while (phase >= 1) {
                if (r == w) {
                    std::memset(out + i * 2, 0, (count - i) * sizeof(Frame));
                    queuedAtLastPoll = largestBurst = 0;
                    primed = false;
                    peak.store(uint32_t(high * 1000), std::memory_order_relaxed);
                    underruns.fetch_add(1, std::memory_order_relaxed);
                    s.read.store(r, std::memory_order_release);
                    if (releasing) finishRelease();
                    return;
                }
                resampler.push(next());
                phase -= 1;
            }
            const Frame f = resampler.sample(phase);
            float l = std::clamp(f.l, -1.0f, 1.0f);
            float right = std::clamp(f.r, -1.0f, 1.0f);
            out[i*2] = l; out[i*2+1] = right;
            high = std::max(high, std::max(std::abs(l), std::abs(right)));
            phase += step;
        }
        s.read.store(r, std::memory_order_release);
        peak.store(uint32_t(high * 1000), std::memory_order_relaxed);
        blocks.fetch_add(1, std::memory_order_relaxed);
        if (releasing && releaseProgress == releaseEnd) finishRelease();
    }
};
}

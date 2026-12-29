#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <atomic>

// A pair of quiet, windowed tones. Generated before any audio callback.
// The test player feeds the virtual device, never the DSP or speakers directly.
struct TestSignal {
    static constexpr uint32_t rate = 48000, duration = 8 * rate;
    float cycle[rate]{};
    uint32_t frame = 0;
    std::atomic<bool> done{true};

    void prepare() noexcept {
        for (uint32_t i = 0; i < rate; ++i) {
            const auto t = i % (rate / 2);
            const int hz = i < rate / 2 ? 300 : 3000;
            const double window = t < 19200 ? std::sin(3.141592653589793 * t / 19200) : 0;
            cycle[i] = float(0.05 * window * window *
                            std::sin(6.283185307179586 * hz * t / rate));
        }
        frame = 0;
        done.store(false);
    }

    void render(float *p, uint32_t count) noexcept {
        for (uint32_t i = 0; i < count; ++i) {
            const float value = frame < duration ? cycle[frame++ % rate] : 0;
            p[2*i] = p[2*i+1] = value;
        }
        if (frame >= duration) done.store(true);
    }
};

#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace heq {
struct Frame { float l, r; };
static_assert(sizeof(Frame) == 2 * sizeof(float));

// Shared immutable polyphase tables. Constructed on first Renderer creation,
// before audio starts. No table construction, trig or allocations in render.
class Resampler {
    static constexpr int phases = 512;
    static constexpr int longTaps = 192, shortTaps = 96;
    template<int taps> struct Table {
        alignas(64) float h[phases + 1][taps];
        explicit Table(double cutoffHz) noexcept {
            constexpr double pi = 3.14159265358979323846;
            const double cutoff = cutoffHz / 24000.0;
            for (int p = 0; p <= phases; ++p) {
                double sum = 0.0;
                for (int i = 0; i < taps; ++i) {
                    const double x = i - (taps/2-1) - double(p)/phases;
                    // Four-term Blackman-Harris window, centered on this phase.
                    const double angle = 2*pi*x/taps;
                    const double window = 0.35875 + 0.48829*std::cos(angle) +
                            0.14128*std::cos(2*angle) + 0.01168*std::cos(3*angle);
                    const double sinc = x == 0 ? cutoff : std::sin(pi*x*cutoff)/(pi*x);
                    const double value = window*sinc;
                    sum += value;
                    h[p][i] = float(value);
                }
                for (auto& v : h[p]) v = float(v/sum);
            }
        }

        Frame evaluate(const Frame *src, int phase, float blend) const noexcept {
            // Parallel accumulators allow SIMD even without unsafe FP flags.
            Frame sums[4]{};
            for (int i = 0; i < taps; i += 4) {
                for (int j = 0; j < 4; ++j) {
                    const float a = h[phase][i+j];
                    const float k = a + blend * (h[phase+1][i+j] - a);
                    sums[j].l += k * src[i+j].l;
                    sums[j].r += k * src[i+j].r;
                }
            }
            return {(sums[0].l + sums[1].l) + (sums[2].l + sums[3].l),
                    (sums[0].r + sums[1].r) + (sums[2].r + sums[3].r)};
        }
    };
    const Table<longTaps>* low;
    const Table<shortTaps>* high;
    // Mirror writes so the FIR always sees one contiguous window.
    Frame history[longTaps*2]{};
    int cursor = 0;
    bool down = false;
public:
    Resampler() noexcept {
        static const Table<longTaps> for44100(21000);
        static const Table<shortTaps> for48000(21950);
        low = &for44100;
        high = &for48000;
    }

    static constexpr unsigned lookahead(double rate) noexcept {
        return (rate < 48000 ? longTaps : shortTaps)/2;
    }

    void reset(double rate, Frame first) noexcept {
        down = rate < 48000;
        cursor = 0;
        std::fill_n(history, longTaps*2, first);
    }
    void push(Frame f) noexcept {
        history[cursor] = history[cursor + longTaps] = f;
        if (++cursor == longTaps) cursor = 0;
    }
    Frame sample(double fraction) const noexcept {
        // Renderer reduces fraction to [0,1) before each lookup.
        const double p = fraction * phases;
        const int phase = int(p);
        const float blend = float(p-phase);
        const Frame* end = history + cursor + longTaps;
        return down ? low->evaluate(end-longTaps, phase, blend) :
                      high->evaluate(end-shortTaps, phase, blend);
    }
};
}

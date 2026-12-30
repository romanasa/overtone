#pragma once
#include "EQTypes.h"
#include <algorithm>
#include <atomic>
#include <cmath>

inline bool validEQ(const EQConfig& config) noexcept {
    if (config.count < 0 || config.count > 32 ||
        !(config.preamp >= -40 && config.preamp <= 12)) return false;
    for (int i = 0; i < config.count; ++i) {
        const auto& b = config.bands[i];
        if (b.type < 0 || b.type > 5 || b.channel < 0 || b.channel > 2 ||
            !(b.hz >= 5 && b.hz <= 22000) || !(b.db >= -24 && b.db <= 24) ||
            !(b.q >= 0.1 && b.q <= 20)) return false;
    }
    return true;
}

namespace heq::dsp {
constexpr double radiansPerHz = 6.2831853071795864769 / 48000;

// All types use the Q convention of the W3C / RBJ Audio EQ Cookbook.
// A shelf's frequency is the midpoint of its gain change in dB.
struct Section {
    double b0, b1, b2, a1, a2;
    int channel;

    static Section make(const EQBand& b) noexcept {
        const double w = b.hz * radiansPerHz;
        const double c = std::cos(w), alpha = std::sin(w) / (2 * b.q);
        const double A = std::pow(10.0, b.db / 40);
        const auto normalized = [&](double n0, double n1, double n2,
                                    double d0, double d1, double d2) noexcept {
            return Section{n0/d0, n1/d0, n2/d0, d1/d0, d2/d0, b.channel};
        };
        switch (b.type) {
        case 0:
            return normalized(1+alpha*A, -2*c, 1-alpha*A, 1+alpha/A, -2*c, 1-alpha/A);
        case 1:
        case 2: {
            const double beta = 2 * std::sqrt(A) * alpha;
            const double u = A+1, v = A-1;
            const double s = b.type == 1 ? 1 : -1;
            return normalized(A*(u-s*v*c+beta), 2*A*(s*v-u*c), A*(u-s*v*c-beta),
                              u+s*v*c+beta, -2*(s*v+u*c), u+s*v*c-beta);
        }
        case 3:
            return normalized((1-c)/2, 1-c, (1-c)/2, 1+alpha, -2*c, 1-alpha);
        case 4:
            return normalized((1+c)/2, -1-c, (1+c)/2, 1+alpha, -2*c, 1-alpha);
        default: // notch
            return normalized(1, -2*c, 1, 1+alpha, -2*c, 1-alpha);
        }
    }

    // Evaluate z * (b0 + b1/z + b2/z²) on the unit circle, and likewise
    // for the denominator. A finite floor keeps exact notch zeros drawable.
    double db(double c, double s) const noexcept {
        const double nr = b1 + (b0 + b2)*c, ni = (b0 - b2)*s;
        const double dr = a1 + (1 + a2)*c, di = (1 - a2)*s;
        return 10 * std::log10(std::max(1e-30, (nr*nr + ni*ni) / (dr*dr + di*di)));
    }
};

struct Plan {
    double preamp = 0, gain = 1;
    int count = 0;
    Section sections[32]{};

    Plan() noexcept = default;
    explicit Plan(const EQConfig& config) noexcept {
        if (!validEQ(config)) return;
        preamp = config.preamp;
        gain = std::pow(10.0, preamp / 20);
        for (int i = 0; i < config.count; ++i) {
            const auto& b = config.bands[i];
            if (b.enabled && (b.type >= 3 || b.db != 0))
                sections[count++] = Section::make(b);
        }
    }

    double db(double hz, int channel, bool withPreamp) const noexcept {
        const double w = hz * radiansPerHz, c = std::cos(w), s = std::sin(w);
        double left = 0, right = 0;
        for (int i = 0; i < count; ++i) {
            const auto& f = sections[i];
            const double level = f.db(c,s);
            if (f.channel != 2) left += level;
            if (f.channel != 1) right += level;
        }
        const double level = channel == 1 ? left : channel == 2 ? right : std::max(left, right);
        return (withPreamp ? preamp : 0) + level;
    }
};
} // namespace heq::dsp

// Build once when drawing an entire response curve on the UI thread.
class EQResponse {
    heq::dsp::Plan plan;
public:
    explicit EQResponse(const EQConfig& c) noexcept : plan(c) {}
    double db(double hz, int channel) const noexcept { return plan.db(hz, channel, true); }
};

inline double responseDB(const EQConfig& c, double hz, int channel) noexcept {
    return EQResponse(c).db(hz, channel);
}

// Analyze both channels, including DC and Nyquist, without changing user gain.
// An estimate for steady tones, not a bound on instantaneous sample peaks.
inline double autoPreamp(const EQConfig& config) noexcept {
    const heq::dsp::Plan plan(config);
    if (!plan.count) return 0;
    const auto level = [&](double hz) noexcept { return plan.db(hz, 0, false); };
    double best = std::max(level(0), level(24000));
    // Log spacing in tan(w/2) also resolves narrow peaks near Nyquist.
    const auto frequency = [](double x) noexcept {
        return 2 * std::atan(std::exp(x)) / heq::dsp::radiansPerHz;
    };
    constexpr double step = 1.0 / 256;
    double previous = level(0), current = level(frequency(-12));
    for (int i = -12*256; i <= 12*256; ++i) {
        const double x = i * step, next = level(frequency(x + step));
        if (current > 1e-6 && current >= previous && current > next && current > best - 0.5) {
            double lo = x - step, hi = x + step;
            for (int k = 0; k < 14; ++k) {
                const double a = (2*lo + hi)/3, b = (lo + 2*hi)/3;
                if (level(frequency(a)) < level(frequency(b))) lo = a;
                else hi = b;
            }
            best = std::max({best, current, level(frequency((lo+hi)/2))});
        }
        previous = current;
        current = next;
    }
    return best > 1e-6 ? -best - 0.5 : 0;
}

class Equalizer {
    struct State {
        double z1 = 0, z2 = 0;
        double process(double x, const heq::dsp::Section& f) noexcept {
            const double y = f.b0*x + z1;
            z1 = f.b1*x - f.a1*y + z2;
            z2 = f.b2*x - f.a2*y;
            if (std::abs(z1) < 1e-30 && std::abs(z2) < 1e-30) z1 = z2 = 0;
            return y;
        }
    };

    struct Bank {
        heq::dsp::Plan plan;
        State left[32]{}, right[32]{};

        // For each ear preserve the common prefix of its own signal chain.
        // Adding or removing a left-only filter can renumber the right chain
        // without changing any of its inputs, including in stereo sections.
        void inheritPrefix(const Bank& old) noexcept {
            const auto inherit = [&](int skip, State* to, const State* from) noexcept {
                int j = 0;
                for (int i = 0; i < plan.count; ++i) {
                    const auto& a = plan.sections[i];
                    if (a.channel == skip) continue;
                    while (j < old.plan.count && old.plan.sections[j].channel == skip) ++j;
                    if (j == old.plan.count) break;
                    const auto& b = old.plan.sections[j];
                    if (a.b0 != b.b0 || a.b1 != b.b1 || a.b2 != b.b2 ||
                        a.a1 != b.a1 || a.a2 != b.a2) break;
                    to[i] = from[j++];
                }
            };
            inherit(2, left, old.left);
            inherit(1, right, old.right);
        }

        void process(double& l, double& r, double wet) noexcept {
            const double dryL = l, dryR = r;
            for (int i = 0; i < plan.count; ++i) {
                const auto& f = plan.sections[i];
                if (f.channel != 2) l = left[i].process(l, f);
                if (f.channel != 1) r = right[i].process(r, f);
            }
            l = plan.gain * (wet*l + (1-wet)*dryL);
            r = plan.gain * (wet*r + (1-wet)*dryR);
        }
    };

    // Two banks belong to the audio thread for crossfading, one to the writer
    // and one to the atomic mailbox. Exchange transfers exclusive ownership.
    // The writer can replace a pending update while a 20 ms fade is active.
    static constexpr unsigned dirty = 4;
    static constexpr int fadeFrames = 960;
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    Bank banks[4]{};
    unsigned active = 0, spare = 1, writer = 3;
    std::atomic<unsigned> mailbox{2};
    int remaining = 0, mix = fadeFrames;
    bool enabled = true, started = false;

    static double clean(float x) noexcept {
        return std::isfinite(x) ? std::clamp(double(x), -2.0, 2.0) : 0.0;
    }
    static float limit(double x) noexcept {
        return std::isfinite(x) ? static_cast<float>(std::clamp(x, -1.0, 1.0)) : 0.0f;
    }

public:
    Equalizer() noexcept {
        // Original CLI listening test. A published profile replaces this fully.
        const EQConfig demo{-6.020599913279624, 1, {{2, 1000, -18, 0.7071067811865476, true, 0}}};
        banks[active].plan = heq::dsp::Plan(demo);
    }

    // Single control thread only. No trig or coefficient design in render.
    bool configure(const EQConfig& c) noexcept {
        if (!validEQ(c)) return false;
        banks[writer] = Bank{heq::dsp::Plan(c)};
        writer = mailbox.exchange(writer | dirty, std::memory_order_acq_rel) & ~dirty;
        return true;
    }

    // All following methods are for the single render thread only.
    void setEnabled(bool value) noexcept { enabled = value; }

    void reset(bool value) noexcept {
        if (remaining) std::swap(active, spare);
        remaining = 0;
        started = false;
        enabled = value;
        mix = enabled ? fadeFrames : 0;
        auto& bank = banks[active];
        std::fill_n(bank.left, 32, State{});
        std::fill_n(bank.right, 32, State{});
    }

    void process(float& left, float& right) noexcept {
        if (!remaining && (mailbox.load(std::memory_order_relaxed) & dirty)) {
            spare = mailbox.exchange(spare, std::memory_order_acq_rel) & ~dirty;
            if (started) {
                banks[spare].inheritPrefix(banks[active]);
                remaining = fadeFrames;
            } else std::swap(active, spare);
        }
        started = true;
        if (enabled && mix < fadeFrames) ++mix;
        if (!enabled && mix > 0) --mix;
        const double wet = mix * (1.0 / fadeFrames);
        double l = clean(left), r = clean(right);
        banks[active].process(l, r, wet);
        if (remaining) {
            double nextL = clean(left), nextR = clean(right);
            banks[spare].process(nextL, nextR, wet);
            const double t = --remaining * (1.0 / fadeFrames);
            l = t*l + (1-t)*nextL;
            r = t*r + (1-t)*nextR;
            if (!remaining) std::swap(active, spare);
        }
        left = limit(l);
        right = limit(r);
    }
};

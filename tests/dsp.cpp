#include "../src/audio/DSP.h"

#include <cassert>
#include <cmath>
#include <limits>

namespace {
constexpr double tau = 6.283185307179586;

double responseDB(int hz, bool bypass = false) {
    Equalizer eq;
    if (bypass) eq.setEnabled(false);
    double inPower = 0.0, outPower = 0.0;
    for (int i = 0; i < 9600; ++i) {
        const float input = static_cast<float>(0.8 * std::sin(tau * hz * i / 48000.0));
        float l = input, r = 0.0f;
        eq.process(l, r);
        assert(r == 0.0f);
        if (i >= 4800) { // skip start-up and measure an integer number of periods
            inPower += input * input;
            outPower += l * l;
        }
    }
    return 10.0 * std::log10(outPower / inPower);
}

void checkFade() {
    Equalizer switched, reference;
    int wet = 960;
    for (int i = 0; i < 3200; ++i) {
        // Repeated setEnabled calls and a reversal partway through a fade.
        const bool enabled = (i >= 1200 && i < 1600) || i >= 2100;
        switched.setEnabled(enabled);
        wet = std::clamp(wet + (enabled ? 1 : -1), 0, 960);
        const float input = (i & 1) ? 0.75f : -0.75f;
        float l = input, r = -input, full = input, unused = 0.0f;
        switched.process(l, r);
        reference.process(full, unused);
        const double expected = (full * wet + 0.5 * input * (960 - wet)) / 960.0;
        assert(std::abs(l - expected) < 1e-6);
        assert(l == -r);
    }
}

void checkBounds() {
    Equalizer eq;
    using F = std::numeric_limits<float>;
    float l = F::quiet_NaN(), r = F::infinity();
    eq.process(l, r);
    assert(l == 0.0f && r == 0.0f);
    for (int i = 0; i < 48000; ++i) {
        eq.setEnabled(i % 5000 < 2500);
        l = (i & 64) ? F::max() : F::lowest();
        r = (i & 1) ? -F::infinity() : F::quiet_NaN();
        eq.process(l, r);
        assert(std::isfinite(l) && std::abs(l) <= 1.0f);
        assert(r == 0.0f);
    }
    r = 0.5f;
    eq.process(l, r);
    assert(std::isfinite(r) && r > 0.0f);
}
} // namespace

int main() {
    constexpr double base = -6.0206;
    assert(std::abs(responseDB(100) - base) < 0.01);
    assert(std::abs(responseDB(1000) - (base - 9.0)) < 0.01);
    assert(std::abs(responseDB(10000) - (base - 18.0)) < 0.01);
    assert(std::abs(responseDB(10000, true) - base) < 0.001);
    checkFade();
    checkBounds();
}

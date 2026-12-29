#include "../src/audio/TestSignal.h"
#include "../src/audio/Ring.h"
#include <cassert>
#include <cstdio>

static double compare(bool on) {
    constexpr int n = 256;
    heq::Ring ring{};
    heq::Renderer out;
    out.ring = &ring;
    out.enabled = on;
    ring.player = 1;
    ring.restart();
    TestSignal test;
    test.prepare();
    double low = 0, high = 0;
    int index = 0;
    float samples[n*2];
    for (int i = 0; i < 9*48000; i += n) {
        test.render(samples, n);
        ring.write(samples,n);
        out.render(samples,n);
        if (!out.blocks) continue;
        for (int j=0; j<n; ++j, ++index) {
            assert(samples[j*2] == samples[j*2+1] && std::abs(samples[j*2]) < .03f);
            if (index < 48000 || index >= 7*48000) continue;
            double value = samples[j*2];
            (index % 48000 < 24000 ? low : high) += value*value;
        }
    }
    assert(test.done && low > 1 && high > 0);
    return 10 * std::log10(high / low);
}
int main() {
    double on = compare(true), off = compare(false);
    printf("3 kHz relative to 300 Hz: EQ ON %.2f dB, EQ OFF %.2f dB\n",on,off);
    assert(on < -16 && std::abs(off) < 0.3);
}

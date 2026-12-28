// Portable stereo path exercise with independent source and destination clocks.
#include "../Ring.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace heq;

void runDevice(double rate, int block, double drift) {
    Ring s{};
    s.read = s.written = UINT32_MAX - 8191;
    s.player = 1;
    s.restart();
    Renderer p;
    p.ring = &s;
    p.rate = rate;
    std::vector<float> mixed(1024), out(block*2);
    double t = 0.0;
    int64_t src = 0;
    for (int b = 0; b < 120 * rate/block; ++b) {
        while (src <= t) {
            for (int j = 0; j < 512; ++j)
                mixed[j*2] = float(0.5*std::sin(2*3.141592653589793*8000*(j+src)/48000.0));
            s.write(mixed.data(), 512);
            src += 512;
        }
        p.enabled.store(t < 60*48000);
        p.render(out.data(), block);
        float high = 0;
        for (int i = 0; i < block; ++i) {
            assert(out[i*2+1] == 0 && std::isfinite(out[i*2]));
            high = std::max(high, std::abs(out[i*2]));
        }
        if (t > 48000 && t < 59*48000) assert(high > .018 && high < .04);
        if (t > 61*48000) assert(high > .17 && high <= .26);
        t += block * 48000.0 / rate * (1.0 + drift);
    }
    printf("%.0f Hz / %d frames / %.0f ppm: %u blocks, %u underruns, %u dropped\n",
           rate, block, drift*1e6, p.blocks.load(), p.underruns.load(), s.drops.load());
    assert(!s.drops && !p.underruns && p.blocks);
}

int main() {
    Ring s{};
    Renderer p;
    p.ring = &s;
    float buf[4096] = {};
    std::fill_n(buf, 4096, 0.5f);
    s.write(buf, 2048);
    assert(s.written == 0);
    s.player = 1;
    s.write(buf, 2048);
    s.restart();
    std::fill_n(buf, 4096, 0.0f);
    s.write(buf, 2048);
    p.render(buf, 256);
    assert(p.blocks == 1 && s.read > 2048);
    for (auto n : buf) assert(n == 0);
    for (int j = 0; j < 16; ++j) s.write(buf, 2048);
    assert(s.drops && s.written - s.read <= capacity);
    for (auto rate : {44100,48000,96000}) {
        runDevice(rate, 128, -0.0003);
        runDevice(rate, 512, 0.0003);
        runDevice(rate, 1024, 0);
    }
}

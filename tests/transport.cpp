// Portable stereo path exercise with independent source and destination clocks.
#include "../src/audio/Ring.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace heq;

// Quadrature tones let us measure amplitude and phase at any point between
// source samples. Include the midpoints between adjacent polyphase entries.
static void spectrum(double rate) {
    Resampler fir;
    const int ahead = int(fir.lookahead(rate));
    double ripple = 0, error = 0, leakage = 0;
    auto probe = [&](double hz, bool stop) {
        const double w = 6.283185307179586 * hz / 48000;
        fir.reset(rate,{});
        for (int j = 1-ahead; j <= ahead; ++j)
            fir.push({float(std::cos(w*j)), float(std::sin(w*j))});
        for (int p = 0; p < 1024; ++p) {
            const double t = p/1024.0;
            const Frame f = fir.sample(t);
            double level = std::hypot(double(f.l),double(f.r));
            if (stop) leakage = std::max(leakage, level);
            else {
                ripple = std::max(ripple,std::abs(20*std::log10(level)));
                error = std::max(error,std::hypot(f.l-std::cos(w*t),f.r-std::sin(w*t)));
            }
        }
    };
    for (int hz = 0; hz <= 20000; hz += 100) probe(hz,false);
    // Leave room for the clock servo's maximum +0.2% speed correction.
    for (int hz = rate < 48000 ? 22000 : 23950; hz <= 24000; hz += 5) probe(hz,true);
    printf("%.0f Hz: 0-20 kHz ripple %.6f dB, max complex error %.1f dB, stopband %.1f dB\n",
           rate, ripple,20*std::log10(error),20*std::log10(leakage));
    assert(ripple < 0.001 && error < 0.0001 && leakage < 0.0001);
}

static void trebleWithDrift(double rate) {
    Ring ring{};
    Renderer p;
    p.ring = &ring;
    p.rate = rate;
    ring.player = 1;
    assert(p.configure(EQConfig{}));
    float block[512*2];
    int64_t source = 0;
    double t = 0;
    for (int n = 0; n < 3*rate; n += 256) {
        while (source <= t) {
            for (int j = 0; j < 512; ++j, ++source) {
                const double angle = 6.283185307179586 * 20000 * source / 48000;
                block[2*j] = float(0.5 * std::cos(angle));
                block[2*j+1] = float(0.5 * std::sin(angle));
            }
            ring.write(block,512);
        }
        p.render(block,256);
        if (p.blocks > 1) {
            for (int j = 0; j < 256; ++j)
                assert(std::abs(std::hypot(block[j*2],block[j*2+1]) - 0.5) < 0.00005);
        }
        t += 256 * 48000.0/rate * 1.0003;
    }
    assert(p.blocks && !p.underruns && !ring.drops);
}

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

// Virtual and physical callback sizes need not match. With reduced volume
// each HAL burst arrives as a sequence of writes of at most 512 frames.
static void largeCallback(double rate, int block, int burst, bool split = false) {
    Ring ring{};
    ring.player = 1;
    Renderer p;
    p.ring = &ring;
    p.rate = rate;
    assert(p.configure(EQConfig{}));
    const int chunk = split ? 512 : burst;
    std::vector<float> input(chunk*2, 0.125f), output(block*2);
    int64_t source = 0;
    for (int n = 0; n < 12*rate/block; ++n) {
        const double t = n*double(block)*48000/rate;
        while (source <= t) {
            for (int i = 0; i < burst; i += chunk) ring.write(input.data(),chunk);
            source += burst;
        }
        p.render(output.data(),block);
        if (p.blocks) {
            for (float value : output) assert(std::abs(value - 0.125f) < 1e-5);
        }
    }
    assert(p.blocks && !p.underruns && !ring.drops);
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
    for (int packet = 0; packet < 4; ++packet) {
        s.write(buf, 512);
        p.render(buf, 128);
        if (packet < 3) assert(!p.blocks);
    }
    assert(p.blocks == 1 && s.read > 2048);
    for (auto n : buf) assert(n == 0);
    for (int j = 0; j < 16; ++j) s.write(buf, 2048);
    assert(s.drops && s.written - s.read <= capacity);
    for (auto rate : {44100,48000,96000}) {
        spectrum(rate);
        trebleWithDrift(rate);
        runDevice(rate, 128, -0.0003);
        runDevice(rate, 512, 0.0003);
        runDevice(rate, 1024, 0);
    }
    largeCallback(44100, 2048, 512);
    largeCallback(88200, 4096, 512);
    largeCallback(44100, 128, 2048);
    largeCallback(48000, 512, 4096, true);
}

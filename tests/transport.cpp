// Portable stereo path exercise with independent source and destination clocks.
#ifdef NDEBUG
#error "Run transport tests with assertions enabled"
#endif
#include "../src/audio/Ring.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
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

static void trebleWithDrift(double rate, int frames, int ppm, int seconds) {
    Ring ring{};
    Renderer p;
    p.ring = &ring;
    p.rate = rate;
    ring.player = 1;
    assert(p.configure(EQConfig{}));
    float block[512*2];
    std::vector<float> out(frames*2);
    const double step = 6.283185307179586 * 20000 / rate;
    double prevX = 0, prevY = 0, maxError = 0;
    bool havePrevious = false;
    int64_t source = 0;
    double t = 0;
    for (int n = 0; n < seconds*rate; n += frames) {
        while (source <= t) {
            for (int j = 0; j < 512; ++j, ++source) {
                const double angle = 6.283185307179586 * 20000 * (source % 12) / 48000;
                block[2*j] = float(0.5 * std::cos(angle));
                block[2*j+1] = float(0.5 * std::sin(angle));
            }
            ring.write(block,512);
        }
        p.render(out.data(),frames);
        // Ignore the initial FIR transient, then check continuity even
        // between callbacks. The clock servo may vary the step by ±0.2%.
        for (int j = 0; p.blocks > 1 && j < frames; ++j) {
            const double x = out[j*2], y = out[j*2+1];
            assert(std::abs(std::hypot(x,y) - 0.5) < 0.00005);
            if (havePrevious) {
                const double angle = std::atan2(prevX*y - prevY*x, prevX*x + prevY*y);
                maxError = std::max(maxError, std::abs(angle - step));
            }
            prevX = x;
            prevY = y;
            havePrevious = true;
        }
        t += frames * 48000.0/rate * (1 + ppm*1e-6);
    }
    assert(havePrevious && maxError < 0.002*step + 1e-5);
    if (seconds > 3)
        printf("%.0f Hz / %d frames / %d ppm / %d s: %u blocks, %u underruns, %u dropped, max step error %.6g rad\n",
               rate,frames,ppm,seconds,p.blocks.load(),p.underruns.load(),ring.drops.load(),maxError);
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

static void underrunAndRecovery() {
    Ring ring{};
    ring.player = 1;
    Renderer p;
    p.ring = &ring;
    assert(p.configure(EQConfig{}));
    float in[512*2]{}, out[2048*2];
    for (int i = 0; i < 64; ++i) in[2*i] = 0.25f;
    for (int i = 0; i < 4; ++i) {
        ring.write(in,512);
        p.render(out,512);
        std::fill_n(in,1024,0.f);
    }
    assert(p.peak && p.blocks == 1);
    // The source pauses mid-request. The full last block had signal, but
    // the partial block has only silence. Its meter must reflect its output.
    p.render(out,2048);
    for (float x : out) assert(x == 0);
    assert(!p.peak && p.underruns == 1 && ring.read == ring.written);
    for (int i = 0; i < 512; ++i) in[2*i+1] = -0.125f;
    for (int i = 0; i < 4; ++i) {
        ring.write(in,512);
        p.render(out,512);
        for (int j = 0; j < 512; ++j) {
            assert(out[2*j] == 0);
            assert(std::abs(out[2*j+1] - (i == 3 ? -0.125f : 0.f)) < 1e-5);
        }
    }
    assert(p.peak && p.blocks == 2 && p.underruns == 1 && !ring.drops);
}

// The player can resume immediately, or stay paused while the headset
// reconnects. Only the last HAL client stopping causes a new StartIO epoch.
enum class Resume { immediate, paused, restarted };

static void wirelessReconnect(int rate, bool bypass, Resume resume) {
    Ring ring{};
    ring.player = 1;
    ring.restart();
    Renderer p;
    p.ring = &ring;
    p.rate = rate;
    if (resume == Resume::immediate) p.rate = rate == 44100 ? 48000 : 44100;
    p.enabled = !bypass;
    // Half gain in both channels, another half at DC on the right when wet.
    // The left low-pass also has a tail that must disappear on reconnection.
    constexpr double half = -6.020599913279624;
    assert(p.configure({half, 2, {{1, 500, half, 0.7071, true, 2},
                                  {3, 100, 0, 0.7071, true, 1}}}));
    std::vector<float> packet(512*2, 0.25f), out(1440*2);
    for (int i = 0; i < 6; ++i) {
        ring.write(packet.data(), 512);
        p.render(out.data(), 512);
    }
    assert(p.blocks && p.peak && ring.read != ring.written);
    const auto initial = p.blocks.load();
    p.reopen(rate);
    assert(p.rate == rate && !p.peak && ring.read == ring.written);

    // Physical callbacks continue for four seconds with no music. No old
    // frames or filter tails may leak, and silence must not count as playback.
    const int pauseFrames = rate / 50;
    const int callbacks = resume == Resume::immediate ? 1 : 200;
    for (int n = 0; n < callbacks; ++n) {
        std::fill_n(out.data(), pauseFrames * 2, 1.0f);
        p.render(out.data(), pauseFrames);
        for (int i = 0; i < pauseFrames * 2; ++i) assert(out[i] == 0);
        assert(!p.peak && p.blocks == initial && !p.underruns);
    }
    if (resume == Resume::restarted) {
        ring.write(packet.data(), 512); // Last packet from the previous epoch.
        ring.restart();
    }

    // Model 10–30 ms output requests with bounded scheduling jitter. The
    // independent 48 kHz producer still delivers packets of 512 frames.
    for (int i = 0; i < 512; ++i) {
        packet[2*i] = 0;
        packet[2*i+1] = -0.25f;
    }
    int source = 0, elapsed = 0;
    for (int n = 0; n < 300; ++n) {
        const int jitterMs = (n * 5) % 7 - 3;
        while (source <= (elapsed + jitterMs) * 48) {
            ring.write(packet.data(), 512);
            source += 512;
        }
        const int durationMs = 10 * (1 + n % 3);
        const int frames = durationMs * rate / 1000;
        p.render(out.data(), frames);
        elapsed += durationMs;
        for (int i = 0; i < frames; ++i) {
            assert(out[2*i] == 0);
            if (p.blocks > initial + 1)
                assert(std::abs(out[2*i+1] - (bypass ? -0.125 : -0.0625)) < 1e-5);
        }
    }
    assert(p.blocks > initial + 290 && p.peak && !p.underruns && !ring.drops);
}

// A constant input exposes each step of the stop fade. The right shelf
// also distinguishes releasing the filters from releasing the preamp.
static void stopRelease(int rate, bool bypass, bool boost) {
    Ring ring{};
    ring.player = 1;
    Renderer p;
    p.ring = &ring;
    p.rate = rate;
    p.enabled = !bypass;
    constexpr double halfDB = -6.020599913279624;
    assert(p.configure({boost ? -halfDB : halfDB, 1, {{1, 500, halfDB, 0.7071, true, 2}}}));
    const float gain = boost ? 2.0f : 0.5f;
    const float dry[] = {0.25f, -0.375f};
    const float wet[] = {dry[0] * gain, dry[1] * gain * (bypass ? 1.0f : 0.5f)};
    const int frames = rate / 100;
    std::vector<float> packet(480*2), out(frames*2);
    for (int i = 0; i < 480*2; ++i) packet[i] = dry[i%2];
    auto render = [&] {
        ring.write(packet.data(), 480);
        p.render(out.data(), frames);
    };
    for (int i = 0; i < 16; ++i) render();
    assert(p.blocks && !p.releaseFinished());
    float previous[] = {out[2*frames-2], out[2*frames-1]};
    p.beginRelease();
    assert(!p.releaseFinished());
    for (int block = 0; block < 110; ++block) {
        render();
        if (block < 90) assert(!p.releaseFinished());
        if (block >= 91) assert(p.releaseFinished());
        for (int i = 0; i < frames; ++i) {
            const double t = std::min(1.0, double(block*frames + i)/(0.9*rate));
            const double mix = t*t*(3 - 2*t);
            for (int ch = 0; ch < 2; ++ch) {
                const float value = out[2*i + ch];
                // Allow FIR lookahead (~2 ms), clock correction and rounding.
                const double expected = (1 - mix)*wet[ch] + mix*dry[ch];
                assert(std::abs(value - expected) < 0.003);
                assert(std::abs(value - previous[ch]) < 0.00003);
                if (p.releaseFinished()) assert(std::abs(value - dry[ch]) < 0.00001);
                previous[ch] = value;
            }
        }
    }
    assert(p.releaseFinished() && !p.underruns && !ring.drops);
}

static void stopWhilePaused(bool afterPlayback) {
    Ring ring{};
    ring.player = 1;
    Renderer p;
    p.ring = &ring;
    std::vector<float> packet(512*2, 0.25f), out(512*2);
    if (afterPlayback) {
        for (int i = 0; i < 8; ++i) {
            ring.write(packet.data(), 512);
            p.render(out.data(), 512);
        }
        assert(p.blocks);
    }
    p.beginRelease();
    for (int i = 0; i < 8 && !p.releaseFinished(); ++i) p.render(out.data(), 512);
    assert(p.releaseFinished() && out.back() == 0);
    // Even if a new stream starts before Player exits, only sanitized,
    // unity-gain samples should reach the FIR. No stale EQ history.
    ring.restart();
    for (int i = 0; i < 512; ++i) {
        packet[2*i] = 4;
        packet[2*i+1] = i%2 ? std::numeric_limits<float>::infinity()
                            : std::numeric_limits<float>::quiet_NaN();
    }
    for (int n = 0; n < 8; ++n) {
        ring.write(packet.data(), 512);
        p.render(out.data(), 512);
        assert(p.releaseFinished());
        for (int i = 0; i < 512; ++i) {
            assert(out[2*i+1] == 0);
            assert(std::abs(out[2*i] - (n < 3 ? 0 : 1)) < 0.00001);
        }
    }
}

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--soak")) {
        for (int rate : {44100,48000,88200,96000})
            for (int frames : {128,512,1024})
                for (int ppm : {-300,0,300})
                    trebleWithDrift(rate,frames,ppm,600);
        return 0;
    }
    if (argc != 1) return 2;
    underrunAndRecovery();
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
    for (auto rate : {44100,48000,88200,96000}) {
        stopRelease(rate, false, false);
        stopRelease(rate, true, false);
        stopRelease(rate, false, true);
        spectrum(rate);
        trebleWithDrift(rate,256,300,3);
        runDevice(rate, 128, -0.0003);
        runDevice(rate, 512, 0.0003);
        runDevice(rate, 1024, 0);
    }
    stopWhilePaused(false);
    stopWhilePaused(true);
    largeCallback(44100, 2048, 512);
    largeCallback(88200, 4096, 512);
    largeCallback(44100, 128, 2048);
    largeCallback(48000, 512, 4096, true);
    for (int rate : {44100, 48000}) {
        for (auto resume : {Resume::immediate, Resume::paused, Resume::restarted}) {
            wirelessReconnect(rate, false, resume);
            wirelessReconnect(rate, true, resume);
        }
    }
}

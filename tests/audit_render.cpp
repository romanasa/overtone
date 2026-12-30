// Offline digital audit from 48 kHz interleaved floats through the production
// Ring, Equalizer and Renderer. No Core Audio devices or hardware gain.
#include "../src/audio/Ring.h"
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace heq;
using Samples = std::vector<float>;
using Complex = std::complex<double>;
constexpr double tau = 6.283185307179586;
constexpr int sourceRate = 48000;
constexpr int tones[] = {41, 997, 5111, 12777, 19997};

static void require(bool ok, const char* stage) {
    if (!ok) {
        std::fprintf(stderr, "FAIL audit_render: %s\n", stage);
        std::exit(1);
    }
}

static double db(double x) { return 20 * std::log10(std::max(x, 1e-20)); }

enum class Probe { Multitone, Sweep, Sine, Rejection, Pilot };

// One coherent second plus 20 ms guard intervals. Evaluate the continuous
// signal independently on each sample grid. Never resample the reference.
static double signal(Probe probe, double t, int rate) {
    if (probe == Probe::Multitone) {
        double y = 0;
        for (int f : tones) y += 0.1 * std::sin(tau*f*t);
        return y;
    }
    if (probe == Probe::Sweep) return 0.8 * std::sin(tau * t * (20 + 9990*t));
    int hz = 997;
    if (probe == Probe::Rejection)
        hz = rate < sourceRate ? 23000 : (rate == sourceRate ? 23970 : 19997);
    return 0.8 * std::sin(tau*hz*t);
}

static Samples render(int rate, Probe probe, double scale, bool bypass, bool fixed = false) {
    Ring ring{};
    ring.player = 1;
    ring.restart();
    Renderer renderer;
    renderer.ring = &ring;
    renderer.rate = rate;
    renderer.enabled = !bypass;
    // Exercise real bypass with a non-flat filter, always at 0 dB preamp.
    EQConfig cfg{};
    if (bypass) cfg = {0, 1, {{0, 997, -12, 1, true, 0}}};
    Equalizer isolated;
    require(renderer.configure(cfg) && isolated.configure(cfg), "configure");
    isolated.reset(!bypass);

    const int block = fixed ? 256 : rate/100;
    Samples output(2 * block * ((13*rate/10 + block - 1)/block));
    float input[2*1024];
    int source = 0;
    for (int n = 0; n < int(output.size())/2; n += block) {
        // For spectral measurements prime in four writes, then refill to the
        // exact target each callback. This holds the clock correction at zero.
        // A separate 256-frame experiment lets the servo run freely at 48 kHz.
        const int queued = int(ring.written - ring.read);
        const int count = fixed ? 256 : (renderer.blocks ? 2048 - queued : 512);
        require(count > 0 && count <= 1024, "refill");
        for (int i = 0; i < count; ++i, ++source) {
            float l = 0, r = 0;
            if (probe == Probe::Pilot) {
                const double angle = tau*3000*source/sourceRate;
                l = float(0.5 * std::cos(angle));
                r = float(0.5 * std::sin(angle));
            } else if (source == sourceRate/100 || source == 119*sourceRate/100) {
                l = 0.75f;
            } else if (source >= 8*sourceRate/100 && source < 112*sourceRate/100) {
                const double t = double(source-sourceRate/10)/sourceRate;
                (probe == Probe::Sweep ? r : l) = float(scale * signal(probe,t,rate));
            }
            input[2*i] = l;
            input[2*i+1] = r;
            isolated.process(l,r);
            require(!std::memcmp(&l, input+2*i, sizeof(float)) &&
                    !std::memcmp(&r, input+2*i+1, sizeof(float)), "neutral or bypass DSP bits");
        }
        const uint32_t w = ring.written;
        ring.write(input, count);
        for (int i = 0; i < count; ++i)
            require(!std::memcmp(&ring.samples[(w+i)%capacity], input+2*i, sizeof(Frame)), "Ring bits");
        renderer.render(output.data()+2*n, block);
    }
    require(renderer.blocks && !renderer.underruns && !ring.drops, "transport");
    for (float x : output) require(std::isfinite(x) && std::abs(x) < 1, "non-finite or clipped");
    return output;
}

static int delay(const Samples& out, int marker, int rate) {
    int best = marker;
    for (int i = marker; i < marker + rate/15; ++i)
        if (std::abs(out[2*i]) > std::abs(out[2*best])) best = i;
    require(std::abs(out[2*best]) > 0.35, "missing impulse");
    return best - marker;
}

// Simulate independent 512-frame HAL bursts and a physical callback of
// either 256 frames or 10 ms. Include startup and reopening a live session
// without a HAL restart, so stale buffered audio would move the impulses.
static void reopenLatency() {
    Ring ring{};
    ring.player = 1;
    ring.restart();
    Renderer renderer;
    renderer.ring = &ring;
    require(renderer.configure(EQConfig{}), "latency config");
    constexpr int burst = 512;
    for (int rate : {48000,44100,96000,88200}) {
        for (int block : {256,rate/100}) {
            renderer.reopen(rate);
            const int first = rate/10, last = first + 2*rate;
            Samples out(2 * block * ((last + rate/10 + block - 1) / block));
            float in[2*burst]{};
            int source = 0;
            for (int n = 0; n < int(out.size())/2; n += block) {
                while (int64_t(source)*rate <= int64_t(n)*sourceRate) {
                    for (int j = 0; j < burst; ++j, ++source)
                        in[2*j] = (source == sourceRate/10 || source == 21*sourceRate/10) ? 0.75f : 0;
                    ring.write(in,burst);
                }
                renderer.render(out.data()+2*n,block);
            }
            const int a = delay(out,first,rate), b = delay(out,last,rate);
            std::printf("  512 -> %d frames at %d Hz, model delay %.2f -> %.2f ms\n",
                        block,rate,1e3*a/rate,1e3*b/rate);
            require(a <= 0.045 * rate && b <= 0.045 * rate &&
                    std::abs(a-b) <= 0.003 * rate, "latency or drift after reopen");
            for (size_t i = 1; i < out.size(); i += 2)
                require(out[i] == 0, "audio from previous output survived reopen");
            require(!ring.drops && !renderer.underruns, "missing audio during latency probe");
            // Mark pending audio from the old device in the other ear.
            in[1] = 0.5f;
            ring.write(in,burst);
        }
    }
}

// In-phase and quadrature coefficients with respect to a sine. Restrict
// measurements to integer-Hz bins so no analysis window is necessary.
static Complex bin(const Samples& mono, int hz) {
    Complex acc{};
    const double step = tau*hz/mono.size();
    for (size_t i = 0; i < mono.size(); ++i)
        acc += double(mono[i]) * Complex(std::sin(step*i), std::cos(step*i));
    return acc * (2.0/mono.size());
}

struct Capture {
    Samples mono;
    int lag;
};

static Capture capture(int rate, Probe probe, double scale = 1, bool fixed = false) {
    const auto out = render(rate, probe, scale, false, fixed);
    const auto bypass = render(rate, probe, scale, true, fixed);
    require(!std::memcmp(out.data(), bypass.data(), out.size()*sizeof(float)), "neutral != bypass");
    const int first = delay(out, rate/100, rate);
    const int last = delay(out, 119*rate/100, rate);
    if (fixed) std::printf("  fixed 256 frames: delay %d -> %d frames\n", first, last);
    else require(first == 3*rate/100 && last == first, "impulse alignment");
    for (int i = rate/25; i < 7*rate/100; ++i)
        require(out[2*(i+first)] == 0 && out[2*(i+first)+1] == 0, "digital silence");

    const int ch = probe == Probe::Sweep ? 1 : 0;
    Capture result{Samples(rate), first};
    for (int i = 0; i < rate; ++i) {
        const int offset = 2 * (i + first + rate/10);
        result.mono[i] = out[offset+ch];
        require(out[offset+1-ch] == 0, "crosstalk");
    }
    return result;
}

static void compare(int rate, Probe probe, double scale, bool fixed = false) {
    const auto [out, lag] = capture(rate, probe, scale, fixed);
    // With a free servo, calibrate timing on an independent quadrature pilot
    // under identical I/O. A fixed delay alone cannot null asynchronous clocks.
    const auto pilot = fixed ? render(rate, Probe::Pilot, 1, false, true) : Samples{};
    double error = 0, power = 0, peak = 0;
    int different = 0;
    for (int i = 0; i < rate; ++i) {
        double t = double(i)/rate;
        if (fixed) {
            const int k = 2 * (i + lag + rate/10);
            const double w = tau*3000;
            const double delta = std::remainder(std::atan2(double(pilot[k+1]),double(pilot[k])) - w*t, tau) / w;
            require(std::abs(delta * rate) < 6, "pilot ambiguity");
            t += delta;
        }
        const float ref = float(scale * signal(probe,t,rate));
        const double diff = double(out[i]) - ref;
        different += std::memcmp(&ref,&out[i],sizeof(float)) != 0;
        error += diff*diff;
        power += double(ref)*ref;
        peak = std::max(peak, std::abs(diff));
    }
    const double rms = std::sqrt(error/rate);
    const double relative = std::sqrt(error/power);
    const char *name = fixed ? "pilot" : probe == Probe::Sweep ? "sweep" : "multitone";
    std::printf("  %s x%.3f: RMS %.2f dBFS, peak %.2f dBFS, relative %.2f dB, different %d/%d\n",
                name, scale, db(rms), db(peak), db(relative), different, rate);
    require(relative < 1e-5 && peak < 1e-5*scale, "reference residual");
    if (probe == Probe::Multitone && !fixed) {
        double gain = 0, phase = 0;
        for (int hz : tones) {
            const auto z = bin(out,hz)/(0.1*scale);
            gain = std::max(gain,std::abs(db(std::abs(z))));
            phase = std::max(phase,std::abs(std::arg(z)));
        }
        std::printf("  five bins: max gain error %.7f dB, max phase error %.3g rad\n", gain, phase);
        require(gain < 0.0001 && phase < 1e-5, "gain or phase");
    }
}

static void spectrum(int rate) {
    const auto out = capture(rate,Probe::Sine).mono;
    const auto fundamental = bin(out,997);
    double harmonics = 0, residue = 0;
    for (int n = 2; n <= 10; ++n) harmonics += std::norm(bin(out,n*997));
    for (int i = 0; i < rate; ++i) {
        const double angle = tau*997*i/rate;
        const double residual = out[i] - fundamental.real()*std::sin(angle) - fundamental.imag()*std::cos(angle);
        residue += residual*residual;
    }
    const double thd = std::sqrt(harmonics/std::norm(fundamental));
    const double thdn = std::sqrt((2*residue/rate)/std::norm(fundamental));
    std::printf("  997 Hz: THD(2-10) %.2f dB, THD+N %.2f dB\n",db(thd),db(thdn));
    require(std::abs(std::abs(fundamental)-0.8) < 1e-5 && thd < 1e-5 && thdn < 1e-5, "distortion");

    // 23 kHz folds to 21.1 kHz on downsampling. On upsampling the lower
    // image of 19,997 Hz is at 28,003 Hz. At unity rate test the stopband.
    const auto rejected = capture(rate,Probe::Rejection).mono;
    const int hz = rate < sourceRate ? 21100 : (rate == sourceRate ? 23970 : 28003);
    const double leak = std::abs(bin(rejected,hz))/0.8;
    std::printf("  %s at %d Hz: %.2f dB relative to input\n",
                rate < sourceRate ? "alias" : rate == sourceRate ? "stopband" : "image",hz,db(leak));
    require(leak < 1e-5, "rejection");
}

int main() {
    for (int rate : {44100,48000,88200,96000}) {
        std::printf("48000 -> %d Hz\n",rate);
        for (double scale : {1.0,0.001}) {
            compare(rate,Probe::Multitone,scale);
            compare(rate,Probe::Sweep,scale);
        }
        spectrum(rate);
    }
    compare(48000, Probe::Multitone, 1, true);
    reopenLatency();
    std::puts("PASS audit_render: neutral == bypass, exact Ring and DSP, zero crosstalk and silence");
}

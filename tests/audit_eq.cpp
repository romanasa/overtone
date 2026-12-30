// Measure the real EQ before device-rate conversion. No Core Audio or audio I/O.
#include "../src/audio/DSP.h"
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using Complex = std::complex<double>;
constexpr double pi = 3.141592653589793;
constexpr int rate = 48000; // Renderer processes each *source* frame here.
constexpr EQConfig profile{-9.5, 7, {
    {1, 105, 6, 0.71, true, 0}, {0, 3100, 3.4, 1.8, true, 1},
    {2, 9000, -4, 0.8, true, 2}, {3, 18000, 0, 0.75, true, 1},
    {4, 30, 0, 0.71, true, 2}, {5, 4700, 0, 2.7, true, 0},
    {0, 997, 18, 1, false, 0}
}};

void require(bool ok, const char* reason) {
    if (!ok) {
        std::fprintf(stderr, "EQ audit failed: %s\n", reason);
        std::exit(1);
    }
}
double gain(double db) { return std::pow(10.0, db / 20); }
double db(double ratio) { return 20 * std::log10(ratio); }

// Analog RBJ prototypes after bilinear frequency warping. This oracle does
// not share coefficients, the recurrence, or the graph's magnitude code.
Complex reference(const EQConfig& cfg, int channel, int hz) {
    Complex h = gain(cfg.preamp);
    for (int n = 0; n < cfg.count; ++n) {
        const auto& b = cfg.bands[n];
        if (!b.enabled || (b.channel && b.channel != channel)) continue;
        const Complex s(0, std::tan(pi * hz / rate) / std::tan(pi * b.hz / rate));
        const Complex d = s / b.q, k = 1.0 + s*s;
        const double a = gain(b.db / 2);
        const Complex low = s*s + std::sqrt(a)*d + a, high = a*s*s + std::sqrt(a)*d + 1.0;
        switch (b.type) {
        case 0: h *= (k + a*d) / (k + d/a); break;
        case 1: h *= a * low / high; break;
        case 2: h *= a * high / low; break;
        case 3: h /= k + d; break;
        case 4: h *= s*s / (k + d); break;
        case 5: h *= k / (k + d); break;
        default: require(false, "unknown filter");
        }
    }
    return h;
}

double process(Equalizer& eq, int channel, double x) {
    float l = channel == 1 ? float(x) : 0, r = channel == 2 ? float(x) : 0;
    eq.process(l, r);
    require((channel == 1 ? r : l) == 0, "leakage to the silent channel");
    return channel == 1 ? l : r;
}

// One coherent second per bin. Reuse the phasors by indexing modulo rate.
// The residual includes float input quantization, harmonics, DC and noise.
void sweep(bool enabled, int inputDB) {
    double worstGain = 0, worstPhase = 0, worstTHD = 0, worstResidual = 0;
    const double amplitude = gain(inputDB);
    std::vector<Complex> cycle(rate);
    std::vector<double> y(rate);
    for (int hz : {20, 53, 105, 250, 510, 997, 3100, 4290, 5100, 9000, 11999, 18000, 20000}) {
        for (int i = 0; i < rate; ++i) cycle[i] = std::polar(1.0, 2*pi * ((i*hz) % rate) / rate);
        for (int channel : {1, 2}) {
            Equalizer eq;
            require(eq.configure(profile), "profile rejected");
            eq.reset(enabled);
            require(process(eq, channel, 0) == 0, "nonzero output on silence");
            for (int i = 0; i < rate; ++i) process(eq, channel, amplitude * cycle[i].real());
            for (int i = 0; i < rate; ++i) {
                y[i] = process(eq, channel, amplitude * cycle[i].real());
                require(std::abs(y[i]) < 1, "unexpected clipping or invalid output");
            }
            auto bin = [&](int harmonic) {
                Complex sum{};
                for (int i = 0; i < rate; ++i) sum += y[i] * std::conj(cycle[(i*harmonic) % rate]);
                return sum * (2.0 / rate);
            };
            const Complex fundamental = bin(1);
            const Complex target = enabled ? reference(profile, channel, hz) : gain(profile.preamp);
            const Complex ratio = fundamental / (amplitude * target);
            require(std::isfinite(std::abs(ratio)) && std::abs(ratio) > 0, "invalid transfer");
            worstGain = std::max(worstGain, std::abs(db(std::abs(ratio))));
            worstPhase = std::max(worstPhase, std::abs(std::arg(ratio)) * 180 / pi);
            double harmonics = 0, residual = 0;
            for (int h = 2; h <= 5 && h*hz < rate/2; ++h) harmonics += std::norm(bin(h));
            for (int i = 0; i < rate; ++i) {
                double e = y[i] - (fundamental * cycle[i]).real();
                residual += e*e;
            }
            worstTHD = std::max(worstTHD, std::sqrt(harmonics / std::norm(fundamental)));
            worstResidual = std::max(worstResidual, std::sqrt(2 * residual / rate / std::norm(fundamental)));
        }
    }
    std::printf("%s %d dBFS peak: max gain error %.3g dB, phase %.3g deg, "
                "THD (H2-H5 below Nyquist) %.1f dBc, residual %.1f dBc\n",
                enabled ? "EQ" : "Bypass", inputDB, worstGain, worstPhase, db(worstTHD), db(worstResidual));
    require(worstGain < 1e-4 && worstPhase < 1e-3, "gain or phase");
    require(db(worstTHD) < -120 && db(worstResidual) < -120, "harmonics or residual");
}

void transitions() {
    Equalizer eq;
    require(eq.configure(profile), "profile rejected");
    constexpr int hz = 997, fade = 960;
    const Complex active = reference(profile, 1, hz), dry = gain(profile.preamp);
    const auto tone = [](int i) { return std::polar(0.8, 2*pi * ((i*hz) % rate) / rate); };
    for (int i = 0; i < rate; ++i) process(eq, 1, tone(i).real());
    EQConfig quieter = profile;
    quieter.preamp -= 6;
    double error = 0;
    const Complex target[] = {active, dry, active, active * gain(-6)};
    for (int n = 0; n < 3; ++n) {
        if (n == 2) require(eq.configure(quieter), "preamp edit rejected");
        else eq.setEnabled(n == 1);
        for (int i = 0; i < fade; ++i) {
            const Complex x = tone(n*fade + i);
            const double t = double(i+1) / fade;
            const double expected = (x * ((1-t)*target[n] + t*target[n+1])).real();
            error = std::max(error, std::abs(process(eq, 1, x.real()) - expected));
        }
    }
    std::printf("Bypass, enable and preamp edit: max 20 ms fade error %.1f dBFS\n", db(error));
    require(error < 1e-6, "transition");
}

void headroom() {
    // At Fs/4 the samples +/-0.9 represent a sinusoid with its maxima halfway
    // between samples. A sample clamp cannot guarantee an intersample ceiling.
    EQConfig cfg{0, 1, {{0, 12000, 9, 1, true, 0}}};
    for (bool protect : {false, true}) {
        if (protect) cfg.preamp = autoPreamp(cfg);
        Equalizer eq;
        require(eq.configure(cfg), "peak profile rejected");
        double peak = 0, period[4]{};
        for (int i = 0; i < rate; ++i) {
            double y = process(eq, 1, (i % 4 < 2) ? 0.9 : -0.9);
            if (i >= rate/2) peak = std::max(peak, std::abs(y));
            period[i % 4] = y;
        }
        if (!protect) require(peak == 1, "unprotected overload should clamp");
        else {
            require(std::abs(db(peak/0.9) + 0.5) < 1e-4, "automatic preamp margin");
            // Recover both quadratures of this particular steady sinusoid.
            const double amplitude = std::hypot(period[0]-period[2], period[1]-period[3]) / 2;
            require(std::abs(db(amplitude/(0.9*std::sqrt(2.0))) + 0.5) < 1e-4, "intersample amplitude");
            std::printf("12 kHz, auto-preamp %.3f dB: sample peak %.3f dBFS, sine peak %.3f dBFS (input %.3f)\n",
                        cfg.preamp, db(peak), db(amplitude), db(0.9*std::sqrt(2.0)));
        }
    }
}
} // namespace

int main() {
    for (int level : {-1, -90}) for (bool enabled : {true, false}) sweep(enabled, level);
    transitions();
    headroom();
}

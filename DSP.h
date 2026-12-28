#pragma once

#include <algorithm>
#include <cmath>

// One instance per 48 kHz stereo stream. Only the render thread touches it.
class Equalizer {
    // RBJ high shelf, 1000 Hz, -18 dB, Q = 1/sqrt(2), normalized by a0.
    // Fixed coefficients keep construction and rendering free of setup work.
    static constexpr double b0 = 0.13911423469529496;
    static constexpr double b1 = -0.23538156854036105;
    static constexpr double b2 = 0.10203701185953105;
    static constexpr double a1 = -1.8897325100065296;
    static constexpr double a2 = 0.8955021880209945;
    static constexpr int fadeFrames = 960; // 20 ms
    static constexpr double gain = 0.5;    // -6.02 dB, including bypass

    struct Channel {
        double z1 = 0.0, z2 = 0.0;

        float render(float input, double wet) noexcept {
            const double x = std::isfinite(input) ? std::clamp(double(input), -2.0, 2.0) : 0.0;
            // Transposed direct form II. Keep the filter warm in bypass.
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (std::abs(z1) < 1e-30 && std::abs(z2) < 1e-30) z1 = z2 = 0.0;
            const double out = gain * (x + wet * (y - x));
            return static_cast<float>(std::clamp(out, -1.0, 1.0));
        }
    };

    Channel left_, right_;
    int mix_ = fadeFrames;
    bool enabled_ = true;

public:
    Equalizer() noexcept = default;

    void setEnabled(bool enabled) noexcept { enabled_ = enabled; }

    void process(float& left, float& right) noexcept {
        if (enabled_ && mix_ < fadeFrames) ++mix_;
        if (!enabled_ && mix_ > 0) --mix_;
        const double wet = mix_ * (1.0 / fadeFrames);
        left = left_.render(left, wet);
        right = right_.render(right, wet);
    }
};

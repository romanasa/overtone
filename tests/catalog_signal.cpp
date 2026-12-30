// Offline PCM source for compare_catalog.py. Write raw output to a pipe only.
#include "LiveProtocol.h"
#include "Ring.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <unistd.h>

using namespace heq;

int main() {
    if (isatty(fileno(stdout))) return 1;
    // Independent deterministic stereo inputs, including a silent tail.
    constexpr int frames = 256;
    constexpr int sourceBlocks = 48;
    float input[sourceBlocks][frames * 2]{};
    uint32_t seed = 1234567;
    for (int i = 0; i < 24; ++i) {
        for (float& sample : input[i]) {
            seed = seed * 1664525u + 1013904223u;
            sample = (int(seed >> 16) - 32768) / 524288.f;
        }
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        line += '\n';
        LiveCommands commands;
        if (!commands.feed(line.data(), line.size()) || !commands.pending || !commands.enabled) return 2;
        for (const int rate : {44100, 48000, 88200, 96000}) {
            Ring ring{};
            ring.player = 1;
            ring.restart();
            Renderer renderer;
            renderer.ring = &ring;
            renderer.reopen(rate);
            if (!renderer.configure(commands.config)) return 3;
            int phase = 0, next = 0;
            double power[2]{};
            while (renderer.blocks < 32) {
                phase += 48000;
                while (phase >= rate) {
                    if (next >= sourceBlocks) return 4;
                    ring.write(input[next++], frames);
                    phase -= rate;
                }
                float out[frames * 2];
                renderer.render(out, frames);
                if (renderer.underruns || ring.drops) return 5;
                if (!renderer.blocks) continue;
                for (int i = 0; i < frames * 2; ++i) power[i % 2] += out[i] * out[i];
                if (std::fwrite(out, sizeof(out), 1, stdout) != 1) return 6;
            }
            for (double p : power) if (!std::isfinite(p) || p <= 0) return 7;
        }
    }
    return std::cin.bad() || std::fflush(stdout) != 0;
}

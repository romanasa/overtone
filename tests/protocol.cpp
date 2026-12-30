#include "../src/audio/LiveProtocol.h"
#include <cassert>

int main() {
    using heq::LiveCommands;
    using namespace std::chrono_literals;
    assert(heq::watchdogTimeout(50ms - 1us) == 50);
    assert(heq::watchdogTimeout(125ms) == 125);
    assert(heq::watchdogTimeout(249ms + 1us) == 250);
    assert(heq::watchdogTimeout(-1ms) == 1);
    auto send = [](LiveCommands& c, const std::string& s) { return c.feed(s.data(), s.size()); };
    for (auto invalid : {
        "meter 0\n", "meter 1\n",
        "quit-paused\n", "test\n", "test 1\n", "test 0\n", "CONFIG 1 0 0\n", "config 2 0 0\n", "config 0 0 -1\n",
        "config 1 0 33\n", "config 1 -3 1 0 100 4 1 1\n", "config 1 nan 0\n",
        "config 1 1e999 0\n", "config 1 -1,3 0\n", "config 1 -3 0 extra\n",
        "config 1 0 1 0 90+2 0.7 1 0\n", "config 1 0 1 0 90 1 0.7 0 3\n",
        "config 1 0 1 0 90 1 0.7 2 0\n", "config 1 0 1 9 1200 -2 0.71 1 1\n"
    }) {
        LiveCommands c;
        assert(!send(c, invalid) && !c.received && !c.pending);
    }
    LiveCommands c;
    assert(send(c, "config 1 -6.5 1 0 123") && !c.received);
    assert(send(c, ".5 -1.2 0.71 1 2\r\n"));
    assert(c.pending && c.enabled && c.config.count == 1 && c.config.preamp == -6.5);
    assert(c.config.bands[0].hz == 123.5 && c.config.bands[0].channel == 2);
    assert(send(c, "config 1 0 0\nconfig 0 -2.5 0\ntest\ninvalid\n"));
    assert(c.toggleTest && !c.enabled && c.config.count == 0 && c.config.preamp == -2.5);
    assert(send(c, std::string(20000, 'a') + "\n"));
    assert(c.rejected == 2 && c.config.preamp == -2.5);
    std::string max = "config 1 -10 32";
    for (int i = 0; i < 32; ++i) max += " 0 1.5e3 -2 0.707 1 0";
    max += "\n";
    for (char ch : max) assert(c.feed(&ch, 1));
    assert(c.config.count == 32 && c.config.bands[31].hz == 1500);
    assert(send(c, "test\nquit\nconfig 1 0 0\n"));
    assert(!c.toggleTest && c.quit && !c.paused && c.config.count == 32);

    LiveCommands canceled, approved;
    assert(send(canceled, "config 1 0 0\nquit-paused 1\nquit\nquit-paused\n"));
    assert(canceled.quit && !canceled.paused && canceled.rejected == 1);
    assert(send(approved, "config 1 0 0\nquit-pau") && !approved.quit && !approved.paused);
    assert(send(approved, "sed\nquit\n") && approved.quit && approved.paused);

    LiveCommands tones;
    assert(send(tones, "config 1 0 0\ntest 0\ntest 0\n"));
    assert(!tones.consumeTestChange(false)); // Already stopped, e.g. after timeout.
    assert(send(tones, "test 1\ntest 1\r\n") && tones.consumeTestChange(false));
    assert(send(tones, "test 1\n") && !tones.consumeTestChange(true));
    assert(!tones.consumeTestChange(false)); // No replay after a Bluetooth wait.
    assert(send(tones, "test 0\n") && tones.consumeTestChange(true));
    assert(send(tones, "test\ntest 1\ntest\n") && !tones.consumeTestChange(false));
    assert(send(tones, "test 0\ntest 1\n") && tones.consumeTestChange(false));
    assert(send(tones, "test 0\ntest 1 junk\ntest -1\ntest 2\ntest on\n"));
    assert(tones.rejected == 4 && !tones.consumeTestChange(false));
    assert(send(tones, "test ") && !tones.consumeTestChange(false));
    assert(send(tones, "1\n") && tones.consumeTestChange(false));

    for (auto interval : {50ms, 125ms}) {
        LiveCommands meters, legacy, quiet;
        const auto start = std::chrono::steady_clock::time_point{};
        assert(send(legacy, "config 1 0 0\n"));
        assert(send(quiet, "config 1 0 0\n"));
        assert(quiet.takeMeterTick(start - interval, 300));
        assert(send(meters, "config 1 -6 0\nmeter 0\n"));
        assert(meters.pending && meters.enabled && meters.config.preamp == -6);
        meters.pending = false;
        for (auto t = 0ms; t < 1s; t += interval) {
            assert(legacy.takeMeterTick(start + t, 300));
            assert(meters.takeMeterTick(start + t, 300) == (t == 0ms || t == 500ms));
            assert(quiet.takeMeterTick(start + t, 0) == (t == 0ms || t == 500ms));
        }
        assert(quiet.takeMeterTick(start + 999ms, 1));
        assert(quiet.takeMeterTick(start + 1s, 0));
        assert(send(quiet, "meter 0\n"));
        assert(quiet.takeMeterTick(start + 1500ms, 0));
        assert(send(quiet, "meter 1\n"));
        assert(quiet.takeMeterTick(start + 1510ms, 0));
        assert(!quiet.takeMeterTick(start + 1520ms, 0));
        assert(send(meters, "meter 1 extra\nmeter 2\nmeter\nmeter on\nmeter "));
        assert(meters.rejected == 4 && !meters.takeMeterTick(start + 999ms, 300));
        assert(send(meters, "1\r\n") && meters.takeMeterTick(start + 999ms, 300));
        assert(meters.takeMeterTick(start + 1s, 300));
        assert(!meters.pending && !meters.consumeTestChange(false) && !meters.quit);
        assert(send(meters, "meter 0\nconfig 0 -2 0\nquit\n"));
        assert(meters.pending && !meters.enabled && meters.config.preamp == -2 && meters.quit);
    }
}

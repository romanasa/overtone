#include "../src/audio/Ring.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

namespace {
void near(double actual, double expected, double tolerance = 1e-5) {
    if (!(std::abs(actual - expected) < tolerance)) {
        std::fprintf(stderr, "Expected %.8f, got %.8f\n", expected, actual);
        assert(false);
    }
}

void validation() {
    Equalizer eq;
    EQConfig c{-40,1,{{0,5,-24,0.1,true,0}}};
    assert(validEQ(c));
    c = {12,1,{{5,22000,24,20,true,2}}};
    assert(validEQ(c));
    for (int index : {-1, 33}) {
        c.count = index;
        assert(!validEQ(c) && !eq.configure(c));
    }
    c.count = 1;
    auto& b = c.bands[0];
    b.type = 6; assert(!validEQ(c)); b.type = 0;
    b.channel = -1; assert(!validEQ(c)); b.channel = 1;
    b.q = 0; assert(!validEQ(c)); b.q = 1;
    b.db = -24.1; assert(!validEQ(c)); b.db = 1;
    b.hz = 22001; assert(!validEQ(c)); b.hz = 20000;
    c.preamp = 12.1; assert(!validEQ(c)); c.preamp = 0;
    for (auto v : {&b.db, &b.hz, &b.q, &c.preamp}) {
        const double saved = *v;
        *v = std::numeric_limits<double>::infinity(); assert(!validEQ(c));
        *v = std::numeric_limits<double>::quiet_NaN(); assert(!validEQ(c));
        *v = saved;
    }
    assert(validEQ(c));
}

void checkCurves() {
    const double q = std::sqrt(0.5);
    for (int type = 0; type < 6; ++type) {
        EQConfig c{-4, 1, {{type,1000,6,q,true,1}}};
        EQResponse graph(c);
        const double center[] = {6,3,3,-3.01029996,-3.01029996,-150};
        if (type == 5) assert(graph.db(1000,1) < -120);
        else near(graph.db(1000,1), center[type]-4);
        near(graph.db(1000,2), -4);
        for (int hz : {200,1000,3000,16000}) {
            // Use the actual stereo render kernel and compare steady sine RMS
            // with the graph, independent of block timing and device resampling.
            Equalizer eq;
            assert(eq.configure(c));
            double input = 0, output = 0;
            for (int i = 0; i < 9600; ++i) {
                float l = float(0.05 * std::sin(6.283185307179586 * hz * i / 48000));
                float r = l;
                eq.process(l,r);
                if (i >= 4800) { input += double(r)*r; output += double(l)*l; }
            }
            const double measured = 10*std::log10(output / input);
            if (type == 5 && hz == 1000) assert(measured < -110);
            else near(measured, graph.db(hz,1) - graph.db(hz,2), 0.001);
        }
    }
    EQConfig c{5, 4, {{1,105,6,0.71,true,0}, {0,105,-3,2,true,1},
                      {0,105,9,2,true,2}, {0,105,20,2,false,0}}};
    near(responseDB(c,105,1),5);
    near(responseDB(c,105,2),17);
    near(responseDB(c,0,1),11);
    c.count = 1; c.bands[0].type = 2;
    near(responseDB(c,24000,2),11);
    near(responseDB(c,0,2),5);

    // Independent reference: sine RMS from Equalizer APO's BiQuadFilter at
    // 48 kHz, shelves specified as LSC and HSC with explicit Q.
    const EQConfig reference{0,4,{{1,105,6,0.71,true,0}, {0,540,-1.7,2.24,true,0},
                                 {2,9000,3.1,0.8,true,0}, {0,5300,-4.6,4.3,true,0}}};
    near(responseDB(reference,20,1),5.992798);
    near(responseDB(reference,105,1),2.986035);
    near(responseDB(reference,1000,1),-0.191848);
    near(responseDB(reference,3370,1),-0.296090);
    near(responseDB(reference,11000,1),2.425284);
    near(autoPreamp(reference),-6.500052);
}

void headroom() {
    near(autoPreamp(EQConfig{}),0);
    EQConfig c{12, 2, {{0,21991,5,20,true,1}, {0,11,9,20,true,2}}};
    near(autoPreamp(c),-9.5,0.001);
    c.bands[1].enabled = false;
    near(autoPreamp(c),-5.5,0.001);
    c.bands[0].db = -6;
    near(autoPreamp(c),0);
    c.bands[0] = {2,19000,7,std::sqrt(0.5),true,0};
    near(autoPreamp(c),-7.5);
    c.bands[0] = {1,110,7,std::sqrt(0.5),true,0};
    near(autoPreamp(c),-7.5);
    c.count = 32;
    for (auto& band : c.bands) band = {0,21999,2,20,true,0};
    near(autoPreamp(c),-64.5,0.001);
}

void handoff() {
    Equalizer eq;
    assert(eq.configure(EQConfig{}));
    float l = 0.25f, r = -l;
    eq.process(l,r);
    near(l,0.25);
    const EQConfig quiet{-20,0,{}};
    assert(eq.configure(quiet));
    eq.setEnabled(false);
    for (int i = 1; i <= 960; ++i) {
        l = 0.25f; r = -l;
        eq.process(l,r);
        near(l, 0.25 - 0.225*i/960);
        near(l, -r);
        if (i == 100) assert(eq.configure(EQConfig{}));
        if (i == 200) assert(eq.configure(quiet));
    }
    for (int i = 0; i < 1000; ++i) {
        l = 0.25f; r = -l;
        eq.process(l,r);
        near(l,0.025);
    }
    // Bypass preserves preamp even after a virtual-device restart.
    heq::Renderer renderer;
    heq::Ring ring{};
    renderer.ring = &ring;
    renderer.enabled = false;
    EQConfig c{-20,1,{{1,200,15,1,true,0}}};
    assert(renderer.configure(c));
    ring.player = 1;
    float input[1024], block[512];
    std::fill_n(input,1024,0.25f);
    for (int cycle = 0; cycle < 2; ++cycle) {
        ring.restart();
        for (int packet = 0; packet < 4; ++packet) {
            ring.write(input,512);
            renderer.render(block,256);
            if (packet < 3) for (float v : block) near(v,0);
        }
        for (int i = 0; i < 512; ++i) near(block[i], 0.025);
    }

    // Repeated publication of the same profile must not reset a long tail.
    Equalizer original, edited;
    EQConfig resonant{0,1,{{0,40,12,12,true,0}}};
    assert(original.configure(resonant) && edited.configure(resonant));
    for (int i = 0; i < 9600; ++i) {
        if (i % 730 == 0) assert(edited.configure(resonant));
        float a = float(0.1*std::sin(i*6.283185307179586/1200)), b = a, x = 0, y = 0;
        original.process(a,x);
        edited.process(b,y);
        near(a,b,1e-6);
    }
}

// A change on just one ear must leave the other ear's filter tails intact.
// Include a stereo section after the unilateral one and change band indices.
void independentEdits() {
    for (int side : {1, 2}) {
        EQConfig profile{-12,3,{{0,180,6,1.5,true,side},
                                {0,40,12,12,true,0},
                                {1,120,-2,0.7,true,3-side}}};
        Equalizer original, edited;
        assert(original.configure(profile) && edited.configure(profile));
        double worst = 0;
        for (int i = 0; i < 24000; ++i) {
            if (i == 9600 || i == 14400 || i == 19200) {
                profile.bands[0].db = -3;
                profile.bands[0].enabled = i != 14400;
                assert(edited.configure(profile));
            }
            const float in = float(0.2 * std::sin(i*6.283185307179586/1200));
            float a = in, b = in, l = in, r = in;
            original.process(a,b);
            edited.process(l,r);
            worst = std::max(worst, std::abs(double(side == 1 ? b-r : a-l)));
        }
        near(worst,0,1e-7);
    }
}

void stress() {
    Equalizer eq;
    EQConfig c{12,32,{}};
    for (auto& band : c.bands) band = {1,5,24,20,true,0};
    assert(eq.configure(c));
    std::thread writer([&] {
        for (int n = 0; n < 2000; ++n) {
            for (auto& b : c.bands)
                b = {n%6, n&1 ? 5.0 : 22000.0, n&2 ? -24.0 : 24.0,
                      n&4 ? 0.1 : 20.0, true, 0};
            assert(eq.configure(c));
        }
    });
    for (int i = 0; i < 96000; ++i) {
        float l = i%13 ? 1.5f : std::numeric_limits<float>::infinity();
        float r = -l;
        if (!(i%4201)) eq.reset(true);
        eq.process(l,r);
        assert(std::isfinite(l) && std::abs(l) <= 1 && l == -r);
    }
    writer.join();
    assert(eq.configure(EQConfig{}));
    for (int i = 0; i < 2000; ++i) {
        float l = 0.125f, r = -l;
        eq.process(l,r);
        if (i == 1999) near(l,0.125);
    }
}
} // namespace

int main() {
    validation();
    checkCurves();
    headroom();
    handoff();
    independentEdits();
    stress();
}

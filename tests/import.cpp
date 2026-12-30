#include "../src/profiles/ImportParser.h"
#include <cassert>

static void checkSquiglinkFilters() {
    using namespace heqimport;
    const auto demo = squiglinkFilters("v2;0,0,1000,1,-3;1,1,105,0.707,5.5;0,0,0,0,0");
    assert(demo.bands.size() == 2 && demo.preamp == 0);
    assert(demo.bands[0].enabled && demo.bands[0].type == 0 && demo.bands[0].hz == 1000);
    assert(demo.bands[0].q == 1 && demo.bands[0].db == -3);
    assert(!demo.bands[1].enabled && demo.bands[1].type == 1 && demo.bands[1].hz == 105);
    assert(demo.bands[1].q == 0.707 && demo.bands[1].db == 5.5);

    // Two overlapping boosts need more headroom than the largest single boost.
    const auto boost = squiglinkFilters("v2;0,0,500,1,2;1,0,0,0,0;0,2,9000,0.71,0;0,0,500,1,3");
    assert(boost.bands.size() == 3 && std::abs(boost.preamp + 5.5) < 1e-5);
    assert(boost.bands[1].type == 2 && boost.bands[1].hz == 9000 && boost.bands[1].db == 0);
    assert(boost.bands[1].enabled && boost.bands[1].q == 0.71 && boost.bands[1].channel == 0);
    assert(squiglinkFilters("v2;1,1,5,0.1,-24;1,2,22000,20,24").preamp == 0);

    auto reject = [](const string &input) {
        try { squiglinkFilters(input); } catch (const std::invalid_argument &) { return; }
        assert(false);
    };
    const auto edge = squiglinkFilters("v2;0,1,105,0.707,24;0,1,105,0.707,15.5");
    assert(edge.preamp >= -40 && edge.preamp < -39.999999);
    reject("v2;0,1,105,0.707,24;0,1,105,0.707,15.501");
    string full = "v2;0,0,0,0,0";
    for (int i = 0; i < 32; ++i) full += ";1,0,1000,1,-1";
    assert(squiglinkFilters(full).bands.size() == 32);
    reject(full + ";1,0,1000,1,-1");
    for (auto bad : {"", "v2;", "v2;0,0,0,0,0", "v3;0,0,1000,1,1", "[]", "v2;0,0,500,1,24;0,0,500,1,24"})
        reject(bad);
    // A bad second row (even OFF) must invalidate the entire import.
    for (auto bad : {"", "1,0,1000,1", "1,0,1000,1,1,0", "2,0,1000,1,1", "0,3,500,1,1",
                     "1,0,0,1,0", "1,2,100,0,0", "1,0,0,0,1", "1,0,4,1,0", "0,2,22001,1,1",
                     "0,1,100,0.09,0", "1,0,100,21,0", "1,1,100,1,24.1", "0,0,100,1,-25",
                     "1,0,100,NaN,0", "0,0,100,1,Inf", "0,1,100,1,2foo", "0,0,100,1,2\n"})
        reject(string("v2;0,0,1000,1,-3;") + bad);
}

int main() {
    using namespace heqimport;
    checkSquiglinkFilters();
    const string tableText =
        "EQ setting for Example\n"
        "Filter Settings                Pre-gain to avoid clipping:\n"
        "Filter Type Frequency Gain Q-Factor BW / S      −6,0 dB\n"
        "Band 1 LOW_SHELF 105 Hz 5,5 dB 0,71 1,89 Adjust gain of band 2 to preference (warmth)\n"
        "Band 2 PEAK 400 Hz -2 dB 1,2 1,10\n"
        "Band 3 HIGH_SHELF 4400 Hz 0,5 dB 0,85\n"
        "Band 4 LOW_PASS 12500 Hz 0 dB 0,7 1,92\n"
        "Band 5\n";
    Profile p = table(tableText);
    assert(p.name == "Example" && p.preamp == -6 && p.bands.size() == 4);
    assert(p.bands[0].q == 0.71 && p.bands[0].type == 1);
    assert(p.bands[1].note == "warmth" && p.bands[3].type == 3);
    p.bands[0].channel = 1;
    p.bands[1].channel = 2;
    p.bands[2].enabled = false;
    p.bands.push_back({4, 20, 0, 0.55, true, 0, ""});
    p.bands.push_back({5, 7300, 0, 10, true, 0, ""});
    p.author = "Example";
    p.link = "https://example.com/eq";
    p.source = "OPRA";
    Profile copy = apo(exportAPO(p));
    assert(copy.source == p.source && copy.author == p.author && copy.link == p.link);
    assert(copy.license.find("CC BY-SA 4.0") != string::npos);
    assert(copy.preamp == p.preamp && copy.bands.size() == p.bands.size());
    for (size_t i = 0; i < p.bands.size(); ++i) {
        auto a = p.bands[i], b = copy.bands[i];
        assert(a.type == b.type && a.hz == b.hz && a.db == b.db && a.q == b.q);
        assert(a.channel == b.channel && a.enabled == b.enabled && a.note == b.note);
    }
    // Synthetic Squiglink Equalizer export, with one shared preamp.
    const auto squig = apo("Preamp: -5.4321 dB\r\n"
        "Filter 1: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.707107\r\n"
        "Filter 2: ON PK Fc 1000 Hz Gain -3 dB Q 1\r\n"
        "Filter 3: OFF HSC Fc 9000 Hz Gain 1.5 dB Q 0.71\r\n");
    assert(squig.bands.size() == 3 && squig.preamp == -5.4321 && squig.warning.empty());
    assert(squig.bands[0].type == 1 && squig.bands[0].hz == 105 && squig.bands[0].q == 0.707107);
    assert(squig.bands[1].type == 0 && squig.bands[1].enabled && squig.bands[1].db == -3);
    assert(squig.bands[2].type == 2 && !squig.bands[2].enabled && squig.bands[2].hz == 9000);
    auto shelves = apo("Filter 1: ON LS Fc 105 Hz Gain 6 dB Q 0.71\n"
                       "Filter 2: ON HSC Fc 10000 Hz Gain 1,5 dB Q 0,6\n");
    assert(shelves.bands[0].hz > 124 && shelves.bands[0].hz < 125);
    assert(shelves.bands[1].hz == 10000 && !shelves.warning.empty());
    p.note = "First\nInclude: unsafe.txt";
    assert(apo(exportAPO(p)).note == "First Include: unsafe.txt");
    for (auto bad : {"Include: x", "GraphicEQ: 20 1", "Preamp: 0 dB\nUnknown: x",
                     "Filter 1: ON PK Fc 440 Hz Gain 4 dB", "Filter: ON PK Fc 1 Hz Gain -1 dB Q 1",
                     "Channel: L\nPreamp: 1 dB", "Filter 1: OFF NONE", "Preamp: -44 dB",
                     "Channel: L\r\nPreamp: -4 dB\r\nFilter 1: ON PK Fc 100 Hz Gain 4 dB Q 1\r\n"
                     "Channel: R\r\nPreamp: -2 dB\r\nFilter 1: ON PK Fc 100 Hz Gain 2 dB Q 1\r\n"}) {
        bool rejected = false;
        try { apo(bad); } catch (const std::invalid_argument &) { rejected = true; }
        assert(rejected);
    }
    // A BW value to the right of the Q column must not become the Q.
    std::vector<Token> tokens = {
        {40, 48, 20, 5, "0,90"}, {2, 19, 20, 5, "Band 1 PEAK 105 Hz -3 dB"},
        {40, 46, 10, 5, "BW"}, {20, 30, 10, 5, "Q-Factor"}
    };
    bool missingQ = false;
    try { layout(tokens); } catch (const std::invalid_argument &) { missingQ = true; }
    assert(missingQ);
    for (auto bad : {"Band 6 PEAK 200 Hz 5 dB 1", "Band 7", "Band 6 UNKNOWN 500 Hz 2 dB 1"}) {
        bool rejected = false;
        try { table(tableText + bad); } catch (const std::invalid_argument &) { rejected = true; }
        assert(rejected);
    }
}

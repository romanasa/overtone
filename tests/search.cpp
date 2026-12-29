#include "../src/app/ProfileSearch.h"
#include <cassert>

using namespace heq::search;

int main() {
    // Input has already gone through Foundation case and punctuation folding.
    const Index library = {
        {Text(u"sennheiser hd650"), Text(u"harman target 10 band graphic eq")},
        {Text(u"sennheiser hd 600"), Text(u"harman target")},
        {Text(u"sennheiser hd600"), Text(u"harman target 5 band eq")},
        {Text(u"sony wf 1000xm4"), Text(u"usound target")},
        {Text(u"sony wh 1000xm5"), Text(u"harman target")},
        {Text(u"sony wh 1000xm4"), Text(u"harman target")},
        {Text(u"beyerdynamic dt1990"), Text(u"balanced earpads")},
        {Text(u"beyerdynamic dt990"), Text(u"harman target")},
        {Text(u"тест высоких частот"), Text(u"overtone")},
        {Text(u"bose quietcomfort ultra"), Text(u"harman target")},
    };
    auto expect = [&](std::u16string_view query, std::vector<size_t> expected) {
        assert(matches(library, Text(query)) == expected);
    };
    expect(u"  ", {0,1,2,3,4,5,6,7,8,9});
    expect(u"hd600", {1,2});
    expect(u"hd 600", {1,2});
    expect(u" hd600  senheiser  ", {1,2});
    expect(u"sennhieser hd600", {1,2});
    expect(u"sennhheiser hd600", {1,2});
    expect(u"snhsr hd600", {1,2});
    expect(u"5 band hd600", {2});
    expect(u"hd650 5 band", {});
    expect(u"hd601", {});
    expect(u"wh1000xm4", {5});
    expect(u"xm4 sony wh", {5});
    expect(u"sony xm4", {3,5});
    expect(u"990 dt", {7});
    expect(u"balanced dt1990", {6});
    expect(u"частот высоикх", {8});
    expect(u"bose quiet confort", {9});
    expect(u"unknown model", {});
    expect(std::u16string(4096,u'a'), {});

    const Index ranked = {
        {Text(u"apple airpds"), Text(u"")},
        {Text(u"apple airpods max"), Text(u"")},
        {Text(u"apple airpods"), Text(u"")},
        {Text(u"my profile"), Text(u"airpods")},
        {Text(u"airpods"), Text(u"")},
    };
    assert((matches(ranked,Text(u"airpods")) == std::vector<size_t>{4,2,1,3,0}));
    assert(matches({},Text(u"anything")).empty());
}

#include "../src/app/HeadphoneMatch.h"
#include <cassert>

using heq::search::Index;
using heq::search::Text;
using heq::suggest::headphones;

int main() {
    // App.mm folds case and punctuation for both catalog and device names.
    Index catalog = {
        {Text(u"без коррекции"), Text(u"")},
        {Text(u"тест высоких частот"), Text(u"")},
        {Text(u"sony wh 1000xm4"), Text(u"harman target")},
        {Text(u"sony wf 1000xm5"), Text(u"harman target")},
        {Text(u"sony wh 1000xm5"), Text(u"harman target")},
        {Text(u"sony wh 1000xm4"), Text(u"graphic eq")},
        {Text(u"sennheiser hd 600"), Text(u"harman target")},
        {Text(u"sennheiser hd600"), Text(u"graphic eq")},
        {Text(u"sennheiser hd600s"), Text(u"wh 1000xm5")},
        {Text(u"apple airpods max"), Text(u"harman target")},
        {Text(u"apple airpods pro 1st gen"), Text(u"harman target")},
        {Text(u"apple airpods"), Text(u"harman target")},
        {Text(u"ploopy headphones"), Text(u"")},
        {Text(u"unknown test 1"), Text(u"")},
        {Text(u"bose qc45"), Text(u"")},
    };
    auto expect = [&](std::u16string_view device, std::vector<size_t> expected) {
        assert(headphones(catalog, Text(device)) == expected);
    };
    expect(u"wh 1000xm5", {4});
    expect(u"wh 1000xm5+", {});
    expect(u"  sony   wh1000 xm 5 ", {4});
    expect(u"wh1000xm4", {2,5});
    expect(u"wf1000xm5", {3});
    expect(u"hd 600", {6,7});
    expect(u"sennheiser hd600", {6,7});
    expect(u"hd 600 s", {8});
    expect(u"airpods max", {9});
    expect(u"airpods pro 1st gen", {10});
    expect(u"qc45", {14});

    for (auto device : {u"", u"без коррекции", u"тест высоких частот", u"headphones",
                        u"bluetooth audio", u"test 1", u"sony", u"xm5", u"1000", u"1000xm5",
                        u"wh1000xm", u"wh1000xm50", u"wh1000xm5 pro", u"bose wh1000xm5",
                        u"sonny wh1000xm5", u"hd6000", u"hd601", u"airpods", u"airpods pro",
                        u"airpods pro 2", u"graphic eq"})
        expect(device, {});
    assert(headphones({}, Text(u"wh1000xm5")).empty());

    // Keep a few variants in catalog order. A conflicting manufacturer
    // after the display limit must still suppress a brandless suggestion.
    for (int i = 0; i < 3; ++i) catalog.push_back({Text(u"bose qc 45"), Text(u"")});
    expect(u"qc45", {14,15,16});
    catalog.push_back({Text(u"other qc45"), Text(u"")});
    expect(u"qc45", {});
    expect(u"bose qc45", {14,15,16});
    expect(u"other qc45", {18});
    catalog.push_back({Text(u"sennheiser cx 3.00"), Text(u"")});
    expect(u"cx300", {});
    expect(u"cx3.00", {19});
}

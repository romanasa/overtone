#include "../src/app/ReleaseVersion.h"
#include <cassert>
int main(){
    using overtone::releaseVersion;
    for(auto tag:{"", "x1.0.0", "1.0", "vv1.0.0", "1.0.0-rc", "1.0.0-beta.0", "01.0.0",
                  "1.0.0-beta.01", "1.0.1-beta.100000000000", "1.0.0-rc.1+build", "1.0.0/.."})
        assert(!releaseVersion(tag));
    auto prev=releaseVersion("v1.0.0-beta.5");
    assert(prev && prev==releaseVersion("1.0.0-beta.5"));
    for(auto s:{"v1.0.0-beta.10","v1.0.0-rc.1","v1.0.0-rc.2","v1.0.0","v1.0.1","v1.1.0-beta.1","v2.0.0"}){
        const auto next=releaseVersion(s);
        assert(next && prev<next);
        prev=next;
    }
}

#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace overtone {
// Tags are vMAJOR.MINOR.PATCH, optionally followed by -beta.N or -rc.N.
// Ignore malformed and unknown release channels.
using ReleaseVersion = std::array<int,5>;
inline std::optional<ReleaseVersion> releaseVersion(std::string_view s) {
    ReleaseVersion result{0,0,0,2,0};
    auto consume=[&](std::string_view token) {
        if(s.substr(0,token.size())!=token)return false;
        s.remove_prefix(token.size());
        return true;
    };
    auto number=[&](int& n){
        if(s.empty() || s.front()<'0' || s.front()>'9')return false;
        size_t digits=0;
        while(!s.empty() && s.front()>='0' && s.front()<='9'){
            if(++digits>6 || (digits>1 && !n))return false;
            n=n*10+(s.front()-'0');
            s.remove_prefix(1);
        }
        return true;
    };
    consume("v");
    if(!number(result[0]) || !consume(".") || !number(result[1]) ||
       !consume(".") || !number(result[2]))return {};
    if(s.empty())return result;
    if(consume("-beta."))result[3]=0;
    else if(consume("-rc."))result[3]=1;
    else return {};
    if(!number(result[4]) || !result[4] || !s.empty())return {};
    return result;
}
} // namespace overtone

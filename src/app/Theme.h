#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace heq::themes {
using Color=uint32_t;

// Defaults are the original Overtone colors. AppKit controls follow Aqua/Dark Aqua.
struct Theme {
    Color background=0x171E23,sidebar=0x11171B,plot=0x101619;
    Color foreground=0xF0F4F8,muted=0xABB6C2,accent=0x6EE4C2,right=0xFBBC7B;
    Color warning=0xFFBE78,peak=0xFF8669,meter=0x344148;
    Color row=0x1D262B,alternate=0x1A2227,selection=0x203C39;
    Color grid=0x263035,gridY=0x283239,zero=0x536068;
    Color node=0x162024,inactive=0x80909A,onAccent=0x0B1916;
    Color start=0x16785F,stop=0x3F5358;
    bool dark=true;
};

inline Color blend(Color from,Color to,double fraction) {
    Color result=0;
    for(int shift:{0,8,16}) {
        int a=(from>>shift)&255,b=(to>>shift)&255;
        result|=Color(std::lround(a+(b-a)*fraction))<<shift;
    }
    return result;
}

inline double luminance(Color color) {
    auto linear=[](int channel) {
        double v=channel/255.;
        return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);
    };
    return .2126*linear(color>>16)+.7152*linear((color>>8)&255)+.0722*linear(color&255);
}

inline double contrast(Color a,Color b) {
    double x=luminance(a),y=luminance(b);
    return (std::max(x,y)+.05)/(std::min(x,y)+.05);
}

inline Theme derive(Color bg,Color fg,Color accent,Color right,Color red) {
    Theme t;
    t.dark=contrast(bg,0)<contrast(bg,0xFFFFFF);
    Color ink=t.dark?0xFFFFFF:0,paper=t.dark?0:0xFFFFFF;
    t.background=bg;
    t.sidebar=blend(bg,paper,.22);
    t.plot=blend(bg,paper,.31);
    // Keep text readable even on a mid-gray theme with an invisible cursor.
    auto surface=[&](Color tint,double opacity) {
        Color c=blend(bg,tint,opacity);
        return contrast(c,ink)>=4.5?c:blend(bg,paper,opacity);
    };
    t.row=surface(ink,.05);
    t.alternate=surface(ink,.025);
    t.selection=surface(accent,.16);
    t.node=surface(ink,.03);
    Color worst=bg;
    for(auto c:{t.row,t.alternate,t.selection,t.node})
        if(contrast(c,ink)<contrast(worst,ink))worst=c;
    auto readable=[&](Color color) {
        for(int i=0;i<20;++i) {
            Color c=blend(color,ink,i*.05);
            if(contrast(c,worst)>=4.5)return c;
        }
        return ink;
    };
    t.foreground=readable(fg);
    t.muted=readable(blend(bg,t.foreground,.72));
    t.accent=readable(accent);
    t.right=readable(right);
    t.warning=readable(red);
    t.peak=t.warning;
    t.onAccent=paper;
    t.inactive=readable(blend(bg,t.foreground,.54));
    t.grid=t.gridY=blend(t.plot,t.foreground,.14);
    t.zero=blend(t.plot,t.foreground,.37);
    t.meter=blend(bg,t.foreground,.2);
    t.start=blend(t.accent,0,.34);
    t.stop=blend(t.muted,0,.45);
    return t;
}

// Overtone adaptations of the named palettes. Columns: background, text,
// first curve, second curve, warning. No terminal settings are applied.
struct Preset { const char *name; Color bg,fg,accent,right,red; };
inline constexpr Preset presets[]={
    {"Catppuccin Mocha",0x1E1E2E,0xCDD6F4,0xCBA6F7,0xFAB387,0xF38BA8},
    {"Dracula",0x282A36,0xF8F8F2,0x50FA7B,0xFFB86C,0xFF5555},
    {"Gruvbox Dark",0x282828,0xEBDBB2,0xB8BB26,0xFABD2F,0xFB4934},
    {"Nord",0x2E3440,0xD8DEE9,0x88C0D0,0xEBCB8B,0xBF616A},
    {"Solarized Dark",0x002B36,0x839496,0x2AA198,0xB58900,0xDC322F},
    {"TokyoNight",0x1A1B26,0xC0CAF5,0x7AA2F7,0xE0AF68,0xF7768E},
    {"Catppuccin Latte",0xEFF1F5,0x4C4F69,0x8839EF,0xDF8E1D,0xD20F39},
    {"Gruvbox Light",0xFBF1C7,0x3C3836,0x79740E,0xAF3A03,0x9D0006},
    {"Solarized Light",0xFDF6E3,0x657B83,0x268BD2,0xB58900,0xDC322F},
};

inline std::string_view trim(std::string_view s) {
    constexpr auto spaces=" \t\r";
    auto begin=s.find_first_not_of(spaces);
    if(begin==s.npos)return {};
    return s.substr(begin,s.find_last_not_of(spaces)-begin+1);
}

inline std::optional<Color> parseColor(std::string_view s) {
    s=trim(s);
    if(!s.empty() && s.front()=='#')s.remove_prefix(1);
    if(s.size()!=6)return {};
    Color color=0;
    for(char c:s) {
        color*=16;
        if(c>='0' && c<='9')color+=c-'0';
        else if(c>='a' && c<='f')color+=c-'a'+10;
        else if(c>='A' && c<='F')color+=c-'A'+10;
        else return {};
    }
    return color;
}

inline constexpr size_t fileLimit=64*1024;
inline std::optional<Theme> parse(std::string_view source) {
    if(source.size()>fileLimit || source.find('\0')!=source.npos)return {};
    std::optional<Color> bg,fg,cursor,cyan,blue,yellow,red;
    while(!source.empty()) {
        auto newline=source.find('\n');
        auto line=trim(source.substr(0,newline));
        source.remove_prefix(newline==source.npos?source.size():newline+1);
        auto eq=line.find('=');
        if(eq==line.npos || line.front()=='#')continue;
        auto key=trim(line.substr(0,eq)),value=trim(line.substr(eq+1));
        if(key=="background")bg=parseColor(value);
        else if(key=="foreground")fg=parseColor(value);
        else if(key=="cursor-color")cursor=parseColor(value);
        else if(key=="palette") {
            auto split=value.find('=');
            if(split==value.npos)continue;
            auto index=trim(value.substr(0,split));
            auto color=parseColor(value.substr(split+1));
            if(index=="1")red=color;
            if(index=="3")yellow=color;
            if(index=="4")blue=color;
            if(index=="6")cyan=color;
        }
    }
    if(!bg || !fg)return {};
    return derive(*bg,*fg,cyan.value_or(blue.value_or(cursor.value_or(*fg))),
                  yellow.value_or(0xE99A42),red.value_or(0xDF5242));
}
// The directory is already open and filename is a single entry from readdir.
// Refuse symlinks, special files, oversized input and short reads.
inline std::optional<Theme> readFile(int directory,const char *filename) {
    struct stat status{};
    if(std::string_view(filename).find('/')!=std::string_view::npos ||
       fstatat(directory,filename,&status,AT_SYMLINK_NOFOLLOW)!=0 || !S_ISREG(status.st_mode))return {};
    int fd=openat(directory,filename,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(fd<0)return {};
    std::string data;
    if(fstat(fd,&status)==0 && S_ISREG(status.st_mode) &&
       status.st_size>0 && status.st_size<=off_t(fileLimit)) {
        data.resize(status.st_size);
        if(read(fd,data.data(),data.size())!=status.st_size)data.clear();
    }
    close(fd);
    return parse(data);
}
} // namespace heq::themes

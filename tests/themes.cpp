#include "../src/app/Theme.h"
#include <cassert>
#include <cstdlib>
#include <set>
using namespace heq::themes;

static void checkContrast(const Theme& t) {
    for(auto surface:{t.background,t.row,t.alternate,t.selection,t.plot,t.sidebar,t.node})
        for(auto text:{t.foreground,t.accent,t.muted,t.right,t.warning})
            assert(contrast(surface,text)>=4.5);
    for(auto color:{t.accent,t.right,t.inactive})assert(contrast(color,t.onAccent)>=4.5);
}

int main() {
    std::set<std::string> names;
    bool dark=false,light=false;
    for(auto p:presets) {
        assert(names.insert(p.name).second);
        auto t=derive(p.bg,p.fg,p.accent,p.right,p.red);
        assert(t.background==p.bg);
        dark|=t.dark;
        light|=!t.dark;
        checkContrast(t);
    }
    assert(dark && light);
    for(Color i=0;i<256;i++) {
        Color gray=i*0x010101;
        checkContrast(derive(gray,gray,gray,gray,gray));
    }

    const std::string file=
        "# Ghostty theme\r\nbackground = #101010\r\n foreground  =  fFfFFF \r\n"
        "command = ignored\nconfig-file = ignored\n"
        "palette = 1=#Ffa0a0\npalette = 3 = fFcC66\n"
        "cursor-color = #DDDDDD\npalette = 4 = ccccff\npalette = 6=#66ffcc";
    auto t=parse(file);
    assert(t && t->dark && t->foreground==0xFFFFFF && t->background==0x101010);
    assert(t->accent==0x66FFCC && t->right==0xFFCC66 && t->warning==0xFFA0A0);
    assert(parse("foreground=#000000\nbackground=ffffff\ncursor-color=#123456")->accent==0x123456);
    assert(!parse("") && !parse("foreground=ffffff"));
    assert(!parse("foreground=xyzxyz\nbackground=000000"));
    assert(!parse(file+"\nbackground=0011223"));
    assert(!parse(file+'\0') && !parse(file+std::string(fileLimit,' ')));

    char path[]="/tmp/overtone-themes-XXXXXX";
    assert(mkdtemp(path));
    int directory=open(path,O_DIRECTORY|O_RDONLY);
    assert(directory>=0);
    int fd=openat(directory,"Valid",O_CREAT|O_EXCL|O_WRONLY,0600);
    assert(fd>=0 && write(fd,file.data(),file.size())==ssize_t(file.size()));
    assert(readFile(directory,"Valid")->accent==t->accent);
    assert(!readFile(directory,"./Valid"));
    assert(symlinkat("Valid",directory,"Alias")==0 && !readFile(directory,"Alias"));
    assert(mkfifoat(directory,"Pipe",0600)==0 && !readFile(directory,"Pipe"));
    assert(ftruncate(fd,fileLimit+1)==0 && !readFile(directory,"Valid"));
    close(fd);
    for(auto name:{"Valid","Alias","Pipe"})assert(unlinkat(directory,name,0)==0);
    close(directory);
    assert(rmdir(path)==0);
}

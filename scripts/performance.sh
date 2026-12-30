#!/bin/bash
# Opt-in only. No elevated privileges, Player, HAL installation or audio.
set -euo pipefail
unset CDPATH
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."
tmp=$(mktemp -d /tmp/overtone-perf.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
flags=(-O2 -std=c++17 -Wall -Wextra -Werror)
if [[ $(uname -s) == Darwin ]]; then
    compiler=(xcrun clang++)
    flags+=(-mmacosx-version-min=14.4)
else
    compiler=(c++)
fi
"${compiler[@]}" "${flags[@]}" tests/perf_audio.cpp -o "$tmp/audio"
"$tmp/audio"
if [[ $(uname -s) != Darwin ]]; then exit 0; fi
app="$tmp/Performance.app/Contents"
mkdir -p "$app/MacOS"
cp src/app/Info.plist "$app/Info.plist"
plutil -replace CFBundleIdentifier -string local.overtone.benchmark "$app/Info.plist"
cp -R src/app/Resources "$app/"
"${compiler[@]}" "${flags[@]}" -fobjc-arc -iquote src/app tests/perf_editor.mm src/profiles/Import.mm \
    -framework CoreAudio -framework AudioUnit -framework AudioToolbox -framework CoreFoundation \
    -framework AppKit -framework Foundation -framework QuartzCore -framework UniformTypeIdentifiers \
    -framework Vision -framework PDFKit -framework CoreGraphics -framework Security \
    -framework ServiceManagement -framework Carbon -o "$app/MacOS/HALEqualizer"
"$app/MacOS/HALEqualizer"

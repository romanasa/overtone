#!/bin/bash
set -euo pipefail
unset CDPATH
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."
suite=(dsp eq signal transport audit_eq audit_render bluetooth volume protocol import search headphone_match themes)
flags=(-O2 -std=c++17 -Wall -Wextra -Werror)
if [[ $(uname -s) == Darwin ]]; then
    cxx=(xcrun clang++)
    suite+=(driver)
else
    cxx=(c++)
fi
suite+=(recovery releases)
temp=$(mktemp -d "${TMPDIR:-/tmp}/haleq-tests.XXXXXXXX")
trap 'rm -f "$temp/test"; rmdir "$temp"' EXIT
for item in "${suite[@]}"; do
    if [[ "$item" == driver ]]; then
        flags+=(-framework CoreAudio -framework CoreFoundation -mmacosx-version-min=14.4)
    fi
    "${cxx[@]}" "${flags[@]}" "tests/$item.cpp" -o "$temp/test"
    "$temp/test"
    printf 'PASS %s\n' "$item"
done
if [[ $(uname -s) == Darwin ]]; then
    flags+=(-fobjc-arc -fblocks -framework Foundation -framework AppKit)
    "${cxx[@]}" "${flags[@]}" tests/model.mm -o "$temp/test"
    "$temp/test"
    printf 'PASS model\n'
    "${cxx[@]}" "${flags[@]}" tests/profile_studio.mm -o "$temp/test"
    "$temp/test"
    "${cxx[@]}" "${flags[@]}" tests/import.mm -framework PDFKit \
        -framework Vision -framework CoreGraphics -o "$temp/test"
    "$temp/test" "$@"
    printf 'PASS PDFKit and import/export\n'
else
    "${cxx[@]}" "${flags[@]}" -x c++ tests/profile_studio.mm -o "$temp/test"
    "$temp/test"
fi

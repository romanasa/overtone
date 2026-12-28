#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd -P "$(dirname "${BASH_SOURCE[0]}")"
suite=(dsp signal transport)
flags=(-O2 -std=c++17 -Wall -Wextra -Werror)
if [[ $(uname -s) == Darwin ]]; then
    cxx=(xcrun clang++)
    suite+=(driver)
else
    cxx=(c++)
fi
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

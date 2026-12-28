#!/bin/bash
# Read-only system diagnostics. No recording, audio playback, or route changes.
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"
sw_vers
uname -m
printf 'Служба %s\n' "$label"
if ! launchctl print "system/$label" 2>/dev/null | grep -E '^[[:space:]]*(state|pid|last exit code) = '; then
    printf 'Статус службы недоступен.\n'
fi
for file in build/Player "$helper" "$bundle"; do
    printf '%s\n' "$file"
    codesign --verify --strict --verbose "$file" || exit 1
    cdhash "$file"
    printf '\n'
done
./build/Player check

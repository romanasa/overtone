#!/bin/bash
# Read-only system diagnostics. No recording, audio playback, or route changes.
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/scripts/build.sh"
sw_vers
uname -m
printf 'Служба %s\n' "$label"
if ! launchctl print "system/$label" 2>/dev/null | grep -E '^[[:space:]]*(state|pid|last exit code) = '; then
    printf 'Статус службы недоступен.\n'
fi
choose_player || fail "Не найден Player с подписью, соответствующей установленному драйверу."
for file in "$player" "$helper" "$bundle"; do
    printf '%s\n' "$file"
    codesign --verify --strict --verbose "$file" || exit 1
    cdhash "$file"
    printf '\n'
done
if [[ -d "$installed_app" && "$player" == "$installed_player" ]]; then
    codesign --verify --deep --strict --verbose "$installed_app"
    expected_app=$(plutil -extract HALEQAppCDHash raw -o - "$bundle/Contents/Info.plist")
    [[ $(cdhash "$installed_app") == "$expected_app" ]] || fail "Подпись приложения не совпадает с установленной версией."
fi
"$player" check

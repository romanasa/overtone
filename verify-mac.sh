#!/bin/bash
# Local pre-install checks. No sudo, no system service, no device changes.
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/scripts/build.sh"
require_supported_macos
xcrun --find clang++ >/dev/null || fail "Установите Xcode Command Line Tools командой xcode-select --install."
arch=$(native_arch)
printf 'macOS %s · %s · SDK %s\n' "$(sw_vers -productVersion)" "$arch" "$(xcrun --sdk macosx --show-sdk-version)"
printf '1/4  Проверка фильтров, передачи звука, HAL, каталога и импорта…\n'
test_status=0
/bin/bash scripts/test.sh "$@" || test_status=$?
printf '2/4  Сборка компонентов и проверка подписей…\n'
build_project
printf '3/4  Выбор подписанного Player и загрузка локальной копии драйвера…\n'
temp=$(mktemp -d "${TMPDIR:-/tmp}/haleq-package.XXXXXXXX")
trap 'rm -f "$temp/package" "$temp/selection" "$temp/link" "$temp/unsigned" "$temp/nonexec"; rmdir "$temp"' EXIT
xcrun clang++ -arch "$arch" -mmacosx-version-min=14.4 -std=c++17 -Wall -Wextra -fobjc-arc \
    tests/player_selection.mm -framework Foundation -framework Security -o "$temp/selection"
ln -s "$PWD/build/Player" "$temp/link"
cp build/Player "$temp/unsigned"
codesign --remove-signature "$temp/unsigned"
cp build/Player "$temp/nonexec"
chmod a-x "$temp/nonexec"
"$temp/selection" "$player_hash" "$bridge_hash" "$temp"
xcrun clang++ -arch "$arch" -mmacosx-version-min=14.4 -std=c++17 -Wall -Wextra \
    tests/package.cpp -framework CoreFoundation -framework CoreAudio -o "$temp/package"
"$temp/package" "$PWD/build/HALEQ.driver"
printf '4/4  Проверка редактора и графика AppKit…\n'
"$built_app/Contents/Resources/overtone" --help | grep -F 'Overtone CLI v1'
test -s "$built_app/Contents/Resources/skills/overtone/SKILL.md"
ui_status=0
"$built_app/Contents/MacOS/HALEqualizer" --smoke-test || ui_status=$?
env -u OVERTONE_UI_SNAPSHOTS "$built_app/Contents/MacOS/HALEqualizer" --smoke-test-en || ui_status=$?
(( ui_status == 0 )) || exit "$ui_status"
if (( test_status )); then
    fail "Сбой тестов на этапе 1/4. Проверьте сообщения выше перед установкой."
fi
printf 'PASS · Проверки до установки пройдены. Аудиовыход не менялся.\n'
if [[ -f "$bundle/Contents/Info.plist" ]]; then
    printf 'Проверка совместимости нового редактора с установленным драйвером…\n'
    "$built_app/Contents/MacOS/HALEqualizer" --check-player
fi
printf 'После установки для проверки связи с системным драйвером выполните bash check.sh при выключенном EQ.\n'

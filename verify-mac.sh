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
printf '3/4  Загрузка локальной копии драйвера в тестовый процесс…\n'
temp=$(mktemp -d "${TMPDIR:-/tmp}/haleq-package.XXXXXXXX")
trap 'rm -f "$temp/package"; rmdir "$temp"' EXIT
xcrun clang++ -arch "$arch" -mmacosx-version-min=14.4 -std=c++17 -Wall -Wextra \
    tests/package.cpp -framework CoreFoundation -framework CoreAudio -o "$temp/package"
"$temp/package" "$PWD/build/HALEQ.driver"
printf '4/4  Проверка редактора и графика AppKit…\n'
"$built_app/Contents/Resources/overtone" --help | grep -F 'Overtone CLI v1'
test -s "$built_app/Contents/Resources/skills/overtone/SKILL.md"
"$built_app/Contents/MacOS/HALEqualizer" --smoke-test
if (( test_status )); then
    fail "Сбой тестов на этапе 1/4. Проверьте сообщения выше перед установкой."
fi
printf 'PASS · Проверки до установки пройдены. Аудиовыход не менялся.\n'
printf 'После установки для проверки связи с системным драйвером выполните bash check.sh при выключенном EQ.\n'

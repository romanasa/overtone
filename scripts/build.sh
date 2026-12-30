#!/bin/bash
# Common paths and checks are also used by install.sh and uninstall.sh.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset CDPATH
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."

fail() { printf 'Ошибка: %s\n' "$*" >&2; exit 1; }
[[ $(uname -s) == Darwin ]] || fail "Overtone собирается и работает только в macOS."
[[ $EUID != 0 ]] || fail "Запустите скрипт от своего имени. Для системных операций он сам вызовет sudo."
[[ ${HOME:-} == /* && $HOME != / ]] || fail "Не удалось определить домашний каталог."

hal=/Library/Audio/Plug-Ins/HAL
bundle=$hal/HALEQ.driver
label=local.haleq.bridge
daemon=/Library/LaunchDaemons/$label.plist
helper=$bundle/Contents/Helpers/Bridge
app_name="Overtone.app"
built_app="build/$app_name"
apps="$HOME/Applications"
installed_app="$apps/$app_name"
installed_player="$installed_app/Contents/Helpers/Player"

require_supported_macos() {
    local version
    version=$(sw_vers -productVersion)
    if ! awk -v version="$version" 'BEGIN {
        split(version, v, /[.]/)
        exit !(v[1]+0 > 14 || (v[1]+0 == 14 && v[2]+0 >= 4))
    }'; then
        fail "Нужна macOS 14.4 или новее. Обнаружена версия $version."
    fi
}

native_arch() {
    if [[ $(sysctl -n hw.optional.arm64 2>/dev/null || true) == 1 ||
          $(sysctl -n sysctl.proc_translated 2>/dev/null || true) == 1 ]]; then
        printf 'arm64'
    else
        printf 'x86_64'
    fi
}

check_parents() {
    local dir
    for dir in /Library /Library/Audio /Library/Audio/Plug-Ins "$hal" /Library/LaunchDaemons; do
        [[ ! -L "$dir" ]] || fail "Символическая ссылка вместо каталога $dir"
        if [[ -e "$dir" ]]; then
            [[ -d "$dir" && $(stat -f '%u' "$dir") == 0 ]] || fail "Проверьте владельца каталога $dir"
        fi
    done
}

# Only at entry to an operation that changes the installation. The updater's
# own staging, validation and rollback must still run while it holds the lock.
check_update_lock() {
    local stage=${hal%/*}/.overtone-update
    [[ ! -e "$stage" && ! -L "$stage" ]] ||
        fail "Обновление уже идёт или было прервано. Сохраните $stage для проверки."
}

remove_bundle() {
    local dir=$bundle/Contents
    sudo /bin/rm -f "$dir/Info.plist" "$dir/_CodeSignature/CodeResources" \
        "$dir/Helpers/Bridge" "$dir/MacOS/HALEQ"
    local path
    for path in "$dir/_CodeSignature" "$dir/Helpers" "$dir/MacOS" "$dir" "$bundle"; do
        if [[ -d "$path" ]]; then sudo /bin/rmdir "$path"; fi
    done
}

offer_reload() {
    local reply=
    printf 'Перезапустить Core Audio сейчас? Звук и активные звонки прервутся. [д/N] '
    if [[ -t 0 ]] && read -r reply; then
        case "$reply" in
            д|Д|да|Да|y|Y|yes)
                if sudo /usr/bin/killall -TERM coreaudiod; then
                    printf 'Подождите несколько секунд, пока macOS восстановит аудиоустройства.\n'
                    return
                fi
                printf 'Перезапуск Core Audio не удался.\n' >&2 ;;
        esac
    fi
    printf 'Для применения изменений перезагрузите Mac в удобное время.\n'
}

cdhash() {
    local hash args=(-dvvv)
    if [[ -n ${2:-} ]]; then args+=(--architecture "$2"); fi
    hash=$(codesign "${args[@]}" "$1" 2>&1 | awk -F= '$1=="CDHash" {print $2}')
    [[ $hash =~ ^[0-9a-fA-F]{40}$ ]] || fail "Не удалось проверить CDHash файла $1"
    printf '%s' "$hash"
}

sign_binary() {
    codesign --force -s - --timestamp=none -o runtime "$1"
    codesign --verify --strict "$1"
}

check_signatures() {
    local driver=$1
    codesign --verify --strict build/Player
    codesign --verify --strict "$driver/Contents/Helpers/Bridge"
    codesign --verify --strict "$driver"
    [[ $(cdhash build/Player) == "$player_hash" ]] || fail "Подпись Player изменилась."
    [[ $(cdhash "$driver/Contents/Helpers/Bridge") == "$bridge_hash" ]] || fail "Подпись Bridge изменилась."
}

check_application() {
    local application=$1
    codesign --verify --deep --strict "$application"
    codesign --verify --strict "$application/Contents/Helpers/Player"
    [[ $(cdhash "$application/Contents/Helpers/Player") == "$player_hash" ]] || fail "Подпись встроенного Player изменилась."
    [[ $(cdhash "$application") == "$app_hash" ]] || fail "Подпись приложения изменилась."
}

# Keep using the signed player paired with the installed service even after
# another copy of the editor has been built locally.
choose_player() {
    local expected= path info=$bundle/Contents/Info.plist
    player=
    package_arch=
    if [[ -f "$info" ]]; then
        if [[ $(plutil -extract OvertonePackage raw -o - "$info" 2>/dev/null) == local.haleq.pkg ]]; then
            installed_app="/Applications/$app_name"
            installed_player="$installed_app/Contents/Helpers/Player"
            package_arch=$(native_arch)
            expected=$(plutil -extract "HALEQPlayerCDHash_$package_arch" raw -o - "$info") || return 1
            [[ $expected =~ ^[0-9a-fA-F]{40}$ ]] || return 1
        else
            expected=$(plutil -extract HALEQPlayerCDHash raw -o - "$info" 2>/dev/null || true)
        fi
    fi
    for path in "$installed_player" build/Player; do
        if [[ -f "$path" && -x "$path" && ! -L "$path" ]]; then
            if [[ -n "$expected" ]]; then
                [[ $(cdhash "$path" "$package_arch") == "$expected" ]] || continue
            elif [[ "$path" != build/Player ]]; then
                continue
            fi
            codesign --verify --strict "$path" || continue
            player=$path
            return 0
        fi
    done
    return 1
}

build_project() {
    require_supported_macos
    local mode=${1:-native} arch
    local flags=(-mmacosx-version-min=14.4 -std=c++17 -fblocks -O2 -Wall -Wextra)
    case "$mode" in
        native) arch=$(native_arch); flags+=(-arch "$arch") ;;
        universal) arch=universal; flags+=(-arch arm64 -arch x86_64) ;;
        *) fail "Неизвестный режим сборки: $mode" ;;
    esac
    local libs=(-framework CoreAudio -framework AudioUnit -framework AudioToolbox -framework CoreFoundation)
    local ui=(-framework AppKit -framework Foundation -framework QuartzCore -framework UniformTypeIdentifiers
              -framework Vision -framework PDFKit -framework CoreGraphics -framework Security -framework ServiceManagement -framework Carbon)
    local driver=build/HALEQ.driver
    local contents=$driver/Contents
    local app_contents="$built_app/Contents"
    local item
    xcrun --find clang++ >/dev/null || fail "Установите Xcode Command Line Tools."
    plutil -lint src/hal/Info.plist src/app/Info.plist
    [[ -f src/app/Resources/AppIcon.icns && -z $(find src/app/Resources -type l -print) ]] || fail "Проверьте каталог src/app/Resources и значок AppIcon.icns."
    [[ ! -L build ]] || fail "Вместо build обнаружена символическая ссылка."
    mkdir -p build
    local artifacts=("$driver" "$built_app" build/Player "build/$label.plist")
    local backup=
    for item in "${artifacts[@]}"; do
        [[ ! -L "$item" ]] || fail "Символическая ссылка вместо $item"
        if [[ -e "$item" ]]; then
            if [[ -z "$backup" ]]; then
                backup=$(mktemp -d build/previous.XXXXXXXX)
                printf 'Предыдущая сборка сохранена в %s\n' "$backup"
            fi
            mv "$item" "$backup/"
        fi
    done
    mkdir -p "$contents/MacOS" "$contents/Helpers"
    cp src/hal/Info.plist "$contents/Info.plist"
    printf 'Сборка Overtone для %s…\n' "$arch"
    xcrun clang++ "${flags[@]}" src/audio/Player.cpp "${libs[@]}" -o build/Player
    sign_binary build/Player
    player_hash=$(cdhash build/Player)
    mkdir -p "$app_contents/MacOS" "$app_contents/Helpers"
    cp src/app/Info.plist "$app_contents/Info.plist"
    cp -R src/app/Resources "$app_contents/Resources"
    cp LICENSE "$app_contents/Resources/LICENSE.txt"
    mkdir -p "$app_contents/Resources/skills/overtone"
    cp .agents/skills/overtone/SKILL.md "$app_contents/Resources/skills/overtone/SKILL.md"
    chmod +x "$app_contents/Resources/overtone"
    cp build/Player "$app_contents/Helpers/Player"
    xcrun clang++ "${flags[@]}" -fobjc-arc src/app/App.mm src/profiles/Import.mm "${libs[@]}" "${ui[@]}" \
        -o "$app_contents/MacOS/HALEqualizer"
    sign_binary "$built_app"
    app_hash=$(cdhash "$built_app")
    check_application "$built_app"
    # CDHashes identify individual signed Mach-O slices. Pin each XPC peer
    # to the matching architecture, including the slice not used by this host.
    local player_pin=() bridge_pin=() slice_hash
    if [[ $mode == universal ]]; then
        plutil -insert OvertonePackage -string local.haleq.pkg "$contents/Info.plist"
        for arch in arm64 x86_64; do
            slice_hash=$(cdhash "$built_app" "$arch")
            plutil -insert "HALEQAppCDHash_$arch" -string "$slice_hash" "$contents/Info.plist"
            slice_hash=$(cdhash "$app_contents/Helpers/Player" "$arch")
            plutil -insert "HALEQPlayerCDHash_$arch" -string "$slice_hash" "$contents/Info.plist"
            player_pin+=("-Xarch_$arch" "-DPLAYER_HASH=\"$slice_hash\"")
        done
    else
        plutil -insert HALEQAppCDHash -string "$app_hash" "$contents/Info.plist"
        plutil -insert HALEQPlayerCDHash -string "$player_hash" "$contents/Info.plist"
        player_pin+=("-DPLAYER_HASH=\"$player_hash\"")
    fi
    xcrun clang++ "${flags[@]}" "${player_pin[@]}" src/hal/Bridge.cpp \
        "${libs[@]}" -o "$contents/Helpers/Bridge"
    sign_binary "$contents/Helpers/Bridge"
    bridge_hash=$(cdhash "$contents/Helpers/Bridge")
    if [[ $mode == universal ]]; then
        for arch in arm64 x86_64; do
            slice_hash=$(cdhash "$contents/Helpers/Bridge" "$arch")
            bridge_pin+=("-Xarch_$arch" "-DBRIDGE_HASH=\"$slice_hash\"")
        done
    else
        bridge_pin+=("-DBRIDGE_HASH=\"$bridge_hash\"")
    fi
    xcrun clang++ "${flags[@]}" -bundle -fvisibility=hidden "${bridge_pin[@]}" \
        src/hal/Driver.cpp "${libs[@]}" -o "$contents/MacOS/HALEQ"
    sign_binary "$driver"
    check_signatures "$driver"
    if [[ $mode == universal ]]; then
        for item in "$app_contents/MacOS/HALEqualizer" "$app_contents/Helpers/Player" \
                    "$contents/Helpers/Bridge" "$contents/MacOS/HALEQ"; do
            xcrun lipo "$item" -verify_arch arm64 x86_64
        done
    fi
    printf 'Подписи проверены. Приложение собрано в %s.\n' "$built_app"
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then build_project "$@"; fi

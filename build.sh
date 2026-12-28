#!/bin/bash
# Common paths and checks are also used by install.sh and uninstall.sh.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset CDPATH
cd -P "$(dirname "${BASH_SOURCE[0]}")"

fail() { printf 'Ошибка: %s\n' "$*" >&2; exit 1; }
[[ $(uname -s) == Darwin ]] || fail "Этот прототип собирается и работает только в macOS."
[[ $EUID != 0 ]] || fail "Запустите скрипт от своего имени. Для системных операций он сам вызовет sudo."

hal=/Library/Audio/Plug-Ins/HAL
bundle=$hal/HALEQ.driver
label=local.haleq.bridge
daemon=/Library/LaunchDaemons/$label.plist
helper=$bundle/Contents/Helpers/Bridge

check_parents() {
    local dir
    for dir in /Library /Library/Audio /Library/Audio/Plug-Ins "$hal" /Library/LaunchDaemons; do
        [[ ! -L "$dir" ]] || fail "Символическая ссылка вместо каталога $dir"
        if [[ -e "$dir" ]]; then
            [[ -d "$dir" && $(stat -f '%u' "$dir") == 0 ]] || fail "Проверьте владельца каталога $dir"
        fi
    done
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
    local hash
    hash=$(codesign -dvvv "$1" 2>&1 | awk -F= '$1=="CDHash" {print $2}')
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

build_project() {
    local arch=x86_64
    if [[ $(sysctl -n hw.optional.arm64 2>/dev/null || true) == 1 ]]; then arch=arm64; fi
    local flags=(-arch "$arch" -mmacosx-version-min=14.4 -std=c++17 -fblocks -O2 -Wall -Wextra)
    local libs=(-framework CoreAudio -framework AudioUnit -framework AudioToolbox -framework CoreFoundation)
    local driver=build/HALEQ.driver
    local contents=$driver/Contents
    local item
    for item in "$bundle" "$daemon"; do
        [[ ! -e "$item" && ! -L "$item" ]] || fail "Уже существует $item. Сначала выполните bash uninstall.sh."
    done
    [[ ! -L build ]] || fail "Вместо build обнаружена символическая ссылка."
    mkdir -p build
    for item in "$driver" build/Player "build/$label.plist"; do
        [[ ! -L "$item" ]] || fail "Символическая ссылка вместо $item"
    done
    if [[ -e "$driver" || -e build/Player || -e "build/$label.plist" ]]; then
        local backup
        backup=$(mktemp -d build/previous.XXXXXXXX)
        for item in "$driver" build/Player "build/$label.plist"; do
            if [[ -e "$item" ]]; then mv "$item" "$backup/"; fi
        done
        printf 'Предыдущая сборка сохранена в %s\n' "$backup"
    fi
    xcrun --find clang++ >/dev/null || fail "Установите Xcode Command Line Tools."
    plutil -lint Info.plist
    mkdir -p "$contents/MacOS" "$contents/Helpers"
    cp Info.plist "$contents/Info.plist"
    printf 'Сборка HALEQ для %s…\n' "$arch"
    xcrun clang++ "${flags[@]}" Player.cpp "${libs[@]}" -o build/Player
    sign_binary build/Player
    player_hash=$(cdhash build/Player)
    xcrun clang++ "${flags[@]}" "-DPLAYER_HASH=\"$player_hash\"" Bridge.cpp \
        "${libs[@]}" -o "$contents/Helpers/Bridge"
    sign_binary "$contents/Helpers/Bridge"
    bridge_hash=$(cdhash "$contents/Helpers/Bridge")
    xcrun clang++ "${flags[@]}" -bundle -fvisibility=hidden "-DBRIDGE_HASH=\"$bridge_hash\"" \
        Driver.cpp "${libs[@]}" -o "$contents/MacOS/HALEQ"
    sign_binary "$driver"
    check_signatures "$driver"
    printf 'Подписи проверены.\nPlayer CDHash %s\nBridge CDHash %s\n' "$player_hash" "$bridge_hash"
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then build_project; fi

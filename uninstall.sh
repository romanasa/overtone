#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/scripts/build.sh"

check_parents
check_update_lock
dest=$bundle/Contents
# A complete update can fit inside the password prompt. Remember the actual
# objects, including absent ones, before inspecting or recovering the route.
installation_identity() {
    local path
    for path in "$daemon" "$bundle" "$dest" "$dest/Info.plist" "$dest/MacOS" \
                "$dest/Helpers" "$dest/_CodeSignature" "$helper" "$dest/MacOS/HALEQ" \
                "$dest/_CodeSignature/CodeResources" "$installed_app"; do
        [[ "$path" == "$installed_app" || ! -L "$path" ]] ||
            fail "Отказ от удаления символической ссылки $path"
        if [[ -e "$path" || -L "$path" ]]; then
            stat -f '%d:%i:%z:%c' "$path" || return 1
        else
            echo missing
        fi
    done
    for path in "$daemon" "$dest/Info.plist"; do
        if [[ -f "$path" ]]; then shasum -a 256 "$path" || return 1; fi
    done
}
original=$(installation_identity)
if [[ -f "$dest/Info.plist" ]] && plutil -extract OvertonePackage raw -o - "$dest/Info.plist" >/dev/null 2>&1; then
    fail "Версия из пакета удаляется через Uninstall-Overtone из GitHub Releases."
fi
if [[ ! -e "$bundle" && ! -e "$daemon" ]]; then
    printf 'Файлы Overtone в системе отсутствуют.\n'
    exit 0
fi
if [[ -e "$bundle" ]]; then
    [[ $(plutil -extract CFBundleIdentifier raw -o - "$dest/Info.plist") == local.haleq.driver ]] \
        || fail "Не удалось подтвердить принадлежность $bundle к Overtone."
fi
if [[ -e "$daemon" ]]; then
    [[ $(plutil -extract Label raw -o - "$daemon") == "$label" &&
       $(plutil -extract ProgramArguments.0 raw -o - "$daemon") == "$helper" ]] \
        || fail "Содержимое $daemon не соответствует Overtone."
fi

expected_app=
if [[ -f "$dest/Info.plist" ]] && codesign --verify --strict "$bundle" 2>/dev/null; then
    expected_app=$(plutil -extract HALEQAppCDHash raw -o - "$dest/Info.plist" 2>/dev/null || true)
fi

matches_installed_app() {
    [[ "$installed_app" == "$HOME/Applications/Overtone.app" && -n "$expected_app" &&
       -d "$installed_app" && ! -L "$apps" && ! -L "$installed_app" &&
       $(stat -f '%u' "$installed_app") == "$EUID" ]] || return 1
    local links
    links=$(find "$installed_app" -type l -print) || return 1
    [[ -z "$links" &&
       $(plutil -extract CFBundleIdentifier raw -o - "$installed_app/Contents/Info.plist") == local.haleq.app &&
       $(cdhash "$installed_app") == "$expected_app" ]] || return 1
    codesign --verify --deep --strict "$installed_app"
}

if choose_player; then
    "$player" recover || fail "Закройте Overtone и восстановите физический выход перед удалением."
else
    printf 'Player для восстановления не найден. Выбраны физические устройства для звука и уведомлений? [д/N] '
    reply=
    if [[ -t 0 ]]; then read -r reply || true; fi
    case "$reply" in
        д|Д|да|Да|y|Y|yes) ;;
        *) fail "Выберите физический выход в настройках звука и повторите удаление." ;;
    esac
fi

printf 'Удаляю установленные компоненты Overtone. Локальная сборка останется в build/.\n'
sudo -v
check_parents
check_update_lock
# Serialize the final comparison and removal with the updater. Release only
# our empty directory, never delete another operation's recovery files.
stage=${hal%/*}/.overtone-update
sudo /bin/mkdir -m 755 "$stage" || fail "Не удалось заблокировать установку для удаления."
trap 'sudo /bin/rmdir "$stage"' EXIT
trap 'exit 130' HUP INT TERM
current=$(installation_identity)
[[ "$original" == "$current" ]] ||
    fail "Пока вы подтверждали удаление, установка изменилась. Проверьте текущую версию и повторите удаление."
if service=$(sudo /bin/launchctl print "system/$label" 2>/dev/null); then
    [[ -f "$daemon" ]] || fail "Отсутствует файл для проверки зарегистрированной службы $label."
    awk -v file="$daemon" '$1 == "path" && $2 == "=" && $3 == file && NF == 3 { found=1 } END { exit !found }' \
        <<< "$service" || fail "Не удалось подтвердить путь службы $label."
    sudo /bin/launchctl bootout system "$daemon"
fi
if [[ -e "$daemon" ]]; then sudo /bin/rm "$daemon"; fi
if [[ -d "$bundle" ]]; then remove_bundle; fi
printf 'Драйвер и служба удалены.\n'
if [[ -e "$installed_app" || -L "$installed_app" ]]; then
    if matches_installed_app; then
        # Only a verified signed application paired with the removed driver.
        # Do not elevate privileges or remove settings and user profiles.
        /bin/rm -r "$installed_app"
        printf 'Удалено %s.\n' "$installed_app"
    else
        printf 'Не удалось подтвердить подпись установленной копии. Оставляю %s.\n' "$installed_app" >&2
    fi
fi
trap - EXIT HUP INT TERM
sudo /bin/rmdir "$stage"
offer_reload

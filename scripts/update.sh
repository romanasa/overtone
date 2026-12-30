#!/bin/bash
# Only source installations. All downloads, builds and app moves run as the user.
set -euo pipefail

# Ignore the caller's repository, hooks, templates, URL rewrites and protocol settings.
update_git() {
    # Keep HTTPS routing without putting proxy credentials in process arguments.
    # These noninteractive git commands do not read from the terminal.
    printf '%s\0%s\0' "${https_proxy:-${HTTPS_PROXY:-}}" "${no_proxy:-${NO_PROXY:-}}" |
        /usr/bin/env -i PATH="$PATH" HOME="$work" GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null \
            GIT_TERMINAL_PROMPT=0 GIT_ALLOW_PROTOCOL=https /bin/bash -c '
                IFS= read -r -d "" https_proxy || exit 1
                IFS= read -r -d "" no_proxy || exit 1
                export https_proxy no_proxy
                exec git "$@"
            ' update-git -C "$work" -c core.hooksPath=/dev/null -c http.followRedirects=false "$@"
}

fetch_update() {
    local requested=$1 remote=https://github.com/romanasa/overtone.git refs
    update_git init -q --template=
    if [[ -z "$requested" ]]; then
        update_git fetch -q --no-tags --depth=1 "$remote" refs/heads/main
        revision=$(update_git rev-parse --verify 'FETCH_HEAD^{commit}')
    else
        # Fetch advertised branches and tags, never arbitrary objects or pull requests.
        update_git fetch -q --no-tags "$remote" 'refs/heads/*:refs/remotes/origin/*' 'refs/tags/*:refs/tags/*'
        revision=$(update_git rev-parse --verify "$requested^{commit}")
        refs=$(update_git for-each-ref --contains "$revision" refs/remotes/origin refs/tags)
        [[ "$revision" == "$requested" && -n "$refs" ]] || fail "Нет такого коммита в ветках и тегах Overtone."
    fi
    printf 'Overtone · %s\n' "$revision"
    update_git checkout -q --detach "$revision"
}

verify_update() { ( cd "$work" && /bin/bash verify-mac.sh ); }

plist_value() { plutil -extract "$2" raw -o - "$1"; }

check_tree() {
    local bad
    bad=$(find "$2" \( ! -user "$1" -o \( ! -type f ! -type d \) -o \( -type f -links +1 \) \) -print) ||
        fail "Не удалось проверить $2."
    [[ -z "$bad" ]] || fail "Проверьте владельца и ссылки в $2."
}

check_pair() {
    local app=$1 driver=$2 info=$2/Contents/Info.plist version hash path component
    check_tree "$EUID" "$app"
    check_tree "$3" "$driver"
    if plist_value "$info" OvertonePackage >/dev/null 2>&1; then
        fail "Версия из пакета или Homebrew. Обновите её тем же способом."
    fi
    version=$(plist_value "$info" CFBundleVersion)
    [[ $version =~ ^[0-9]{1,9}$ && $(plist_value "$app/Contents/Info.plist" CFBundleVersion) == "$version" &&
       $(plist_value "$info" CFBundleIdentifier) == local.haleq.driver &&
       $(plist_value "$app/Contents/Info.plist" CFBundleIdentifier) == local.haleq.app ]] ||
        fail "Компоненты Overtone не соответствуют друг другу."
    codesign --verify --strict "$driver" && codesign --verify --strict "$driver/Contents/Helpers/Bridge" ||
        fail "Неверная подпись драйвера или Bridge."
    for component in App Player; do
        path=$app
        if [[ "$component" == Player ]]; then path=$app/Contents/Helpers/Player; fi
        hash=$(plist_value "$info" "HALEQ${component}CDHash")
        codesign --verify --deep --strict "$path" &&
            [[ $hash =~ ^[0-9a-fA-F]{40}$ && $(cdhash "$path") == "$hash" ]] ||
            fail "Подпись $component не соответствует драйверу."
    done
    [[ -z ${4:-} || $(cdhash "$driver") == "$4" ]] || fail "Драйвер изменился."
}

check_source_install() {
    check_parents
    [[ ! -e /Applications/Overtone.app && ! -L /Applications/Overtone.app &&
       -d "$apps" && ! -L "$apps" && $(stat -f '%u' "$apps") == "$EUID" &&
       -d "$installed_app" && -d "$bundle" && -f "$daemon" ]] ||
        fail "Нужен полный комплект от install.sh. Пакет и Homebrew обновляйте отдельно."
    check_tree 0 "$daemon"
    cmp -s "$daemon" "src/hal/$label.plist" || fail "Файл службы Bridge отличается от ожидаемого."
    check_pair "$installed_app" "$bundle" 0 "${1:-}"
}

check_idle() {
    if pgrep -x HALEqualizer >/dev/null || pgrep -f '/Overtone[.]app/Contents/Helpers/Player([[:space:]]|$)' >/dev/null; then
        fail "Остановите EQ и завершите Overtone через ⌘Q."
    fi
}

# Older Players only verify the primary output. Use the updater's own device
# queries for both defaults, without parsing display names or opening an AU.
build_output_check() {
    xcrun clang++ -std=c++17 -mmacosx-version-min=14.4 -iquote "$PWD" -x c++ - \
        -framework CoreAudio -framework CoreFoundation -o "$work/build/check-outputs" <<'CPP'
#include "src/audio/Devices.h"
int main() {
    using namespace heq::audio;
    auto available = [](AudioDeviceID device) {
        return device && physical(device) && get<UInt32>(device, kAudioDevicePropertyDeviceIsAlive) &&
               channels(device, kAudioObjectPropertyScopeOutput) > 0;
    };
    auto alerts = [] { return get<AudioDeviceID>(systemID, kAudioHardwarePropertyDefaultSystemOutputDevice); };
    const auto music = current(), sounds = alerts();
    if (!available(music)) return 2;
    if (!available(sounds)) return 3;
    return music == current() && sounds == alerts() ? 0 : 4;
}
CPP
}

check_outputs() {
    local status=0
    "$work/build/check-outputs" || status=$?
    case $status in
        0) return 0 ;;
        2) echo "В настройках macOS → «Звук» выберите для музыки динамики, наушники или ЦАП." >&2 ;;
        3) echo "В настройках macOS → «Звук» выберите для оповещений динамики, наушники или ЦАП." >&2 ;;
        4) echo "Аудиовыход изменился во время проверки. Дождитесь подключения устройства." >&2 ;;
        *) echo "Не удалось проверить аудиовыходы." >&2 ;;
    esac
    return 1
}

probe_audio() {
    check_outputs && "$installed_player" check >/dev/null && check_outputs
}

wait_audio() {
    local attempt diagnostic
    for attempt in 1 2 3 4 5; do
        sleep 2
        # Devices can disappear briefly during a normal Core Audio restart.
        # Only ask the user to fix the route if the last retry still fails.
        if diagnostic=$(probe_audio 2>&1); then return 0; fi
    done
    if [[ -n "$diagnostic" ]]; then printf '%s\n' "$diagnostic" >&2; fi
    return 1
}

restart_audio() { sudo /usr/bin/killall -TERM coreaudiod; }

confirm_update() {
    local reply=
    printf 'Завершите звонки, приостановите музыку и убавьте громкость. Звук на Mac прервётся.\n'
    printf 'Если после перезапуска проверка не пройдёт, для возврата понадобится ещё один перезапуск звука.\n'
    printf 'Обновить Overtone и перезапустить Core Audio? [д/N] '
    [[ -t 0 ]] && read -r reply && [[ "$reply" =~ ^(д|Д|да|Да|y|Y|yes)$ ]]
}

# Exit 1 means no registered service. Never boot out a different job with this label.
known_service() {
    local state
    state=$(sudo /bin/launchctl print "system/$label" 2>/dev/null) || return 1
    awk -v file="$daemon" '$1 == "path" && $2 == "=" && $3 == file && NF == 3 { ok=1 } END { exit !ok }' \
        <<< "$state" || return 2
}

stage_driver() {
    local src=$work/build/HALEQ.driver/Contents dst=$new_driver/Contents file
    sudo /usr/bin/install -d -o root -g wheel -m 755 "$new_driver" "$dst" "$dst/Helpers" "$dst/MacOS"
    for file in MacOS/HALEQ Helpers/Bridge; do
        sudo /usr/bin/install -o root -g wheel -m 755 "$src/$file" "$dst/$file"
    done
    if [[ -f "$src/_CodeSignature/CodeResources" ]]; then
        sudo /usr/bin/install -d -o root -g wheel -m 755 "$dst/_CodeSignature"
        sudo /usr/bin/install -o root -g wheel -m 644 "$src/_CodeSignature/CodeResources" "$dst/_CodeSignature/CodeResources"
    fi
    sudo /usr/bin/install -o root -g wheel -m 644 "$src/Info.plist" "$dst/Info.plist"
}

# Backups are same-volume renames. Inspect actual paths even after an interrupted mv.
restore_item() {
    local old=$1 current=$2 staged=$3 identity=$4
    shift 4
    [[ -d "$old" && ! -L "$old" ]] || return 0
    if [[ -e "$current" || -L "$current" ]]; then
        [[ ! -e "$staged" && ! -L "$staged" && $(stat -f '%d:%i' "$current") == "$identity" ]] || return 1
        "$@" /bin/mv "$current" "$staged" || return 1
    fi
    "$@" /bin/mv "$old" "$current"
}

restore_previous() {
    local loaded=0
    if known_service; then loaded=1; else [[ $? == 1 ]] || return 1; fi
    if (( loaded )) && [[ -d "$driver_stage/previous" ]]; then
        sudo /bin/launchctl bootout system "$daemon" || return 1
        loaded=0
    fi
    restore_item "$driver_stage/previous" "$bundle" "$new_driver" "$driver_id" sudo || return 1
    restore_item "$app_stage/previous" "$installed_app" "$new_app" "$app_id" || return 1
    ( check_source_install "$old_hash" ) || return 1
    if (( ! loaded )); then sudo /bin/launchctl bootstrap system "$daemon" || return 1; fi
    known_service || return 1
    if (( reloaded )); then restart_audio || return 1; fi
    wait_audio
}

finish_update() {
    local result=$?
    trap - EXIT
    trap '' HUP INT TERM
    set +e
    if (( replacing )); then
        printf 'Не удалось обновить Overtone. Возвращаю прежнюю сборку.\n' >&2
        if ! restore_previous; then
            printf 'Не удалось подтвердить возврат. Выберите физический выход. Сохранены каталоги %s и %s.\n' \
                "$driver_stage" "$app_stage" >&2
            /bin/rm -rf "$work"
            exit 1
        fi
        printf 'Прежний комплект восстановлен и проверен.\n' >&2
        result=1
    fi
    /bin/rm -rf "$work"
    if (( locked )); then sudo /bin/rm -rf "$driver_stage" || result=1; fi
    if [[ -n "$app_stage" ]]; then /bin/rm -rf "$app_stage" || result=1; fi
    exit "$result"
}

update() (
    set -euo pipefail
    [[ $# == 0 || ( $# == 1 && $1 =~ ^[0-9a-f]{40}$ ) ]] || fail "Использование: bash scripts/update.sh [полный SHA коммита]"
    require_supported_macos
    check_update_lock
    driver_stage=${hal%/*}/.overtone-update
    check_source_install
    check_idle
    old_hash=$(cdhash "$bundle")
    previous=$(plist_value "$bundle/Contents/Info.plist" CFBundleVersion)
    locked=0 replacing=0 reloaded=0 app_stage=
    work=$(mktemp -d /tmp/overtone-update.XXXXXXXX)
    trap finish_update EXIT
    trap 'exit 130' HUP INT TERM
    fetch_update "${1:-}"
    next=$(plist_value "$work/src/hal/Info.plist" CFBundleVersion)
    [[ $next =~ ^[0-9]{1,9}$ ]] || fail "Некорректный номер новой сборки."
    [[ $# == 1 ]] || (( 10#$next >= 10#$previous )) || fail "В main более старая сборка. Для возврата укажите проверенный SHA."
    printf 'Сборка %s → %s. Проверяю исходники и подписи…\n' "$previous" "$next"
    cmp -s "$daemon" "$work/src/hal/$label.plist" || fail "Изменилась конфигурация службы Bridge."
    verify_update
    check_pair "$work/$built_app" "$work/build/HALEQ.driver" "$EUID"
    new_hash=$(cdhash "$work/build/HALEQ.driver")
    build_output_check
    # Detect a bad output or disconnected Bridge before asking for a password.
    # The installation can change during verification. Check it again both here
    # and after staging, immediately before stopping launchd's job.
    check_update_lock
    check_source_install "$old_hash"
    check_idle
    probe_audio || fail "Проверьте вывод звука и выполните bash check.sh. Установка сохранена."
    # A build number can refer to different commits. Skip the interruption
    # only when both complete signed trees match the freshly tested build.
    if [[ "$new_hash" == "$old_hash" ]] &&
        diff -qr "$work/build/HALEQ.driver" "$bundle" >/dev/null &&
        diff -qr "$work/$built_app" "$installed_app" >/dev/null; then
        printf 'Сборка %s уже установлена и проверена. Перезапуск Core Audio не нужен.\n' "$next"
        exit 0
    fi
    confirm_update || fail "Обновление отменено. Установка сохранена."
    check_update_lock
    sudo -v
    check_parents
    sudo /bin/mkdir -m 755 "$driver_stage" || fail "Проверьте предыдущее обновление в $driver_stage."
    locked=1
    app_stage=$(mktemp -d "$apps/.overtone-update.XXXXXXXX")
    new_app=$app_stage/$app_name
    new_driver=$driver_stage/HALEQ.driver
    cp -R "$work/$built_app" "$new_app"
    stage_driver
    check_pair "$new_app" "$new_driver" 0 "$new_hash"
    cmp -s "$work/build/HALEQ.driver/Contents/Helpers/Bridge" "$new_driver/Contents/Helpers/Bridge" ||
        fail "Подготовленный Bridge отличается от проверенной сборки."
    check_source_install "$old_hash"
    app_id=$(stat -f '%d:%i' "$new_app")
    driver_id=$(stat -f '%d:%i' "$new_driver")
    [[ $(stat -f '%d' "$installed_app") == "${app_id%:*}" && $(stat -f '%d' "$bundle") == "${driver_id%:*}" ]] ||
        fail "Невозможно сохранить прежние компоненты на том же томе."
    check_idle
    known_service || fail "Не удалось подтвердить службу Bridge."
    probe_audio || fail "Проверьте физический выход для музыки и оповещений и выполните bash check.sh."
    replacing=1
    sudo /bin/launchctl bootout system "$daemon"
    sudo /bin/mv "$bundle" "$driver_stage/previous"
    sudo /bin/mv "$new_driver" "$bundle"
    mv "$installed_app" "$app_stage/previous"
    mv "$new_app" "$installed_app"
    check_source_install "$new_hash"
    sudo /bin/launchctl bootstrap system "$daemon"
    known_service || fail "Не удалось запустить Bridge."
    reloaded=1
    if ! restart_audio; then reloaded=0; fail "Core Audio не перезапущен."; fi
    wait_audio || fail "Не удалось подтвердить физические выходы и связь с новым драйвером."
    replacing=0
    printf 'Установлена сборка %s (%s). Связь с драйвером есть. Откройте %s.\n' "$next" "$revision" "$installed_app"
)

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"
    update "$@"
fi

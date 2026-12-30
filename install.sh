#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/scripts/build.sh"

check_parents
check_update_lock
if [[ -f "$bundle/Contents/Info.plist" ]] && plutil -extract OvertonePackage raw -o - "$bundle/Contents/Info.plist" >/dev/null 2>&1; then
    fail "Для установки из пакета скачайте новый пакет. Для Homebrew выполните brew upgrade --cask overtone."
fi
[[ ! -e /Applications/Overtone.app && ! -L /Applications/Overtone.app ]] ||
    fail "Уже существует /Applications/Overtone.app. Проверьте, как была установлена эта копия."
if [[ -d "$bundle" && -f "$daemon" && -d "$installed_app" ]]; then
    fail "Overtone уже установлен. Для выбранной сборки выполните bash scripts/update.sh с её полным SHA. Без аргументов скрипт берёт ветку main. См. docs/updating.md."
fi
for path in "$bundle" "$daemon" "$installed_app"; do
    [[ ! -e "$path" && ! -L "$path" ]] || fail "Уже существует $path. Проверьте прежнюю установку через bash check.sh."
done
[[ ! -L "$apps" ]] || fail "Вместо ~/Applications обнаружена символическая ссылка."
mkdir -p "$apps"
[[ -d "$apps" && $(stat -f '%u' "$apps") == "$EUID" ]] || fail "Проверьте владельца ~/Applications."
build_project
source_dir=build/HALEQ.driver/Contents
dest=$bundle/Contents
cp "src/hal/$label.plist" "build/$label.plist"
plutil -lint "build/$label.plist"
printf 'Будут установлены приложение %s, драйвер %s и служба %s.\n' "$installed_app" "$bundle" "$daemon"
sudo -v
if sudo /bin/launchctl print "system/$label" >/dev/null 2>&1; then
    fail "Служба $label уже зарегистрирована. Сначала проверьте старую установку."
fi
check_parents
check_update_lock
if [[ ! -d "$hal" ]]; then sudo /usr/bin/install -d -o root -g wheel -m 755 "$hal"; fi

created_driver=0
created_daemon=0
created_app=0
rollback() {
    local status=$?
    trap - EXIT INT TERM
    set +e
    printf 'Установка не завершена.\n' >&2
    if (( created_daemon )); then
        # A signal can arrive after launchd registered the job but before
        # bootstrap returned. Keep the executable and plist until bootout.
        local service
        if [[ ! -f "$daemon" || -L "$daemon" ]] || ! cmp -s "build/$label.plist" "$daemon"; then
            printf 'Файл %s изменился. Оставляю установку для ручной проверки.\n' "$daemon" >&2
            exit "$status"
        fi
        if service=$(sudo /bin/launchctl print "system/$label" 2>/dev/null); then
            # Never remove a different job that claimed the same label.
            if ! awk -v file="$daemon" '$1 == "path" && $2 == "=" && $3 == file && NF == 3 { found=1 } END { exit !found }' <<< "$service"; then
                printf 'Не удалось подтвердить путь службы %s. Оставляю установку для ручной проверки.\n' "$label" >&2
                exit "$status"
            fi
            if ! sudo /bin/launchctl bootout system "$daemon" &&
                sudo /bin/launchctl print "system/$label" >/dev/null 2>&1; then
                printf 'Не удалось остановить службу %s. Файлы сохранены. Выполните bash uninstall.sh.\n' "$label" >&2
                exit "$status"
            fi
        fi
        sudo /bin/rm -f "$daemon"
    fi
    if (( created_driver )); then remove_bundle; fi
    if (( created_app )) && [[ -d "$installed_app" && ! -L "$installed_app" ]]; then
        local failed
        failed=$(mktemp -d build/partial.XXXXXXXX) && mv "$installed_app" "$failed/"
    fi
    exit "$status"
}
trap rollback EXIT
trap 'exit 130' INT TERM

# Reserve the application path without replacing any existing directory.
# Nothing in the user's home directory is installed with sudo.
mkdir "$installed_app"
created_app=1
cp -R "$built_app/Contents" "$installed_app/"
check_application "$installed_app"

# mkdir fails if another installation has already claimed this name.
sudo /bin/mkdir -m 755 "$bundle"
created_driver=1
sudo /usr/sbin/chown root:wheel "$bundle"
sudo /usr/bin/install -d -o root -g wheel -m 755 "$dest" "$dest/MacOS" "$dest/Helpers"
for path in MacOS/HALEQ Helpers/Bridge; do
    sudo /usr/bin/install -o root -g wheel -m 755 "$source_dir/$path" "$dest/$path"
done
if [[ -f "$source_dir/_CodeSignature/CodeResources" ]]; then
    sudo /usr/bin/install -d -o root -g wheel -m 755 "$dest/_CodeSignature"
    sudo /usr/bin/install -o root -g wheel -m 644 "$source_dir/_CodeSignature/CodeResources" \
        "$dest/_CodeSignature/CodeResources"
fi
sudo /usr/bin/install -o root -g wheel -m 644 "$source_dir/Info.plist" "$dest/Info.plist"
check_signatures "$bundle"
[[ ! -e "$daemon" && ! -L "$daemon" ]] || fail "Уже существует $daemon"
sudo /usr/bin/install -o root -g wheel -m 644 "build/$label.plist" "$daemon"
created_daemon=1
sudo /bin/launchctl bootstrap system "$daemon"
trap - EXIT INT TERM

printf 'Установлено %s. Служба запускается по запросу.\n' "$installed_app"
offer_reload

#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"

check_parents
dest=$bundle/Contents
for path in "$daemon" "$bundle" "$dest" "$dest/Info.plist" "$dest/MacOS" \
            "$dest/Helpers" "$dest/_CodeSignature"; do
    [[ ! -L "$path" ]] || fail "Отказ от удаления символической ссылки $path"
done
if [[ ! -e "$bundle" && ! -e "$daemon" ]]; then
    printf 'Файлы HALEQ в системе отсутствуют.\n'
    exit 0
fi
if [[ -e "$bundle" ]]; then
    [[ $(plutil -extract CFBundleIdentifier raw -o - "$dest/Info.plist") == local.haleq.driver ]] \
        || fail "Не удалось подтвердить принадлежность $bundle к HALEQ."
fi
if [[ -e "$daemon" ]]; then
    [[ $(plutil -extract Label raw -o - "$daemon") == "$label" &&
       $(plutil -extract ProgramArguments.0 raw -o - "$daemon") == "$helper" ]] \
        || fail "Содержимое $daemon не соответствует HALEQ."
fi

if [[ -x build/Player && ! -L build && ! -L build/Player ]]; then
    ./build/Player recover || fail "Остановите Player и восстановите физический выход перед удалением."
else
    printf 'Player для восстановления не найден. Выбраны физические устройства для звука и уведомлений? [д/N] '
    reply=
    if [[ -t 0 ]]; then read -r reply || true; fi
    case "$reply" in
        д|Д|да|Да|y|Y|yes) ;;
        *) fail "Выберите физический выход в настройках звука и повторите удаление." ;;
    esac
fi

printf 'Удаляю установленные компоненты HALEQ. Локальная сборка останется в build/.\n'
sudo -v
if sudo /bin/launchctl print "system/$label" >/dev/null 2>&1; then
    [[ -f "$daemon" ]] || fail "Отсутствует файл для проверки зарегистрированной службы $label."
    sudo /bin/launchctl bootout system "$daemon"
fi
if [[ -e "$daemon" ]]; then sudo /bin/rm "$daemon"; fi
if [[ -d "$bundle" ]]; then remove_bundle; fi
printf 'Драйвер и служба удалены.\n'
offer_reload

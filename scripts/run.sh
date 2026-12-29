#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"
[[ -t 0 && -t 1 ]] || fail "Запустите в Terminal."
if [[ ! -d "$bundle" || ! -e "$daemon" ]]; then
    printf 'Сначала нужен драйвер Overtone. В этой папке выполните bash install.sh, затем bash scripts/run.sh.\n'
    exit 1
fi
choose_player || fail "Не найден Player с подписью, соответствующей установленному драйверу."
printf 'Убедитесь, что выбраны обычные стереодинамики или наушники.\n'
printf 'Уменьшите громкость. Пока выбран виртуальный выход, клавиши громкости могут не работать.\n'
printf 'Enter — включить тестовый выход, Ctrl+C — отменить. '
read -r unused
previous=$(stty -g)
restore() {
    local result=$?
    trap - EXIT
    stty "$previous" 2>/dev/null || true
    if (( result != 0 )); then
        "$player" recover || printf 'В случае тишины выберите динамики в Настройках звука.\n' >&2
    fi
}
trap restore EXIT
"$player" run

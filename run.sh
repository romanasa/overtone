#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"
[[ -t 0 && -t 1 ]] || fail "Запустите в Terminal."
if [[ ! -d "$bundle" && ! -e "$daemon" ]]; then
    printf 'Сначала нужен драйвер HAL EQ Test. В этой папке выполните bash install.sh, затем bash run.sh.\n'
    exit 1
fi
[[ -x build/Player ]] || fail "Нужна папка build от той же установки. Не пересобирайте Player отдельно."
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
        ./build/Player recover || printf 'В случае тишины выберите динамики в Настройках звука.\n' >&2
    fi
}
trap restore EXIT
./build/Player run

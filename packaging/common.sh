# Shared by the two Installer preinstall scripts. Only the boot volume is supported.
fail() { printf 'Overtone: %s\n' "$*" >&2; exit 1; }
[[ $EUID == 0 && ${3:-} == / ]] || fail "Установите пакет на загрузочный диск Mac."

receipt=local.haleq.pkg
app=/Applications/Overtone.app
driver=/Library/Audio/Plug-Ins/HAL/HALEQ.driver
daemon=/Library/LaunchDaemons/local.haleq.bridge.plist
info=$driver/Contents/Info.plist
update=/Library/Audio/Plug-Ins/.overtone-update
[[ ! -e "$update" && ! -L "$update" ]] ||
    fail "Обновление из исходников уже идёт или было прервано. Сохраните $update для проверки."

if pgrep -x HALEqualizer >/dev/null || pgrep -f '/Overtone[.]app/Contents/Helpers/Player([[:space:]]|$)' >/dev/null; then
    fail "Остановите EQ и завершите Overtone через ⌘Q."
fi

for dir in /Applications /Library /Library/Audio /Library/Audio/Plug-Ins \
           /Library/Audio/Plug-Ins/HAL /Library/LaunchDaemons; do
    [[ ! -L "$dir" ]] || fail "Символическая ссылка вместо $dir."
    if [[ -e "$dir" ]]; then
        [[ -d "$dir" && $(stat -f '%u' "$dir") == 0 ]] || fail "Проверьте владельца $dir."
    fi
done

# A receipt can outlive the files. A completely empty destination is safe
# for a fresh install and an already completed removal.
roots=()
for path in "$app" "$driver" "$daemon"; do
    [[ ! -L "$path" ]] || fail "Символическая ссылка вместо $path."
    if [[ -e "$path" ]]; then roots+=("$path"); fi
done
if (( ${#roots[@]} == 0 )); then exit 0; fi

# Reject foreign files before making any changes. Use the previous package's
# receipt as an allowlist, never as arbitrary paths to feed to rm.
manifest=$(pkgutil --files "$receipt" | sed -e 's|^\./||' -e 's|^/||') ||
    fail "Существующая установка не из пакета. Удалите версию из исходников через uninstall.sh."
[[ -d "$driver" ]] || fail "Не найден установленный драйвер Overtone."
unsafe=$(find "${roots[@]}" \( ! -user root -o -name $'*\n*' -o \( ! -type f ! -type d \) \
                              -o \( -type f -links +1 \) \) -print)
[[ -z "$unsafe" ]] || fail "Проверьте владельцев и ссылки в установке Overtone."
paths=$(find "${roots[@]}" -depth -print)
while IFS= read -r path; do
    case "$path" in
        "$app" | "$app/"* | "$driver" | "$driver/"* | "$daemon") ;;
        *) fail "Неожиданный путь в установке." ;;
    esac
    if [[ -f "$path" && ${path##*/} == .DS_Store ]]; then continue; fi
    grep -Fqx -- "${path#/}" <<< "$manifest" || fail "В составе пакета не было $path."
done <<< "$paths"

value() { plutil -extract "$2" raw -o - "$1"; }
[[ $(value "$info" CFBundleIdentifier) == local.haleq.driver &&
   $(value "$info" OvertonePackage) == "$receipt" ]] || fail "Драйвер не принадлежит этому пакету."
codesign --verify --deep --strict "$driver" || fail "Повреждена подпись драйвера."
if [[ -e "$daemon" ]]; then
    [[ -f "$daemon" ]] && cmp -s "$daemon" "$(/usr/bin/dirname "$0")/local.haleq.bridge.plist" ||
        fail "Файл службы не соответствует Overtone."
fi

# The app may already have been moved to the Trash. If present, it must be
# the signed copy paired with this driver, including both player slices.
if [[ -e "$app" ]]; then
    [[ -d "$app" && $(value "$app/Contents/Info.plist" CFBundleIdentifier) == local.haleq.app ]] ||
        fail "По адресу $app установлено другое приложение."
    codesign --verify --deep --strict "$app" || fail "Повреждена подпись приложения."
    for arch in arm64 x86_64; do
        for component in App Player; do
            file=$app
            if [[ "$component" == Player ]]; then file=$app/Contents/Helpers/Player; fi
            hash=$(codesign -dvvv --architecture "$arch" "$file" 2>&1 | awk -F= '$1=="CDHash" {print $2}')
            [[ "$hash" =~ ^[0-9a-fA-F]{40}$ && "$hash" == "$(value "$info" "HALEQ${component}CDHash_$arch")" ]] ||
                fail "Подпись $file не соответствует драйверу."
        done
    done
fi

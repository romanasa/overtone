#!/bin/bash
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/build.sh"

check_parents
build_project
source_dir=build/HALEQ.driver/Contents
dest=$bundle/Contents
cat > "build/$label.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$label</string>
    <key>ProgramArguments</key><array><string>$helper</string></array>
    <key>UserName</key><string>nobody</string>
    <key>MachServices</key>
    <dict>
        <key>local.haleq.bridge</key><true/>
        <key>local.haleq.client</key><true/>
    </dict>
</dict>
</plist>
EOF
plutil -lint "build/$label.plist"
printf 'Будут установлены драйвер %s и служба %s.\n' "$bundle" "$daemon"
sudo -v
if sudo /bin/launchctl print "system/$label" >/dev/null 2>&1; then
    fail "Служба $label уже зарегистрирована. Сначала проверьте старую установку."
fi
check_parents
if [[ ! -d "$hal" ]]; then sudo /usr/bin/install -d -o root -g wheel -m 755 "$hal"; fi

created_driver=0
created_daemon=0
rollback() {
    local status=$?
    trap - EXIT INT TERM
    set +e
    printf 'Установка не завершена. Удаляю созданные этой попыткой файлы.\n' >&2
    if (( created_daemon )); then sudo /bin/rm -f "$daemon"; fi
    if (( created_driver )); then remove_bundle; fi
    exit "$status"
}
trap rollback EXIT
trap 'exit 130' INT TERM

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

printf 'Драйвер и служба установлены. Служба запускается по запросу.\n'
offer_reload

#!/bin/bash
# Run the real removal script against local files. All privileged actions
# and the Player are shims, including a pause during authentication.
set -euo pipefail
[[ $(uname -s) == Linux ]] || exit 0
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."
sandbox=$(mktemp -d /tmp/overtone-removal.XXXXXXXX)
trap 'rm -rf "$sandbox"' EXIT
export sandbox
mkdir "$sandbox/scripts"
cp uninstall.sh "$sandbox/"
sed -n '/^check_update_lock() {$/,/^}$/p' scripts/build.sh > "$sandbox/scripts/build.sh"
cat >> "$sandbox/scripts/build.sh" <<'SHIM'
hal=$sandbox/plugins/HAL
bundle=$hal/HALEQ.driver
helper=$bundle/Contents/Helpers/Bridge
daemon=$sandbox/service.plist
installed_app=$sandbox/Overtone.app
label=local.haleq.bridge
lock=$sandbox/plugins/.overtone-update
fail() { echo "$*" >&2; exit 1; }
check_parents() { [[ $hal == "$sandbox/plugins/HAL" ]]; }
choose_player() { player=/bin/true; }
codesign() { return 1; }
offer_reload() { [[ ! -e "$lock" ]]; }
stat() { command stat -c '%d:%i:%s:%Z' "$3"; }
plutil() {
    case "$2" in
        OvertonePackage) return 1 ;;
        CFBundleIdentifier) echo local.haleq.driver ;;
        Label) echo "$label" ;;
        ProgramArguments.0) echo "$helper" ;;
        *) fail "unexpected plist read" ;;
    esac
}
remove_bundle() { [[ -d "$lock" ]] && mv "$bundle" "$sandbox/removed"; }
sudo() {
    case "$1" in
        -v)
            case "$scenario" in
                replaced) mv "$bundle" "$sandbox/old"; cp -R "$sandbox/old" "$bundle" ;;
                modified) echo new > "$daemon" ;;
                competing) mkdir "$lock"; echo backup > "$lock/previous" ;;
            esac ;;
        /bin/mkdir) [[ $4 == "$lock" ]] && mkdir "$lock" ;;
        /bin/rmdir) [[ $2 == "$lock" ]] && rmdir "$lock" ;;
        /bin/launchctl)
            [[ -d "$lock" ]] || fail "unlocked launchctl"
            if [[ $2 == print ]]; then
                if [[ $scenario == foreign ]]; then echo 'path = /other'; else echo "path = $daemon"; fi
            else
                touch "$sandbox/bootout"
            fi ;;
        /bin/rm) [[ $2 == "$daemon" && -d $lock ]] && mv "$daemon" "$sandbox/removed.plist" ;;
        *) fail "unexpected sudo $1" ;;
    esac
}
SHIM
export scenario
for scenario in replaced modified competing foreign normal; do
    mkdir -p "$sandbox/plugins/HAL/HALEQ.driver/Contents"
    echo driver > "$sandbox/plugins/HAL/HALEQ.driver/Contents/Info.plist"
    echo old > "$sandbox/service.plist"
    if bash "$sandbox/uninstall.sh" > "$sandbox/log" 2>&1; then
        [[ $scenario == normal && -e "$sandbox/bootout" && -d "$sandbox/removed" && -f "$sandbox/removed.plist" ]]
    else
        [[ $scenario != normal && ! -e "$sandbox/bootout" && -f "$sandbox/service.plist" &&
           -d "$sandbox/plugins/HAL/HALEQ.driver" ]]
        case $scenario in
            replaced|modified) grep -q 'установка изменилась' "$sandbox/log" ;;
            competing) [[ $(cat "$sandbox/plugins/.overtone-update/previous") == backup ]] ;;
            foreign) grep -q 'путь службы' "$sandbox/log" ;;
        esac
    fi
    [[ $scenario == competing || ! -e "$sandbox/plugins/.overtone-update" ]]
    rm -rf "$sandbox/plugins"
    echo "PASS uninstall $scenario"
done

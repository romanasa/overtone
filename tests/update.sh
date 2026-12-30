#!/bin/bash
# No network, system installation, sudo or Core Audio. Exercise the actual updater
# with a local upstream, a simulated launchd and plain files in a disposable home.
set -euo pipefail
[[ $(uname -s) == Linux ]] || exit 0
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."
source scripts/update.sh
sandbox=$(mktemp -d /tmp/overtone-test.XXXXXXXX)
trap 'rm -rf "$sandbox"' EXIT
export HOME="$sandbox/test home" PATH=/usr/bin:/bin
export GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_CONFIG_COUNT
upstream=$sandbox/upstream
hal=$sandbox/Library/Audio/Plug-Ins/HAL
bundle=$hal/HALEQ.driver
label=local.haleq.bridge
daemon=$sandbox/Library/LaunchDaemons/$label.plist
app_name=Overtone.app
built_app=build/$app_name
apps=$HOME/Applications
installed_app=$apps/$app_name
installed_player=$installed_app/Contents/Helpers/Player
mkdir -p "$sandbox/bin" "$HOME" "$upstream/src/hal" "$sandbox/checkout"
cd "$upstream"
git init -q -b main
git config user.email test@example.org
git config user.name Test
echo service > "src/hal/$label.plist"
cat > verify-mac.sh <<'BUILD'
set -eu
[[ $scenario != build ]] || exit 1
version=$(cut -d= -f2 src/hal/Info.plist)
app=build/Overtone.app/Contents
driver=build/HALEQ.driver/Contents
mkdir -p "$app/MacOS" "$app/Helpers" "$driver/MacOS" "$driver/Helpers" "$driver/_CodeSignature"
printf 'CFBundleVersion=%s\nCFBundleIdentifier=local.haleq.app\n' "$version" > "$app/Info.plist"
printf 'CFBundleVersion=%s\nCFBundleIdentifier=local.haleq.driver\nHALEQAppCDHash=%040d\nHALEQPlayerCDHash=%040d\n' \
    "$version" "$version" "$version" > "$driver/Info.plist"
for path in "$driver/_CodeSignature/CodeResources" "$driver/MacOS/HALEQ" "$driver/Helpers/Bridge" "$app/MacOS/HALEqualizer"; do
    echo "$version" > "$path"
done
cat > "$app/Helpers/Player" <<PLAYER
#!/bin/bash
# $version
[[ \$1 == check && ( \$scenario != disconnected || $version == 6 ) ]] || exit 1
if [[ \$scenario == alerts ]]; then echo '[Overtone]  [оповещения]'; fi
PLAYER
chmod +x "$app/Helpers/Player"
if [[ $scenario == signature ]]; then echo damaged > "$driver/Helpers/Bridge"; fi
BUILD
export scenario=initial
for version in 5 6 7 8; do
    if [[ $version == 8 ]]; then git switch -qc beta; fi
    echo "CFBundleVersion=$version" > src/hal/Info.plist
    git add .
    git commit -qm "build $version"
    if [[ $version == 6 ]]; then bash verify-mac.sh; fi
done
beta=$(git rev-parse HEAD)
git clone -q "$upstream" "$sandbox/checkout/local"
cd "$sandbox/checkout/local"
echo preserve > verify-mac.sh
echo profile > "$HOME/profile"
echo private > untracked
# The transport shim sees only the updater's sanitized git environment.
cat > "$sandbox/bin/git" <<'TRANSPORT'
#!/bin/bash
set -eu
[[ $GIT_CONFIG_GLOBAL == /dev/null && $GIT_CONFIG_NOSYSTEM == 1 && $GIT_ALLOW_PROTOCOL == https ]]
args=()
for arg in "$@"; do
    if [[ $arg == https://github.com/romanasa/overtone.git ]]; then arg=$(dirname "$0")/../upstream; fi
    args+=("$arg")
done
GIT_ALLOW_PROTOCOL=file exec /usr/bin/git "${args[@]}"
TRANSPORT
chmod +x "$sandbox/bin/git"
export PATH=$sandbox/bin:$PATH

fail() { echo "$*" >&2; exit 1; }
check_parents() { [[ $hal == "$sandbox/"* ]]; }
require_supported_macos() { :; }
stat() { command stat -c "$2" "$3"; }
find() {
    local args=("$@")
    if [[ ${args[4]} == 0 ]]; then args[4]=$EUID; fi
    command find "${args[@]}"
}
plutil() { grep "^$2=" "$6" | cut -d= -f2; }
cdhash() {
    if [[ -d "$1" ]]; then printf '%040d' "$(plist_value "$1/Contents/Info.plist" CFBundleVersion)"
    else printf '%040d' "$(sed -n '2s/# //p' "$1")"; fi
}
codesign() { [[ -d ${!#} ]] || ! grep -q damaged "${!#}"; }
pgrep() { [[ $scenario == busy ]]; }
sleep() { :; }
if printf 'yes\n' | confirm_update >/dev/null; then fail "accepted piped confirmation"; fi
confirm_update() { [[ $scenario != decline ]]; }

sudo() {
    local tool=$1 arg i
    shift
    echo "$tool $*" >> "$sandbox/log"
    for arg in "$@"; do
        [[ $arg != /* || $arg == "$sandbox/"* || $arg == /tmp/overtone-update.????????/build/* ]] || fail "unsafe path"
    done
    case "$tool" in
        -v) ;;
        /bin/launchctl)
            case $1 in
                print) [[ -f $sandbox/service ]] && echo "path = $(cat "$sandbox/service")" ;;
                bootout) rm "$sandbox/service" ;;
                bootstrap)
                    echo "$daemon" > "$sandbox/service"
                    if [[ $scenario == bootstrap && $(cat "$bundle/Contents/MacOS/HALEQ") != 6 ]]; then return 1; fi ;;
                *) fail "$*" ;;
            esac ;;
        /usr/bin/install)
            local args=()
            while (( $# )); do
                case "$1" in -o|-g) shift 2 ;; *) args+=("$1"); shift ;; esac
            done
            command install "${args[@]}" ;;
        /bin/mv|mv)
            if [[ $scenario == move && $2 == "$bundle" && $1 != */previous ]]; then return 1; fi
            command mv "$@" ;;
        /bin/mkdir|/bin/rm) "$tool" "$@" ;;
        /usr/bin/killall) [[ $scenario != restart ]] ;;
        *) fail "unexpected sudo $tool" ;;
    esac
}

run_case() {
    local code expected=$2 restarts=$3
    scenario=$1
    shift 3
    rm -rf "$sandbox/Library" "$apps"
    mkdir -p "$apps" "$hal" "$(dirname "$daemon")"
    cp -R "$upstream/build/HALEQ.driver" "$bundle"
    cp -R "$upstream/$built_app" "$installed_app"
    cp "src/hal/$label.plist" "$daemon"
    echo "$daemon" > "$sandbox/service"
    case "$scenario" in
        package) echo OvertonePackage=local.haleq.pkg >> "$bundle/Contents/Info.plist" ;;
        link) ln -s "$HOME/profile" "$installed_app/link" ;;
        foreign) echo foreign > "$sandbox/service" ;;
        older) /usr/bin/git -C "$upstream" branch -f main beta~3 ;;
    esac
    : > "$sandbox/log"
    set +e
    ( update "$@" ) > "$sandbox/output" 2>&1
    code=$?
    set -e
    if [[ $scenario == older ]]; then /usr/bin/git -C "$upstream" branch -f main beta~1; fi
    if [[ $scenario == package ]]; then sed -i '/OvertonePackage/d' "$bundle/Contents/Info.plist"; fi
    if [[ $scenario == link ]]; then rm "$installed_app/link"; fi
    if [[ $expected == 6 ]]; then
        [[ $code != 0 ]]
        diff -r "$upstream/build/HALEQ.driver" "$bundle"
        diff -r "$upstream/$built_app" "$installed_app"
    else
        [[ $code == 0 && $(cat "$bundle/Contents/MacOS/HALEQ") == "$expected" ]]
        [[ $(cat "$installed_app/Contents/MacOS/HALEqualizer") == "$expected" ]]
    fi
    [[ $(grep -c killall "$sandbox/log") == "$restarts" ]]
    [[ ! -e ${hal%/*}/.overtone-update && -z $(command find "$apps" -name '.overtone-update*') ]]
    [[ $(cat "$sandbox/service") == "$daemon" || $scenario == foreign ]]
    [[ $(cat verify-mac.sh) == preserve && $(cat untracked) == private && $(cat "$HOME/profile") == profile ]]
    cmp "src/hal/$label.plist" "$daemon"
    case $scenario in
        move|bootstrap|restart|disconnected) grep -q 'Прежний комплект восстановлен' "$sandbox/output" ;;
        invalid|unknown|package|busy|link|older|build|signature|decline) [[ ! -s $sandbox/log ]] ;;
        alerts|foreign) if grep -q bootout "$sandbox/log"; then fail "unexpected bootout"; fi ;;
    esac
    echo "PASS update $scenario"
}
trap 'cat "$sandbox/output" "$sandbox/log" >&2' ERR
run_case main 7 1
run_case pinned 8 1 "$beta"
run_case invalid 6 0 --help
run_case unknown 6 0 0000000000000000000000000000000000000000
for item in package busy link older build signature decline alerts foreign move bootstrap; do
    run_case "$item" 6 0
done
run_case restart 6 1
run_case disconnected 6 2

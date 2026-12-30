#!/bin/bash
# No network, system installation, sudo or Core Audio. Exercise the actual updater
# with a local upstream, a simulated launchd and plain files in a disposable home.
set -euo pipefail
[[ $(uname -s) == Linux ]] || exit 0
cd -P "$(dirname "${BASH_SOURCE[0]}")/.."
bash tests/update-uninstall.sh
source scripts/update.sh
# Load only the shared guard. Sourcing build.sh itself requires macOS.
source <(sed -n '/^check_update_lock() {$/,/^}$/p' scripts/build.sh)
sandbox=$(mktemp -d /tmp/overtone-test.XXXXXXXX)
trap 'if [[ $? != 0 ]]; then cat "$sandbox/output" "$sandbox/log" >&2; fi; rm -rf "$sandbox"' EXIT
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
[[ \$scenario != broken-identical ]] || exit 1
if [[ \$scenario == alerts || \$scenario == misleading-name ]]; then echo '[Overtone]  [оповещения]'; fi
if [[ \$scenario == lost-during-probe ]]; then touch "\$missing_alerts"; fi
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
same_sha=$(git rev-parse HEAD~2)
previous_sha=$(git rev-parse HEAD~3)
git clone -q "$upstream" "$sandbox/checkout/local"
cd "$sandbox/checkout/local"
echo preserve > verify-mac.sh
echo profile > "$HOME/profile"
echo private > untracked

# Compile the actual route guard with simulated Core Audio properties. Device 2
# plays music and device 3 plays alerts, unless both roles share one device.
mkdir -p src/audio
export missing_alerts=$sandbox/Library/alerts-lost
cat > src/audio/Devices.h <<'DEVICES'
#include <cstdlib>
#include <cstring>
#include <unistd.h>
using AudioDeviceID = unsigned;
using UInt32 = unsigned;
constexpr unsigned kAudioHardwarePropertyDefaultSystemOutputDevice = 10;
constexpr unsigned kAudioDevicePropertyDeviceIsAlive = 11;
constexpr unsigned kAudioObjectPropertyScopeOutput = 12;
namespace heq::audio {
constexpr AudioDeviceID systemID = 1;
bool scenario(const char *name) { return !std::strcmp(std::getenv("scenario"), name); }
AudioDeviceID current() { return scenario("missing-music") ? 0 : 2; }
template<class T> T get(AudioDeviceID device, unsigned key) {
    if (device == systemID && key == kAudioHardwarePropertyDefaultSystemOutputDevice) {
        static unsigned reads = 0;
        if (scenario("missing-alerts") || !access(std::getenv("missing_alerts"), F_OK)) return 0;
        if (scenario("shared-output") || (scenario("changed-alerts") && reads++)) return 2;
        return 3;
    }
    return key == kAudioDevicePropertyDeviceIsAlive && !(device == 3 && scenario("dead-alerts"));
}
bool physical(AudioDeviceID device) {
    return device == 2 || (device == 3 && !scenario("alerts") && !scenario("virtual-alerts"));
}
int channels(AudioDeviceID device, unsigned scope) {
    if (scope != kAudioObjectPropertyScopeOutput || (device == 3 && scenario("unreadable-alerts"))) return -1;
    return device == 3 && scenario("empty-alerts") ? 0 : 2;
}
}
DEVICES
xcrun() {
    [[ $1 == clang++ && ${!#} == "$work/build/check-outputs" && $scenario != output-build ]] || return 1
    c++ -std=c++17 -Wall -Wextra -Werror -iquote "$PWD" -x c++ - -o "${!#}"
}

# The transport shim sees only the updater's sanitized git environment.
cat > "$sandbox/bin/git" <<'TRANSPORT'
#!/bin/bash
set -eu
[[ $GIT_CONFIG_GLOBAL == /dev/null && $GIT_CONFIG_NOSYSTEM == 1 && $GIT_ALLOW_PROTOCOL == https ]]
[[ -z ${GIT_SSL_CAINFO+x} && -z ${GIT_ASKPASS+x} && -z ${ALL_PROXY+x} ]]
if [[ ${1:-} == -C && ${!#} == --check-proxy ]]; then
    [[ $https_proxy == "http://test:example@proxy.invalid:8080" && $no_proxy == "localhost,.example.org" ]]
    [[ "$*" != *example@* ]]
    exit 0
fi
args=()
for arg in "$@"; do
    if [[ $arg == https://github.com/romanasa/overtone.git ]]; then arg=$(dirname "$0")/../upstream; fi
    args+=("$arg")
done
GIT_ALLOW_PROTOCOL=file exec /usr/bin/git "${args[@]}"
TRANSPORT
chmod +x "$sandbox/bin/git"
export PATH=$sandbox/bin:$PATH

(
    work=$sandbox
    export HTTPS_PROXY=http://test:example@proxy.invalid:8080 NO_PROXY=localhost,.example.org
    export ALL_PROXY=http://ignored.invalid GIT_SSL_CAINFO=/unused GIT_ASKPASS=/unused
    unset https_proxy no_proxy
    update_git --check-proxy
    export https_proxy="$HTTPS_PROXY" no_proxy="$NO_PROXY" HTTPS_PROXY=http://ignored.invalid NO_PROXY='*'
    update_git --check-proxy
)
echo 'PASS update HTTPS proxy and exclusions with isolated Git settings'
unset https_proxy HTTPS_PROXY no_proxy NO_PROXY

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
sleep() {
    if [[ $scenario == recovering-alerts ]]; then
        if [[ -e $missing_alerts ]]; then rm "$missing_alerts"; else touch "$missing_alerts"; fi
    fi
}
if printf 'yes\n' | confirm_update >/dev/null; then fail "accepted piped confirmation"; fi
confirm_update() {
    echo confirm >> "$sandbox/log"
    if [[ $scenario == lost-after-confirm ]]; then touch "$missing_alerts"; fi
    if [[ $scenario == locked-after-confirm ]]; then mkdir "${hal%/*}/.overtone-update"; fi
    [[ $scenario != decline ]]
}

sudo() {
    local tool=$1 arg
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
        /bin/mv)
            if [[ $scenario == move && $2 == "$bundle" && $1 != */previous ]]; then return 1; fi
            command mv "$@"
            if [[ $scenario == interrupt && $2 == "$bundle" && $1 != */previous && $BASHPID != "$$" ]]; then
                kill -TERM "$BASHPID"
            fi ;;
        /bin/mkdir|/bin/rm) "$tool" "$@" ;;
        /usr/bin/killall)
            if [[ $scenario == lost-through-rollback || $scenario == lost-after-update ]]; then
                if [[ $scenario == lost-after-update && $(cat "$bundle/Contents/MacOS/HALEQ") == 6 ]]; then
                    rm -f "$missing_alerts"
                else
                    touch "$missing_alerts"
                fi
            fi
            [[ $scenario != restart ]] ;;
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
        locked) mkdir "${hal%/*}/.overtone-update"; echo saved > "${hal%/*}/.overtone-update/previous" ;;
        locked-link) ln -s "$sandbox/absent" "${hal%/*}/.overtone-update" ;;
        same-number) echo stale > "$installed_app/Contents/old-resource" ;;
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
    if [[ $expected == 6 && $scenario != identical && $scenario != same-number ]]; then
        [[ $code != 0 ]]
        diff -r "$upstream/build/HALEQ.driver" "$bundle"
        diff -r "$upstream/$built_app" "$installed_app"
    else
        [[ $code == 0 && $(cat "$bundle/Contents/MacOS/HALEQ") == "$expected" ]]
        [[ $(cat "$installed_app/Contents/MacOS/HALEqualizer") == "$expected" ]]
        [[ ! -e "$installed_app/Contents/old-resource" ]]
    fi
    [[ $(grep -c killall "$sandbox/log") == "$restarts" ]]
    if [[ $scenario == locked ]]; then
        [[ $(cat "${hal%/*}/.overtone-update/previous") == saved ]]
    elif [[ $scenario == locked-link ]]; then
        [[ -L ${hal%/*}/.overtone-update ]]
    elif [[ $scenario == locked-after-confirm ]]; then
        [[ -d ${hal%/*}/.overtone-update ]]
    elif [[ $scenario == lost-through-rollback ]]; then
        grep -q 'Не удалось подтвердить возврат' "$sandbox/output"
        [[ -d ${hal%/*}/.overtone-update/HALEQ.driver ]]
        [[ -n $(command find "$apps" -type d -name '.overtone-update.*') ]]
    else
        [[ ! -e ${hal%/*}/.overtone-update && -z $(command find "$apps" -name '.overtone-update*') ]]
    fi
    [[ $(cat "$sandbox/service") == "$daemon" || $scenario == foreign ]]
    [[ $(cat verify-mac.sh) == preserve && $(cat untracked) == private && $(cat "$HOME/profile") == profile ]]
    cmp "src/hal/$label.plist" "$daemon"
    case $scenario in
        move|interrupt|bootstrap|restart|disconnected|lost-after-update) grep -q 'Прежний комплект восстановлен' "$sandbox/output" ;;
        invalid|unknown|package|busy|link|older|build|output-build|signature|identical|broken-identical|locked|locked-link)
            [[ ! -s $sandbox/log ]] ;;
        decline|locked-after-confirm) [[ $(cat "$sandbox/log") == confirm ]] ;;
        recovering-alerts)
            [[ ! -e "$missing_alerts" ]]
            if grep -q 'для оповещений' "$sandbox/output"; then fail "unexpected transient warning"; fi ;;
        alerts|*-alerts|missing-music|lost-during-probe)
            [[ ! -s $sandbox/log ]]
            case "$scenario" in
                missing-music) grep -q 'для музыки' "$sandbox/output" ;;
                changed-alerts) grep -q 'Аудиовыход изменился' "$sandbox/output" ;;
                *) grep -q 'для оповещений' "$sandbox/output" ;;
            esac ;;
        lost-after-confirm|foreign)
            grep -q '^confirm$' "$sandbox/log"
            if grep -q bootout "$sandbox/log"; then fail "unexpected bootout"; fi ;;
    esac
    echo "PASS update $scenario"
}
run_case main 7 1
run_case shared-output 7 1
run_case recovering-alerts 7 1
run_case misleading-name 7 1
run_case pinned 8 1 "$beta"
run_case identical 6 0 "$same_sha"
run_case broken-identical 6 0 "$same_sha"
run_case same-number 6 1 "$same_sha"
run_case downgrade 5 1 "$previous_sha"
run_case invalid 6 0 --help
run_case unknown 6 0 0000000000000000000000000000000000000000
for item in package busy link older build output-build signature decline alerts missing-alerts virtual-alerts changed-alerts \
            dead-alerts empty-alerts unreadable-alerts missing-music lost-during-probe lost-after-confirm foreign \
            locked locked-link locked-after-confirm move interrupt bootstrap; do
    run_case "$item" 6 0
done
run_case restart 6 1
run_case disconnected 6 2
run_case lost-after-update 6 2
run_case lost-through-rollback 6 2

#!/bin/bash
# Integration test on a clean, disposable Mac, after the package remover ran.
set -euo pipefail
[[ ${GITHUB_ACTIONS:-} == true && ${RUNNER_ENVIRONMENT:-} == github-hosted && ${RUNNER_OS:-} == macOS &&
   ${GITHUB_REPOSITORY:-} == romanasa/overtone && ${GITHUB_SHA:-} =~ ^[0-9a-f]{40}$ ]] || {
    echo "This test installs system components. Only run on disposable macOS runners." >&2
    exit 1
}
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/../scripts/build.sh"
source scripts/update.sh
[[ $(git rev-parse HEAD) == "$GITHUB_SHA" ]]
temp=$(mktemp -d /tmp/overtone-ci.XXXXXXXX)
trap 'rm -rf "$temp"' EXIT
# Reuse the exact checkout from Actions. No proxy, GitHub token or second
# network dependency inside a rollback test. tests/update.sh covers fetching.
fetch_update() {
    revision=$1
    [[ "$revision" == "$GITHUB_SHA" || "$revision" == 02d3111dbcea978ee3320526ae26872a7f41db34 ]]
    git archive --format=tar "$revision" | tar -xf - -C "$work"
}
work=$temp/old
mkdir "$work"
fetch_update 02d3111dbcea978ee3320526ae26872a7f41db34 # v1.0.0-beta.4
( cd "$work" && /bin/bash install.sh </dev/null )
check_source_install
known_service
old=$(cdhash "$bundle")
hashes=$(shasum -a 256 "$installed_app/Contents/MacOS/HALEqualizer" "$installed_player" "$helper" "$bundle/Contents/MacOS/HALEQ" "$daemon")

# CI has no physical output. Keep launchctl, signing and file moves real.
confirm_update() { :; }
restart_audio() { :; }
probe_audio() { "$installed_app/Contents/MacOS/HALEqualizer" --check-player; }
wait_audio() {
    probe_audio || return 1
    if [[ $inject == yes && $(cdhash "$bundle") != "$old" ]]; then
        touch "$temp/injected"
        return 1
    fi
}
# Both runs use the same signed artifacts from the preceding verify-mac.sh step.
verify_update() {
    [[ "$revision" == "$GITHUB_SHA" ]]
    mkdir "$work/build"
    cp -R "$built_app" build/HALEQ.driver "$work/build/"
}

inject=yes
set +e
( update "$GITHUB_SHA" ) > "$temp/log" 2>&1
code=$?
set -e
cat "$temp/log"
[[ $code != 0 && -f "$temp/injected" ]]
check_source_install "$old"
known_service
shasum -a 256 -c - <<< "$hashes"
inject=no
update "$GITHUB_SHA"
check_source_install "$(cdhash build/HALEQ.driver)"
known_service
probe_audio
cmp "$installed_player" "$built_app/Contents/Helpers/Player"
cmp "$helper" build/HALEQ.driver/Contents/Helpers/Bridge
# A retry with the exact same signed files should neither prompt nor move
# anything. Reject a prompt rather than silently approving a redundant update.
confirm_update() { return 1; }
identity=$(stat -f '%d:%i' "$installed_app" "$bundle")
update "$GITHUB_SHA"
[[ $(stat -f '%d:%i' "$installed_app" "$bundle") == "$identity" ]]
known_service
echo 'PASS identical source update without replacing components'
sudo /bin/launchctl bootout system "$daemon"
sudo /bin/rm "$daemon"
remove_bundle
mv "$installed_app" "$temp/"
echo 'PASS source update from beta 4, launchd, rollback and successful retry'

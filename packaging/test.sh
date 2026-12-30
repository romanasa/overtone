#!/bin/bash
# Exercise the exact release payload, only in disposable GitHub-hosted VMs.
set -euo pipefail
[[ ${GITHUB_ACTIONS:-} == true && ${RUNNER_ENVIRONMENT:-} == github-hosted && ${RUNNER_OS:-} == macOS ]] || {
    echo "This test installs system components. Only run on disposable macOS runners." >&2
    exit 1
}
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/../scripts/build.sh"
app=/Applications/Overtone.app
driver_info="$bundle/Contents/Info.plist"
dist="$PWD/build/dist"
packages=("$dist"/Overtone-*.pkg)
removers=("$dist"/Uninstall-Overtone-*.pkg)
[[ ${#packages[@]} == 1 && ${#removers[@]} == 1 ]]
(cd "$dist" && shasum -a 256 -c SHA256SUMS.txt)
absent() {
    for item in "$app" "$bundle" "$daemon"; do
        [[ ! -e "$item" && ! -L "$item" ]] || fail "Лишний файл $item"
    done
}
run_installer() {
    sudo /usr/sbin/installer -verboseR -pkg "$1" -target / || {
        sudo tail -n 160 /var/log/install.log | grep -iE 'overtone|haleq|preinstall|error|failed' || true
        return 1
    }
}
check_payload() {
    pkgutil --pkg-info local.haleq.pkg
    [[ $(plutil -extract OvertonePackage raw -o - "$driver_info") == local.haleq.pkg ]]
    local build_number
    build_number=$(plutil -extract CFBundleVersion raw -o - src/app/Info.plist)
    [[ $(plutil -extract CFBundleVersion raw -o - "$driver_info") == "$build_number" ]]
    [[ $(plutil -extract CFBundleVersion raw -o - "$app/Contents/Info.plist") == "$build_number" ]]
    cmp "src/hal/$label.plist" "$daemon"
    cmp LICENSE "$app/Contents/Resources/LICENSE.txt"
    cmp .agents/skills/overtone/SKILL.md "$app/Contents/Resources/skills/overtone/SKILL.md"
    "$app/Contents/Resources/overtone" --help | grep -F 'Overtone CLI v1'
    for item in "$app" "$app/Contents/Helpers/Player" "$bundle" "$helper"; do
        codesign --verify --deep --strict --all-architectures "$item"
    done
    for item in "$app" "$bundle" "$helper" "$daemon"; do
        test "$(stat -f '%u' "$item")" = 0
    done
    choose_player
    [[ $player == "$app/Contents/Helpers/Player" && $package_arch == "$(uname -m)" ]]
    build/test-selection "$player"
    "$app/Contents/MacOS/HALEqualizer" --check-player
    build/Overtone.app/Contents/MacOS/HALEqualizer --check-player
    local arch thin
    for arch in x86_64 arm64; do
        [[ $(cdhash "$app" "$arch") == "$(plutil -extract "HALEQAppCDHash_$arch" raw -o - "$driver_info")" ]]
        [[ $(cdhash "$player" "$arch") == "$(plutil -extract "HALEQPlayerCDHash_$arch" raw -o - "$driver_info")" ]]
        thin="$PWD/build/check-$arch"
        xcrun lipo "$helper" -thin "$arch" -output "$thin-bridge"
        xcrun lipo "$bundle/Contents/MacOS/HALEQ" -thin "$arch" -output "$thin-driver"
        LC_ALL=C grep -aFq "cdhash H\"$(cdhash "$player" "$arch")\"" "$thin-bridge"
        LC_ALL=C grep -aFq "cdhash H\"$(cdhash "$helper" "$arch")\"" "$thin-driver"
    done
    "$app/Contents/MacOS/HALEqualizer" --smoke-test
    "$app/Contents/MacOS/HALEqualizer" --smoke-test-en
    build/test-product "$bundle"
}
absent
xcrun clang++ -mmacosx-version-min=14.4 -std=c++17 tests/package.cpp \
    -framework CoreFoundation -framework CoreAudio -o build/test-product
xcrun clang++ -mmacosx-version-min=14.4 -std=c++17 -fobjc-arc tests/player_selection.mm \
    -framework Foundation -framework Security -o build/test-selection
run_installer "${packages[0]}"
check_payload
# An upgrade must leave the same binaries as a fresh install, even when
# testing a candidate that still shares its build number with a beta.
fresh_binaries=$(shasum -a 256 "$app/Contents/MacOS/HALEqualizer" "$app/Contents/Helpers/Player" \
    "$helper" "$bundle/Contents/MacOS/HALEQ")
run_installer "${packages[0]}"
check_payload
run_installer "${removers[0]}"
absent
build/test-selection --absent
echo 'PASS universal macOS installer, signatures, native app, plugin, reinstall and removal'

# Install each pinned release separately, then upgrade it in place.
check_upgrade() {
    local version=$1 previous_build=$2 sha=$3
    local previous="Overtone-$version.pkg"
    curl --fail --silent --show-error --location --proto '=https' --retry 3 --max-time 60 \
        "https://github.com/romanasa/overtone/releases/download/v$version/$previous" -o "build/$previous"
    printf '%s  %s\n' "$sha" "build/$previous" | shasum -a 256 -c -
    run_installer "$PWD/build/$previous"
    [[ $(plutil -extract CFBundleVersion raw -o - "$driver_info") == "$previous_build" ]]
    [[ $(plutil -extract CFBundleVersion raw -o - "$app/Contents/Info.plist") == "$previous_build" ]]
    build/test-selection "$app/Contents/Helpers/Player"
    build/Overtone.app/Contents/MacOS/HALEqualizer --check-player
    run_installer "${packages[0]}"
    shasum -a 256 -c - <<< "$fresh_binaries"
    check_payload
    run_installer "${removers[0]}"
    absent
    build/test-selection --absent
    echo "PASS editor with $version Player, package upgrade from $version and removal"
}

# Releases always test migrations. A manual verification can opt in.
if [[ ${GITHUB_REF_TYPE:-} == tag || ${OVERTONE_TEST_UPGRADES:-} == true ]]; then
    check_upgrade 1.0.0-beta.3 4 11bca99062fdba068d18d545eeacb6f5aa4eaac11b52d0abbf28c400bc996fef
    check_upgrade 1.0.0-beta.4 5 ba005554250d96bcaa5d4862b7dc5d0ca139c1b3eba258f21c873b25a54d160e
fi

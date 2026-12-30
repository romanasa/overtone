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
    cmp "src/hal/$label.plist" "$daemon"
    cmp LICENSE "$app/Contents/Resources/LICENSE.txt"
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
    build/test-product "$bundle"
}
absent
xcrun clang++ -mmacosx-version-min=14.4 -std=c++17 tests/package.cpp \
    -framework CoreFoundation -framework CoreAudio -o build/test-product
xcrun clang++ -mmacosx-version-min=14.4 -std=c++17 -fobjc-arc tests/player_selection.mm \
    -framework Foundation -framework Security -o build/test-selection
run_installer "${packages[0]}"
check_payload
run_installer "${packages[0]}"
check_payload
run_installer "${removers[0]}"
absent
build/test-selection --absent
echo 'PASS universal macOS installer, signatures, native app, plugin, reinstall and removal'

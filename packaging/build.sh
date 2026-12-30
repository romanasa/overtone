#!/bin/bash
# Build a single universal installer and a matching, payload-free remover.
set -euo pipefail
source "$(/usr/bin/dirname "${BASH_SOURCE[0]}")/../scripts/build.sh"
umask 022
build_project universal

version=$(plutil -extract OvertoneVersion raw -o - src/app/Info.plist)
build_number=$(plutil -extract CFBundleVersion raw -o - src/app/Info.plist)
[[ $build_number == "$(plutil -extract CFBundleVersion raw -o - src/hal/Info.plist)" ]] || fail "Разные номера сборок."
plutil -lint packaging/components.plist "src/hal/$label.plist"
temp=$(mktemp -d "$PWD/build/packaging.XXXXXXXX")
root=$temp/root
mkdir -p "$root/Applications" "$root$hal" "$root/Library/LaunchDaemons" "$temp/dist"
ditto "$built_app" "$root/Applications/$app_name"
ditto build/HALEQ.driver "$root$bundle"
install -m 0644 "src/hal/$label.plist" "$root$daemon"
check_application "$root/Applications/$app_name"
check_signatures "$root$bundle"

make_product() {
    local mode=$1 title=$2 id=$3 filename=$4
    local stage="$temp/$mode"
    local payload=(--nopayload)
    if [[ $mode == install ]]; then
        payload=(--root "$root" --ownership recommended --install-location / --component-plist packaging/components.plist)
    fi
    mkdir -p "$stage/scripts" "$stage/resources"
    install -m 0755 "packaging/$mode/preinstall" "$stage/scripts/preinstall"
    install -m 0644 packaging/common.sh "src/hal/$label.plist" "$stage/scripts/"
    cp "packaging/$mode/welcome.html" "$stage/resources/"
    pkgbuild "${payload[@]}" --identifier "$id" --version "$build_number" \
        --scripts "$stage/scripts" "$stage/component.pkg"
    cat > "$stage/Distribution.xml" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<installer-gui-script minSpecVersion="2">
  <title>$title</title>
  <welcome file="welcome.html" mime-type="text/html"/>
  <options customize="never" hostArchitectures="arm64,x86_64" require-scripts="false"/>
  <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
  <volume-check>
    <allowed-os-versions><os-version min="14.4"/></allowed-os-versions>
  </volume-check>
  <choices-outline><line choice="component"/></choices-outline>
  <choice id="component" visible="false" title="$title"><pkg-ref id="$id"/></choice>
  <pkg-ref id="$id" version="$build_number" onConclusion="RequireRestart">component.pkg</pkg-ref>
</installer-gui-script>
EOF
    productbuild --distribution "$stage/Distribution.xml" --resources "$stage/resources" \
        --package-path "$stage" "$temp/dist/$filename"
}
make_product install "Overtone $version" local.haleq.pkg "Overtone-$version.pkg"
make_product uninstall "Удаление Overtone" local.haleq.uninstall "Uninstall-Overtone-$version.pkg"
(cd "$temp/dist" && shasum -a 256 ./*.pkg > SHA256SUMS.txt && shasum -a 256 -c SHA256SUMS.txt)
if [[ -e build/dist || -L build/dist ]]; then mv build/dist "$temp/previous"; fi
mv "$temp/dist" build/dist
printf 'Пакеты готовы в build/dist. Для проверки загрузок используйте SHA256SUMS.txt.\n'

cask "overtone" do
  version "1.0.0-beta.3"
  sha256 "bf33f090496be96147e1292583b12392a3459e2303c4ad15cd68386892bf9da2"

  url "https://github.com/romanasa/overtone/archive/refs/tags/v#{version}.tar.gz"
  name "Overtone"
  desc "System-wide parametric equalizer with headphone profiles"
  homepage "https://github.com/romanasa/overtone"

  depends_on macos: ">= :sonoma"

  # Build both packages as the invoking user. Only macOS Installer needs sudo.
  installer script: {
    executable: "/bin/bash",
    args:       ["#{staged_path}/overtone-#{version}/packaging/build.sh"],
  }
  pkg "overtone-#{version}/build/dist/Overtone-#{version}.pkg"

  uninstall script: {
    executable: "/usr/sbin/installer",
    args:       [
      "-pkg", "#{staged_path}/overtone-#{version}/build/dist/Uninstall-Overtone-#{version}.pkg",
      "-target", "/"
    ],
    sudo:       true,
  }

  caveats <<~EOS
    Requires macOS 14.4 or later and the Xcode Command Line Tools.
    Restart your Mac to load the audio driver, then open /Applications/Overtone.app.
    Quit Overtone before upgrading or uninstalling, then restart your Mac.
  EOS
end

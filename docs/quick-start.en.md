# Overtone for macOS

Overtone applies parametric EQ to your Mac’s default stereo output. The HAL driver provides two output channels and no inputs. Audio processing, headphone search and profile editing run locally. You can edit profiles without installing the driver.

**[Download the 1.0 RC2 prerelease](https://github.com/romanasa/overtone/releases/tag/v1.0.0-rc.2)** to try the [changes in this guide](rc2.md). The [Homebrew tap](https://github.com/romanasa/homebrew-tap) builds the same RC2 release from source.

## Install or update

You need macOS 14.4 or later on Apple Silicon or Intel, and an administrator account. The installer adds the app to Applications, a virtual output to Core Audio and a system service called Bridge. The packages do not have an Apple Developer ID signature or Apple notarization. If Gatekeeper blocks installation, keep your current setup and leave the protection enabled.

Before changing the installation, finish calls, pause playback, stop EQ and quit Overtone with ⌘Q. Select a physical output for both audio and alerts in System Settings → Sound. Turn down the volume.

- **Public installer.** Download the matching installer, uninstaller and SHA256SUMS.txt from the same release. In their directory, run `shasum -a 256 -c SHA256SUMS.txt`. Both packages should report OK. Open the installer, authorize the changes and restart your Mac. You can install a newer package directly over an earlier package. To remove it, use the matching uninstaller and restart.
- **Public Homebrew cask.** With Homebrew and the Xcode Command Line Tools installed, run `brew install --cask romanasa/tap/overtone` as your regular user. For upgrades use `brew update && brew upgrade --cask overtone`. Homebrew automatically registers Bridge and restarts Core Audio on install, upgrade or reinstall. This briefly interrupts audio in all apps. Restart your Mac only if Homebrew asks you to or the Overtone output is missing. If RC2 already works, you don’t need to reinstall it. To remove it, run `brew uninstall --cask overtone` and restart your Mac.
- **Existing Git installation.** To install this release from Git, use the [pinned RC2 update command](updating.md#обновить-установку-из-git-до-rc2). Without a commit ID, the script fetches the current main branch. The script tests the new build, asks for confirmation, replaces the components and restarts Core Audio. This interrupts all Mac audio. If the new system check fails it attempts to restore the previous set. Use `bash uninstall.sh` from the installed revision for removal.

Keep using the same installation method for updates. If you switch methods, remove the old installation with its own uninstaller first.

## First listen

1. Connect your headphones. Open Overtone and press ⌘D to select them. Leave Overtone’s virtual output under the app’s control.
2. Check the model, ear pads and target on the suggested profile. You can search the catalog, start with Flat, or press ⌘O to import a profile. Check the proposed values before applying an import.
3. Turn down the volume and press ⌘R to enable EQ. Start playback quietly. Press ⌘B to compare with bypass. Pause playback before pressing ⌘R again to stop, especially on devices with software volume control.

| Task | In RC2 |
| --- | --- |
| Open settings | ⌘, then ⌘1 General, ⌘2 My Devices or ⌘3 Theme |
| Find and preview themes | ⌘F in Settings, then ↑ or ↓. Press Return to apply or Esc to close |
| Find a profile | ⌘F in the main window searches the current section. Return applies the first match. Esc clears the search |
| Save a personal copy | ⌘S |
| Undo a change, including a reset | ⌘Z |
| Compare and restore earlier filters for this device | Profiles → Version History… |
| Adjust five tone controls and compare A/B | ⌘U, then 1 for A or 2 for B. Press 3 to try a blind comparison |
| Reopen the first-run guide | Overtone → Quick Start… |

A/B level matching uses an estimate based on pink noise. The music may get louder when you leave the comparison. Auto-start EQ for Bluetooth headphones is optional and becomes available after the first successful manual start with that pair. Login, global shortcuts and CLI control are separate opt-ins.

## If sound disappears

Pause playback and take off your headphones. Check the output and volume before trying to play anything. If Overtone is waiting for headphones, reconnect the same pair. If it is waiting for stereo, end the call or choose a different microphone in the calling app.

Open Sound → Audio Diagnostics… to inspect the driver, selected path and recent player activity. A moving meter shows a signal inside the app. Only listening confirms that it reaches the headphones.

To return to direct sound, stop EQ and quit the app. Choose your speakers or headphones in System Settings → Sound and check volume before resuming. If the app is unresponsive, select the physical output there directly. Restart the Mac if necessary.

[Report a problem](https://github.com/romanasa/overtone/issues). Include the build, macOS version, output type and steps to reproduce it. Keep recordings, personal device names, identifiers and private profiles out of public reports.

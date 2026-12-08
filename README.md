 <p align="center">
  <picture>
    <img
      src="program_info/org.prismlauncher.PrismLauncher.svg"
      alt="Prism Launcher"
      width="34%"
    />
  </picture>
</p>

# XLuke44's Prism Launcher

This is my own fork of Prism Launcher 8.4. I originally made it for personal use, but decided to share it with everyone.

The goal of this fork is to make Prism Launcher lighter, reduce unnecessary overhead, and introduce various quality-of-life improvements.

I also want to keep things as local as possible. Translations work entirely offline, so there's no need for an internet connection. All instances also start offline by default.

Microsoft account login is optional, so you can use the launcher without signing in. I've also made my own default theme, while keeping the original Prism Launcher themes available.

This is a personal project, so development happens at my own pace and according to my own priorities.

Anyway, enjoy everyone ^w^ Have a great day/night

## What's New in 1.0.9.0

- Added a green downloaded-version indicator for Minecraft and supported mod-loader versions installed locally.
- Added persistent offline information caching for downloaded modpacks across the supported modpack catalogues.
- Made the Linux portable release bundle application runtime dependencies and load its libraries and Qt plugins from the portable directory.

## Previous Release: 1.0.8.0

- Added the ability to download all available Minecraft and supported mod-loader versions.
- Added multi-instance selection, allowing multiple instances to be managed together.
- Added the ability to reorder instance groups using drag and drop.
- Added an option to disable automatic validation globally or separately for individual instances.
- Added a toggle for enabling or disabling global Java arguments without removing the saved arguments.
- Made several interface improvements and adjustments.

## Global JVM Arguments Change

Global JVM arguments do not override per-instance arguments. Instead, they are prepended to the beginning of each instance's arguments at runtime.

Global Java arguments can also be disabled through the global settings without losing the saved arguments.

## Online Mode Warning

First launch of any instance with a Minecraft version or mod-loader version that hasn't been installed before will start in online mode.

## Supported Operating Systems

This fork supports only Windows and Linux. **There are no plans to support other operating systems.**

## Release Format

- Linux portable releases are built using `scripts/linux-build.bash`; `scripts/linux-compile.bash` performs a clean build.
- Windows portable releases are built using `scripts/windows-build.bat`; `scripts/windows-compile.bat` performs a clean build.

## APIs

This fork currently relies on Prism Launcher's Microsoft Application ID, as I have been unable to obtain one of my own. It will remain in use for the foreseeable future until I can secure a reliable replacement.

Starting with version 1.0.5.0, this fork uses its own CurseForge Core API key. Imgur support has also been removed entirely, along with all related code and API key configuration.

Starting with version 1.0.6.0, support for uploading logs to Pastebin has been dropped.

## Legal Disclaimer

This is an **independently maintained** fork of https://github.com/PrismLauncher/PrismLauncher , based on version **8.4**. It is **not** affiliated with or endorsed by the original Prism Launcher project or its contributors.

All original copyright notices, attributions, and third-party licence notices have been retained.

My original modifications are licensed under the **BSD 3-Clause License**, as specified in `LICENSE.txt`. This applies to my own contributions and does not change the licences of the original Prism Launcher code or third-party components.

All original licences and notices from Prism Launcher and its third-party components remain applicable to this fork. Each component retains its respective original licence, and all applicable licence terms must be respected when using, modifying, or redistributing this project. The BSD 3-Clause License mentioned above applies only to my original contributions and does not replace or alter any of the original licences.

I don't claim ownership of the original Prism Launcher project or its code. All credit for the original work belongs to its authors and contributors.

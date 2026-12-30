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

The goal of this fork is to make Prism Launcher lighter, reduce unnecessary overhead, and introduce various quality-of-life improvements, as well as to work better without internet connection.

I also want to keep things as local as possible. Translations work entirely offline, so there's no need for an internet connection. All instances also start offline by default.

Microsoft account login is optional, so you can use the launcher without signing in. I've also made my own default theme, while keeping the original Prism Launcher themes available.

This is a personal project, so development happens at my own pace and according to my own priorities.

Anyway, enjoy everyone ^w^ have a great day/night.

## Supported Operating Systems

This fork supports only Windows and Linux. **There are no plans to support other operating systems.**

## Release Format

- Linux portable releases are built using `scripts/linux-build.bash`; `scripts/linux-compile.bash` performs a clean build.
- Windows portable releases are built using `scripts/windows-build.bat`; `scripts/windows-compile.bat` performs a clean build.

## APIs

This fork currently relies on Prism Launcher's Microsoft Application ID, as I have been unable to obtain one of my own. It will remain in use for the foreseeable future until I can secure a reliable replacement.

Starting with version 1.0.5.0, this fork supports its own CurseForge Core API key. Imgur support has also been removed entirely, along with all related code and API key configuration.

Starting with version 1.0.6.0, support for uploading logs to Pastebin has been dropped.

## Legal Disclaimer

This is an **independently maintained** fork of https://github.com/PrismLauncher/PrismLauncher, based on version **8.4**. It is **not** affiliated with or endorsed by the original Prism Launcher project or its contributors.

All original copyright notices, attributions, and third-party licence notices have been retained.

My original modifications are licensed under the **BSD 3-Clause Licence** in `LICENSE.txt`. That licence applies only to original contributions authored by XLuke44. All original licences, copyright notices and attribution requirements from Prism Launcher and third-party components remain applicable and are retained in `COPYING.md` and the relevant source files.

I don't claim ownership of the original Prism Launcher project or its code. All credit for the original work belongs to its authors and contributors.

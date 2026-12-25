<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightCleaner icon">
</p>
<h1 align="center">LightCleaner</h1>
<p align="center">
  <strong>Safe, fast Windows cleaner, scheduler, startup manager and uninstaller.</strong><br>
  Standard mode with per-app levels (1 Minimal / 2 Standard / 3 Full) and a global "All apps" level, Expert mode with every rule, bundled Winapp2.ini. Portable single exe, no admin rights, no telemetry.
</p>
<p align="center">
  <a href="https://github.com/LightSuite/LightCleaner/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightCleaner?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#building"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Framework-Win32-24292F?style=for-the-badge&logo=windows&logoColor=white" alt="Win32"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightCleaner?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <a href="#features">Features</a> -
  <a href="#safety">Safety</a> -
  <a href="#install">Install</a> -
  <a href="#usage">Usage</a> -
  <a href="#screenshots">Screenshots</a> -
  <a href="#building">Building</a>
</p>
<p align="center">
  Created by <strong>Daniel Khadour</strong> ·
  <a href="https://github.com/LightSuite/LightCleaner">github.com/LightSuite/LightCleaner</a>
</p>

Native C++17 / Win32 portable toolkit with a custom light/dark UI following the Windows accent, DirectWrite text, parallel scanning and a single executable with the curated rules and the Winapp2.ini database embedded.

<p align="center">
  <img src="docs/screenshots/main.png" alt="LightCleaner - Clean page, Standard mode" width="820">
</p>

## Features

- **Standard mode (default)**: every detected app on the PC (curated apps with built-in rules first, then every app detected through Winapp2.ini) with one level selector:
  - `Off` - nothing cleaned.
  - `1 Minimal` - only `safe` rules (caches, temp, logs).
  - `2 Standard` - adds `privacy` rules (history, recent lists; never signs you out).
  - `3 Full` - adds `session` rules (cookies, site storage, logins). Asks a confirmation with Session Guard on; schedules never include sign-in rules.
  - **All apps** global level bar: one click applies `Off / 1 Minimal / 2 Standard / 3 Full` to everything.
  - **Options** per app opens a window with that app's individual rules.
- **Expert mode**: full tri-state rule tree grouped by category and Winapp2 section, instant search, risk badges, per-rule size/item counts, details pane with expanded targets, item preview with per-item checkboxes and exclusions.
- **Bundled Winapp2.ini**: 4,000+ community entries embedded as data (version 261121), detected per PC and treated as opt-in. Maintained with `scripts\check-winapp2.ps1`; optional custom rules and Winapp3.ini import from Settings.
- **Session Guard (default on)**: risk classifier (safe / privacy / session / aggressive) with session fingerprints for browsers (cookies, local storage, indexeddb, login data, local state), Spotify, Steam, Discord, Telegram and others. Sign-in rules start unchecked, require confirmation to enable and are never scheduled. Schedules can never include session or aggressive rules.
- **Safe deletion**: path validation (no drive roots, no profile/known folder roots, no traversal, no reparse point following), locked files skipped and reported (never kills processes), browser profile rules skipped cleanly, `.reg` backups before every registry delete, Recycle Bin for privacy/aggressive file rules, full CSV logs.
- **Scheduled cleaning**: per-user Windows Task Scheduler tasks (no admin), daily / every N days / weekly / at logon / when idle, skip on battery, skip in fullscreen apps, rule snapshot from the current Clean selection, tray notification, `--auto-clean --profile "<name>" --quiet` headless mode.
- **Startup manager**: HKCU/HKLM Run and RunOnce (64/32-bit views) and Startup folders, Task Manager style StartupApproved enable/disable, delete with registry backup, open file location, open registry key, admin-required flags.
- **Uninstaller + leftovers**: searchable installed-programs table, vendor uninstaller run with a pre-uninstall trace snapshot, leftover scan (folders, files, shortcuts, registry keys), review with checkboxes, remove to Recycle Bin with registry backups. Standalone "Scan leftovers" without uninstalling.
- **Installer**: `LightCleaner-v<version>-win64-setup.exe` installs for all users to `Program Files\LightCleaner` (administrator rights requested on Install), creates Desktop and Start Menu shortcuts, copies `Uninstall.exe` and registers the app in Windows Settings > Apps. On Finish it launches the installed app at normal (non-admin) rights when "Launch LightCleaner after installing" is checked. The uninstaller removes files, shortcuts, the autostart entry and the uninstall entry, and can optionally remove settings, logs and backups. Portable zip remains available.
- **Shortcuts**: first launch offers to create Desktop and Start Menu shortcuts (once; if they already exist, for example after an update, nothing is asked and both are refreshed to the current exe). A Settings > Application row creates/removes them at any time.
- **Exclusions**: user `PATH|...` and `REG|...` lines plus read-only Winapp2 rule exclusions.
- **Settings**: Session Guard, Recycle Bin mode, registry backups, show undetected entries, tray behaviour, start with Windows, log retention, rule database imports, about/attribution.
- **Fast**: native Win32, virtualized lists, worker-pool scanner, no web runtime, single exe (~5 MB). `--analyze --json <path>` dry-run for automation.

## Safety

LightCleaner is built around one rule: **never sign the user out**. Cookies, local storage, saved logins and app session data are classified `session`, start unchecked, require an explicit confirmation to enable manually and are stripped from every schedule and headless auto-clean. See `plan.md` (sections 4 and 12) for the full model.

## Install

1. Download `LightCleaner-v<version>-win64-setup.exe` from [Releases](https://github.com/LightSuite/LightCleaner/releases/latest) and run it. Windows asks for administrator rights to install for all users.
2. It installs to `Program Files\LightCleaner`, creates Desktop and Start Menu shortcuts and adds an uninstall entry in Windows Settings > Apps.
3. Uninstall from Windows Settings > Apps or `Uninstall.exe` in the install folder. It removes the program, shortcuts, autostart entry and uninstall entry; tick the option to also remove settings, logs and backups.

![LightCleaner Setup](docs/screenshots/installer.png)

Portable: `LightCleaner-v<version>-win64.zip` is the standalone exe; no installer needed. Run it from any folder; data stays in `%APPDATA%\LightCleaner`.

## Usage

- Run `LightCleaner.exe`. Pick levels per app in Standard mode or switch to Expert for individual rules, press **Analyze**, review sizes, press **Clean**.
- Close hides to the tray (setting); `--minimized` starts in the tray. Left-click the tray icon to open the compact quick panel (Boost card, Open, Analyze, schedules); double-click opens the main window; right-click toggles **Show quick panel** or quits.
- Command line: `--version`, `--quit`, `--auto-clean --profile "<name>" [--quiet]`, `--analyze [--profile "<name>"] --json <path>`.
- Data lives in `%APPDATA%\LightCleaner` (`config.ini`, `logs\`, `backups\registry\`, optional `rules\custom.ini`, `winapp3.ini`).

## Screenshots

![Clean - Standard mode](docs/screenshots/main.png)

![Expert tree, per-app Options window and Settings](docs/screenshots/collage.png)

## Building

Requires MinGW-w64 `g++` and `windres` (UCRT64 toolchain) in `PATH`.

```bat
scripts\build.bat
```

Builds `build\LightCleaner.exe`, `build\LightCleanerSetup.exe` (installer/uninstaller with the app embedded), and `build\LightCleaner-tests.exe`, runs the tests and prints `TEST_OK <n> checks` and `BUILD_OK`.

- `scripts\release-local.ps1 [-BackupDir <dir>]` packages `dist\LightCleaner-v<version>-win64.zip` + `.sha256`.
- `scripts\check-winapp2.ps1 [-Update]` reports whether the upstream Winapp2.ini is newer than the bundled snapshot, or replaces `data\winapp2.ini`.
- `scripts\make-icon.ps1` regenerates `resources\lightcleaner.ico` from code.

## Credits

- Created by **Daniel Khadour** — [LightSuite/LightCleaner](https://github.com/LightSuite/LightCleaner).
- Winapp2.ini snapshot from [MoscaDotTo/Winapp2](https://github.com/MoscaDotTo/Winapp2), licensed CC-BY-SA-4.0 (see `data/WINAPP2-NOTICE.txt`). Loaded as declarative data only.
- LightCleaner is MIT licensed (see `LICENSE`).

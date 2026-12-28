<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightCleaner icon">
</p>
<h1 align="center">LightCleaner</h1>
<p align="center"><strong>Safe, fast Windows cleaner, optimizer, debloater, scheduler, startup manager and uninstaller.</strong></p>
<p align="center">
  <a href="https://github.com/LightSuite/LightCleaner/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightCleaner?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightCleaner?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <img src="docs/screenshots/demo.gif" alt="LightCleaner levels, expert tree and boost" width="640">
</p>

## What it is

A portable native cleaner with the curated rules and the bundled Winapp2.ini database (4,000+ entries) embedded in a single exe. Production runs elevated by default (one UAC prompt at launch); DEV builds stay unelevated. No telemetry.

## Why

Deep cleaning should never sign you out of everything. LightCleaner classifies every rule by risk, keeps sign-in rules off by default and out of every schedule, and validates every target before deleting.

## Inspiration

CCleaner + CCEnhancer, Microsoft PC Manager and Revo Uninstaller — rebuilt native, portable and safe by default.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main.png" alt="LightCleaner clean page in Standard mode" width="820">
</p>
<p align="center">
  <img src="docs/screenshots/collage.png" alt="Expert tree, Options window and Settings" width="900">
  <img src="docs/screenshots/quick-panel.png" alt="LightCleaner tray quick panel" width="300">
</p>

## Features

- **Standard mode:** per-app levels — `1 Minimal` (safe), `2 Standard` (+privacy), `3 Full` (+session, with confirmation) — plus a global All-apps level bar.
- **Expert mode:** full tri-state rule tree, instant search, risk badges, item preview and exclusions.
- **Session Guard:** session rules (cookies, logins, site storage) start unchecked, require confirmation and are stripped from schedules and headless auto-clean.
- **Safe deletion:** path/reparse validation, locked files skipped and reported (processes are never killed automatically), `.reg` backups before registry deletes, Recycle Bin for privacy/aggressive file rules.
- **Schedules:** per-user Task Scheduler cleans, daily/weekly/at-logon/idle, with battery/fullscreen skips and tray notifications.
- **Startup manager & uninstaller:** Run/RunOnce + Startup folders with StartupApproved toggles; uninstaller with pre-trace and leftover scan/review/removal.
- **Optimize (Explorer & Windows):** 23 reversible tweaks in 5 categories, keeping Windows' default visuals and previews — icon/thumbnail caches, menu delay, Quick Access/Home/Gallery/sync options, folder-discovery skip, startup delay, CPU priority, multimedia/network responsiveness, Power Throttling, MMCSS Games priority, Game DVR off, hardware GPU scheduling, SysMain/WSearch/DiagTrack/Delivery Optimization/background Store apps, kernel cache, NTFS 8.3 names, svchost splitting and fast shutdown. A sticky bar offers **Check Safe** (marks the non-advanced tweaks for review) then **Apply Safe (N)** staggered with progress, plus **Revert all** to restore every saved original, **Rebuild caches** and **Restart Explorer**.
- **Debloat (reversible):** 87 rows in 10 categories — ads/suggestions, telemetry/diagnostics, Copilot/Recall/AI, Search/web, Start/Taskbar/Widgets, Explorer/OneDrive, privacy/device access, 23 preinstalled apps, 10 scheduled tasks and 10 background services. A one-click Safe preset covers 38 rows without uninstalling anything; Advanced rows confirm first. Every row captures the exact original (raw registry type/bytes, service state, task flag, package identity) write-ahead and restores it from the page (apps/OneDrive reinstall via winget/Store; failures stay retryable).

## Download

Run `LightCleaner-v<version>-win64-setup.exe` from [Releases](https://github.com/LightSuite/LightCleaner/releases/latest) for an all-users install, or take the portable zip and run the exe anywhere. Uninstall from Settings > Apps; settings/logs/backups in `%APPDATA%\LightCleaner` are removed only if you tick the option.

## Usage

Analyze, review sizes, Clean. Close hides to the tray (`--minimized` starts there); single-click the tray icon for the quick panel (Boost card, Analyze, schedules, Open). Headless: `--auto-clean --profile "<name>" --quiet` and `--analyze --json <path>`.

## Compatibility

Windows 10 22H2 / Windows 11 x64. The installed app requests administrator rights by default through a single UAC prompt at launch so cleaning, schedules, autostart and every Optimize tweak work without extra steps; declining UAC shows a clear message and exits. *-DEV.exe / `--dev` builds stay unelevated with isolated data and blocked system writes. Autostart runs as an elevated logon Task Scheduler task (no UAC prompt at sign-in); scheduled cleans run at the highest task level when created elevated.

## Building

Requires MinGW-w64 `g++`/`windres` (UCRT64) in `PATH`.

```bat
scripts\build.bat            :: full: app + setup + tests (TEST_OK, BUILD_OK)
scripts\build.bat skip-tests :: iteration: compile only, fast
scripts\check-winapp2.ps1    :: report/update the bundled Winapp2.ini snapshot
```

## Credits

Created by **Daniel Khadour**. Winapp2.ini snapshot from [MoscaDotTo/Winapp2](https://github.com/MoscaDotTo/Winapp2), CC-BY-SA-4.0, loaded as declarative data only (see `data/WINAPP2-NOTICE.txt`). Optimize tweak choices informed by [ExplorerTune](https://github.com/v2matosevic/ExplorerTune), [WinUtil](https://github.com/ChrisTitusTech/winutil) and [Winhance](https://github.com/memstechtips/Winhance). MIT — see [LICENSE](LICENSE).

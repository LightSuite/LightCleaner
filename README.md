<div align="center">

<img src="docs/screenshots/icon.png" alt="LightCleaner icon" width="96">

<h1>LightCleaner</h1>

<p><strong>Deep cleaning without the surprise sign-outs</strong></p>

<p>LightCleaner clears the junk Windows leaves behind, tunes Explorer and Windows with reversible tweaks, trims what you don't need, and keeps startup and leftovers under control — all in one portable exe.</p>

<p>Every rule is risk-classified and validated before anything is deleted. Sign-in rules stay off by default and out of every schedule, and every Optimize or Debloat change restores its exact original. No telemetry.</p>

<p>
  <a href="https://github.com/LightSuite/LightCleaner/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightCleaner?style=flat&label=release&color=08C" alt="Latest release"></a>
  <a href="#notes"><img src="https://img.shields.io/badge/Windows%2010%2022H2%20%7C%2011%20x64-4493F8?style=flat-square&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightCleaner?style=flat&color=08C" alt="MIT License"></a>
</p>

<p>
  <a href="https://github.com/LightSuite/LightCleaner/releases/latest">Download</a> ·
  <a href="#features">Features</a> ·
  <a href="#screenshots">Screenshots</a> ·
  <a href="#installation">Installation</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#building-from-source">Build from source</a> ·
  <a href="#notes">Notes</a>
</p>

</div>

<p align="center"><img src="docs/screenshots/demo.gif" alt="LightCleaner levels, expert tree and boost" width="100%"></p>

## Why LightCleaner

Most cleaners hide a single "clean everything" button that can wipe cookies and logins, sign you out of sites, or make changes you cannot undo. LightCleaner separates safe cleaning from session data, shows you what it will remove, and keeps every tuning or debloat change reversible.

| | LightCleaner | Typical one-click cleaner |
|---|---|---|
| Cookies, logins and site storage | Off by default, needs confirmation, never scheduled | Often included in a full clean |
| Optimize and Debloat changes | Original values saved and restored exactly | Mixed or not always reversible |
| Simpler cleaning levels | Minimal, Standard and Full per app, with a global bar | Usually one fixed set of rules |
| Bundled rules | 4,000+ Winapp2.ini entries embedded | Varies |
| Telemetry | None | Often bundled or opt-in |
| Price | Free, MIT | Often paid or bundled |

<sub>This compares the common pattern for bundled one-click cleaners; every product behaves differently.</sub>

## Table of contents

- [Why LightCleaner](#why-lightcleaner)
- [Features](#features)
- [Screenshots](#screenshots)
- [Installation](#installation)
- [Usage](#usage)
- [Building from source](#building-from-source)
- [Notes](#notes)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

## Features

**Cleaning**

- **Analyze before you clean:** scan, review the sizes, then clean with one button.
- **Clean at your level:** Standard mode turns cleaning into three per-app steps — **Minimal** stays safe, **Standard** adds privacy, **Full** adds sessions only after asking. The global bar applies the same level to every app.
- **Expert mode:** open the full tri-state rule tree with instant search, risk badges, item preview and exclusions.
- **Session Guard:** session rules — cookies, logins, site storage — start unchecked, require confirmation to enable, and are stripped from schedules and headless auto-clean, so deep cleaning never signs you out.
- **Bundled Winapp2.ini:** 4,000+ entries embedded. External `.ini` rules load only when you explicitly ask. Winapp3 rules map to Aggressive and are never part of a cleaning level.
- **Safe deletion:** path and reparse validation on scan and clean, `.reg` backups before registry deletes, Recycle Bin for privacy and aggressive rules, and locked files are skipped — processes are never killed automatically.

**Optimize & Debloat**

- **Reversible Explorer and Windows tuning:** 23 tweaks in 5 categories that keep Windows' default visuals and previews. Check **Safe** or **Standard**, then Apply with staggered progress; every tweak records its exact original value (raw registry type and bytes, service start type) and Revert restores it. Rebuild caches and Restart Explorer are one click away.
- **Debloat that never traps you:** 87 rows across ads, telemetry, Copilot/Recall, Start and Taskbar, Explorer/OneDrive, preinstalled apps, scheduled tasks and background services. A one-click **Safe** preset covers 38 rows without uninstalling anything; Advanced rows ask first. Every row saves its original write-ahead and restores from the same page, and apps and OneDrive reinstall on retry.
- **Protected areas stay protected:** Debloat never touches Defender, Windows Update, UAC, BitLocker, VBS, the firewall, visuals or prebuilt app packages it does not own.

**Schedules & Startup**

- **Scheduled cleans that stay sign-in free:** per-user Task Scheduler cleans daily, weekly, at logon or on idle, with battery and fullscreen skips, tray notifications and confirmation where needed. Session rules are never scheduled, and autostart runs as an elevated logon task with no sign-in UAC prompt.
- **Startup manager:** toggle Run/RunOnce and Startup folder entries through StartupApproved.
- **Uninstaller with leftover scan:** pre-trace an app, then scan, review and remove its leftovers. Locked files are skipped and reported, and processes are never killed automatically.

**Tray & automation**

- **Tray quick panel:** single-click the tray icon for Boost, Analyze, schedules and Open. Closing the window hides it to the tray; `--minimized` starts there.
- **Headless mode:** `--auto-clean --profile "<name>" --quiet` and `--analyze --json <path>`.
- **Settings, logs and backups:** stored in `%APPDATA%\LightCleaner`. Uninstalling removes that folder only if you tick the option.
- **No telemetry:** all cleaning, tuning and debloating run locally from the embedded rule set.

<details>
<summary>Full Optimize tweak list</summary>

23 reversible tweaks in 5 categories: icon and thumbnail caches, menu delay, Quick Access/Home/Gallery/sync options, folder-discovery skip, startup delay, CPU priority, multimedia and network responsiveness, Power Throttling, MMCSS Games priority, Game DVR off, hardware GPU scheduling, SysMain/WSearch/DiagTrack/Delivery Optimization/background Store apps, kernel cache, NTFS 8.3 names, svchost splitting and fast shutdown.

</details>

<details>
<summary>Full Debloat category list</summary>

87 rows in 10 categories: ads/suggestions, telemetry/diagnostics, Copilot/Recall/AI, Search/web, Start/Taskbar/Widgets, Explorer/OneDrive, privacy/device access, 23 preinstalled apps, 10 scheduled tasks and 10 background services.

</details>

## Screenshots

<p align="center"><img src="docs/screenshots/clean-standard.png" alt="Clean page in Standard mode with per-app levels" width="100%"></p>

<p align="center"><img src="docs/screenshots/optimize.png" alt="Optimize page with reversible tweaks" width="100%"></p>

<p align="center"><img src="docs/screenshots/debloat.png" alt="Debloat page with reversible rows and categories" width="100%"></p>

## Installation

Download the latest release from [GitHub Releases](https://github.com/LightSuite/LightCleaner/releases/latest).

| Asset | What it is |
|---|---|
| `LightCleaner-v<version>-win64-setup.exe` | Setup for all users. |
| `LightCleaner-v<version>-win64.zip` | Portable, no install. Run the exe anywhere. |

Uninstall from **Settings > Apps**. `%APPDATA%\LightCleaner` (settings, logs, backups) is removed only if you tick the option.

<details>
<summary>Elevation and background tasks</summary>

The installed app requests administrator rights by default with a single UAC prompt at launch, so cleaning, schedules, autostart and every Optimize tweak work without extra steps. Declining UAC shows a clear message and exits. Autostart runs as an elevated logon Task Scheduler task for no UAC prompt at sign-in, and scheduled cleans run at the highest task level when created elevated. `LightCleaner-DEV.exe` / `--dev` stays unelevated with isolated data and blocked system writes.

</details>

## Usage

| To… | Do this |
|---|---|
| Do a safe clean | Open **Clean**, choose a level in Standard mode, click **Analyze**, review sizes, then **Clean** |
| Deep-clean one app | Use that app's card in Standard mode, or switch to Expert mode and expand its rules |
| Find a specific rule | In Expert mode, use the instant search and open an item's preview or exclusion |
| Enable session cleaning | Explicitly tick a session rule and confirm; Session Guard keeps it out of schedules and auto-clean |
| Tune Windows | Open **Optimize**, check **Safe** or **Standard** tweaks, click **Apply**; **Revert** restores tracked originals |
| Rebuild caches or restart Explorer | Use the actions on the **Optimize** page |
| Debloat Windows | Open **Debloat**, use the **Safe** preset or pick rows, then apply; revert from the same page |
| Schedule a clean | Open **Schedule**, choose daily, weekly, logon or idle, plus battery and fullscreen skips and notifications |
| Manage startup apps | Open **Startup** and toggle Run/RunOnce or Startup folder entries |
| Uninstall an app with leftovers | Open **Uninstaller**, select the app, then scan and review its leftovers |
| Start minimized to tray | Run `LightCleaner.exe --minimized` |
| Run headless | `LightCleaner.exe --auto-clean --profile "<name>" --quiet` |
| Export an analysis as JSON | `LightCleaner.exe --analyze --json <path>` |

## Building from source

Requires MinGW-w64 UCRT64 with `g++` and `windres` on `PATH`.

```bat
scripts\build.bat            :: full: app + setup + tests (TEST_OK, BUILD_OK)
scripts\build.bat skip-tests :: iteration: compile only, fast
scripts\check-winapp2.ps1    :: report/update the bundled Winapp2.ini snapshot
```

To build, install, verify and launch the current production version locally:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\release-local-run.ps1
```

This closes the running app, runs the local release build and tests, packages the artifacts, installs the production build (showing UAC when needed), verifies the installed executable's SHA-256, and leaves the installed app running.


<details>
<summary>Under the hood</summary>

- Native Win32 C++17, owner-drawn DirectWrite UI, pure tested `src/core/` logic, no runtime network.
- Single-binary installer/app: `LightCleanerSetup.exe` is the same binary in setup mode, with no embedded payload.
- Windowless test/render harness (`build\qa\`), fake state only; DEV (`LightCleaner-DEV.exe` / `--dev`) isolates `%APPDATA%\LightCleaner-DEV` and `%TEMP%\LightCleaner-dev-sandbox`, fails closed if elevated, and blocks destructive targets and registry writes.
- Session Guard: `Risk=session` rules are never enabled by default, require confirmation, and are excluded from schedules and `--auto-clean`.

</details>

## Notes

- **Compatibility:** Windows 10 22H2 and Windows 11, x64.
- **Elevation:** the installed app asks for administrator rights at launch through one UAC prompt; declining exits with a clear message. Scheduled cleans and autostart use elevated Task Scheduler tasks.
- **Reversible changes:** Optimize and Debloat record originals before writing and restore them exactly; apps and OneDrive removed by Debloat reinstall on retry.
- **Safe defaults:** only builtin safe rules that default to on are selected, external Winapp2 rules start unchecked, and aggressive or Winapp3 rules are never part of a level.
- **Locked files:** skipped and reported. Processes are never killed automatically.
- **DEV sandbox:** `LightCleaner-DEV.exe` / `--dev` uses `%APPDATA%\LightCleaner-DEV` and `%TEMP%\LightCleaner-dev-sandbox`, stays unelevated and fails closed if elevated, and blocks destructive targets, registry writes and scheduled tasks.

## Contributing

Found a bug or have an idea? Open an issue on [LightCleaner issues](https://github.com/LightSuite/LightCleaner/issues).

## License

MIT License. Created by Daniel Khadour. See [LICENSE](LICENSE).

## Acknowledgements

- Winapp2.ini snapshot from [MoscaDotTo/Winapp2](https://github.com/MoscaDotTo/Winapp2), licensed CC-BY-SA-4.0, loaded as declarative data only. See `data/WINAPP2-NOTICE.txt`.
- Optimize tweak choices were informed by [ExplorerTune](https://github.com/v2matosevic/ExplorerTune), [WinUtil](https://github.com/ChrisTitusTech/winutil) and [Winhance](https://github.com/memstechtips/Winhance).
- Created and maintained by Daniel Khadour.

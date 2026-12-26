# LightCleaner - Agent Guide

LightCleaner is a tiny, native C++17/Win32 Windows cleaner, scheduler, startup
manager and uninstaller for the Light suite. Portable single exe, no installer,
service, driver, telemetry or admin requirement (elevated-only features are
flagged and skipped without admin). Custom-drawn Windows 11 style UI (DirectWrite
+ off-screen canvas, light/dark + accent follow the system).

## Portable agent rules (self-contained)

This repo is self-contained: these rules apply in any clone, on any machine, with any agent tool or none. Optional user-level or workspace-level rules may add to — never replace — this block; identical wording across layers is intentional (loaders merge texts, they do not enforce precedence), so a rule needed everywhere is repeated verbatim instead of referenced.

- Precedence: explicit user request > safety/Safe testing > this file > active repo skill > memory/history (never normative).
- Safe by default (phase 1): investigation, tests, subagents, audits and docs-only work do not launch/close/kill/elevate/install/schedule apps, send synthetic input, trigger UAC, or touch the user's live session. Pure tests, static review, sandbox runs and attach-only measurement only; report what was not verified live.
- Delivery (phase 2): only the parent session, only for code changes, only with the user present or on explicit request in this session. Subagents never deliver; they hand back build + checks + what was not verified live. A phase-2 code edit ends with the local rebuild installed/running (the copy this machine actually runs) left open for the user to test, with checks reported. Docs/rules-only and audit tasks end at phase 1 with a plain report.
- Context zoom in debugging, fixes and edits (micro/macro): zoom in (micro) = smallest repro and exact call site before changing code; zoom out (macro) = who contains/controls it, who consumes the result, and shared state (caches, registries, handles, config) before editing shared infrastructure. A symptom in several surfaces ⇒ shared layer, zoom out; in exactly one place ⇒ zoom in. Enumerate every consumer/writer and re-check aliasing, cache-key completeness and cross-context reuse. Declare the level when diagnosing (not for trivial edits). This condensed form is the portable method; a fuller method in optional user-level rules may expand it when present, never contradict it.
- Git/language: never commit/push/tag/publish unless explicitly asked; Conventional Commits in English. Chat in Spanish; code, docs and artifacts in English.
- Verification/tests by phase: while iterating, compile only (use the repo's fast/skip-tests build path when one exists) and run only the pure test exe when pure logic changed. The full gate — complete build, full test set, installer/sandbox and visual checks — runs at phase-2 delivery, pre-release or release only; never run slow or invasive suites per iteration. Report actual output; if a check was not run or failed, say so plainly.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build `build\LightCleaner.exe`, `build\LightCleanerSetup.exe` (installer/uninstaller) and `build\LightCleaner-tests.exe`, run tests (`TEST_OK`, `BUILD_OK`). `scripts\build.bat skip-tests` = compile only, does not run tests (iteration fast path) |
| `build\LightCleaner.exe` | Launch the app |
| `build\LightCleanerSetup.exe` | Installer UI (`--uninstall` for uninstaller UI; QA flags `--unattended --dir <path> --no-system [--no-shortcuts]`) |
| `build\LightCleaner.exe --minimized` | Start hidden in the tray (`--tray` alias) |
| `build\LightCleaner.exe --silent` | Start fully hidden: no window/tray/taskbar (`visible=0` in LightLink state; `show_window` command or second launch unsilences) |
| `build\LightCleaner.exe --auto-clean --profile "<name>" [--quiet]` | Headless scheduled clean |
| `build\LightCleaner.exe --analyze [--profile "<name>"] --json <path>` | Dry-run scan to JSON |
| `build\LightCleaner.exe --quit` / `--version` | Close running instance / print version |
| `scripts\check-winapp2.ps1 [-Update]` | Check/update bundled `data\winapp2.ini` from upstream |
| `scripts\release-local.ps1 [-BackupDir <dir>]` | Build, test, package zip + SHA-256 |

## Versioning

- Single source of truth: `src\app_version.h` (`LIGHTCLEANER_VERSION_*`).
- Window title `LightCleaner v<version>`; VERSIONINFO uses the same header.

## Architecture

- `src\main.cpp` - `wWinMain`: DPI, COM, AppUserModelID, CLI flags, single-instance
  mutex (`Local\LightCleaner.SingleInstance`), DirectWrite init, message loop.
- `src\app.*` - thin app wrapper owning `MainWindow`.
- `src\app_model.*` - `AppModel`: settings + rule database (embedded builtin rules
  RCDATA 301 + embedded winapp2.ini RCDATA 302 + optional custom/winapp3 files),
  app grouping, selection persistence, `--analyze` JSON writer.
- `src\auto_clean.*` - headless `--auto-clean` / `--analyze` flows (single-run
  mutex, Session Guard filtering, CSV log, tray notification, exit codes).
- `src\core\` (pure logic, unit-tested):
  - `rule.*` - Rule/FileKey/RegKey/ExcludeKey/DetectKey, RiskClass, RuleSource.
  - `ini_parser.*` - tolerant Winapp2-style INI parser.
  - `env_expand.*` - `%VAR%` expansion (with CCleaner aliases), path
    canonicalization, wildcard matching.
  - `rules_loader.*` - parse/merge sources, LangSecRef table, detection evaluation.
  - `rule_classifier.*` - risk classes + session/privacy/aggressive fingerprints.
  - `session_guard.*` - defaults, unattended filtering, warnings.
  - `clean_plan.*` - path/registry validation, admin detection, browser-process
    mapping, Recycle Bin preference.
  - `exclusions.*` - user `PATH|`/`REG|` exclusions + rule ExcludeKey matching.
  - `levels.*` - Standard-mode app groups (`build_app_groups`, `AppGroup`) and
    levels (`level_selection_for_group`, `derive_group_level`, `CleanLevel`).
  - `settings.*` - `AppSettings` (incl. `expert_mode`), `ScheduleProfile`, INI.
  - `schedule.*` - schedule validation, summaries, next-run calculation.
  - `format.*`, `report.*` - formatting and CSV reports.
  - `startup_logic.*`, `uninstall_logic.*` - pure startup/leftover helpers.
- `src\platform\` (Win32 integration):
  - `util.*`, `storage.*` - paths, known folders, atomic writes, RCDATA loading,
    backup dirs/log pruning.
  - `scan.*` - rule scanner (wildcard dir expansion, exclusions, validation) and
    rule cleaner (files + registry, `.reg` backup before delete, Recycle Bin).
  - `fs_clean.*`, `registry.*`, `reg_backup.*`, `process_state.*`.
  - `task_scheduler.*` - per-user Task Scheduler COM helper (`LightCleaner Auto
    Clean - <profile>`), no admin.
  - `startup.*` - Run/RunOnce (64/32) + Startup folders + StartupApproved +
    LightCleaner's own HKCU Run autostart.
  - `uninstall.*` - installed programs enumeration, vendor uninstaller runner,
    trace snapshot, leftover scan/remove.
  - `notify.*` - tray balloon notification (also headless).
  - `shell_integration.*` - Desktop/Start Menu `.lnk` creation/refresh/removal
    (IShellLinkW + FOLDERID_Desktop/FOLDERID_Programs).
- `src\setup\setup.cpp` + `resources\LightCleanerSetup.rc` + `src\setup\setup.manifest`
  - self-contained installer/uninstaller; embeds `build\LightCleaner.exe` as
    RCDATA 501; asInvoker manifest, self-elevates on Install/Uninstall and
    auto-continues the requested action (`--auto`) with the chosen flags; installs
    to `%ProgramFiles%\LightCleaner`, copies itself as `Uninstall.exe`, writes
    the HKLM Uninstall key, creates shortcuts; on Finish of a successful install
    with "Launch LightCleaner after installing" checked it starts the installed
    app unelevated by duplicating the desktop shell's token
    (`CreateProcessWithTokenW`, explorer.exe fallback); uninstall runs cleanup
    from `%TEMP%\LightCleanerUninstall.exe` and self-deletes.
- `src\ui\` (custom-drawn Win32 UI):
  - `theme.*`, `text.*`, `gfx.*`, `ui_style.h`, `app_icon.*`, `tray.*`,
    `themed_menu.*`, `widgets.*`, `dialogs.*` - shared suite foundations, themed
    modal dialogs (never `MessageBoxW`).
  - `main_window.h/.cpp` - window, sidebar nav, header, layout, painters, input,
    custom tray flyout (`LightCleaner.TrayMenu`: left click opens the quick
    panel when `tray_mini_layout` is on, double click opens the window, right
    click shows the themed context menu), background message routing.
  - `clean_view.cpp` - Standard mode (All apps global level bar, per-app levels,
    Options dialog) and Expert mode (tri-state tree, search, details pane, items
    preview, exclude), Analyze/Clean engine (ScanPool workers, clean thread,
    logs).
  - `schedule_view.cpp`, `startup_view.cpp`, `uninstall_view.cpp`,
    `exclusions_view.cpp`, `settings_view.cpp`, `app_options.cpp`.
  - `scan_pool.*` - worker pool posting `WM_APP_SCAN`.
- `data\builtin_rules.ini` - curated rules (embedded RCDATA 301).
- `data\winapp2.ini` - bundled Winapp2.ini snapshot (embedded RCDATA 302) and
  `data\WINAPP2-NOTICE.txt` (RCDATA 303, CC-BY-SA-4.0 attribution).
- `scripts\build.bat` + `build-incremental.ps1` - MinGW C++17 incremental build.
- `src\tests\` - test_main + test_rules, test_data, test_platform, test_system,
  test_levels.

## Invariants

- **Session Guard**: session rules (`Risk=session`) are never selected by
  default, require a confirmation dialog to enable manually, and are never
  included in schedules or `--auto-clean` (hard filter in UI, core and CLI).
  Winapp3 rules are aggressive and gated behind Expert mode + confirmation.
- **Safe defaults**: only builtin `safe` rules with `Default=on` start checked;
  every external Winapp2 entry starts unchecked.
- **Standard mode = levels**: `enabled_rule_ids` is the single source of truth;
  levels are derived (`level_selection_for_group` / `derive_group_level` /
  `global_std_level`). Level 1 = safe, 2 = safe+privacy, 3 = +session
  (confirmation), aggressive never part of levels. Standard groups list every
  detected app (curated first, then Winapp2-detected).
- **Path safety**: `delete_target_block_reason` / `registry_target_block_reason`
  must stay enforced in scan and clean; never follow reparse points; never kill
  processes automatically (manual clean may prompt to close running apps whose
  targets are selected, then close them; schedules/auto-clean never close apps);
  skip locked files and report them. Browser profile rules are skipped while
  their browser process is running (cleaning live cache/Service Worker data
  breaks pages until reload); Boost excludes them from its preview too. Recycle Bin failures are
  reported as failed, never escalated to permanent deletion. HKLM/HKCR/HKU/HKCC
  registry writes and machine-wide file rules are skipped without elevation.
  Aggressive/Winapp3 rules in batch (group) toggles require a confirmation.
- **Registry**: export `.reg` backup before any key/value delete (skip delete if
  backup fails and a backup dir was requested); HKLM skipped unless elevated.
- Shortcuts: first interactive launch offers Create shortcuts / Not now once
  (`shortcuts_prompted`); when both Desktop and Start Menu shortcuts already
  exist they are refreshed silently (never prompt again on updates); Settings >
  Application toggles them. Installer/Uninstaller remove them too.
- No hardcoded user paths or drive letters; data under `%APPDATA%\LightCleaner`.
  The app, rules, tests and scripts must work for any Windows user: resolve
  everything through `%APPDATA%`, `%LOCALAPPDATA%`, `%TEMP%`, `%WinDir%`, shell
  known folders and env variables (`expand_env_vars`, `util.*`). Never commit
  machine-specific paths, user names, installed-app lists, registry dumps,
  config/log/test output or unsanitized screenshots to the public repo.
  `docs/screenshots/main.png` and `collage.png` are captured from a fresh
  default profile (no personal paths/usernames); never replace them with
  captures of a real user profile. Credits (Daniel Khadour + repository link)
  stay in the README, LICENSE and Settings > About card.
- No admin required; no telemetry; no runtime network access.
- UI: theme follows Windows light/dark + accent (no theme switch), 4/8/12/16
  spacing, >= 8 px gutters, distinct text hierarchy, custom dialogs, Fluent
  glyphs, virtualized/scrolled lists, hit rects from the same Layout pass.
- Never commit, push, tag or publish releases unless the user explicitly asks.

## Delivery

- Delivery (phase 2 only, parent session; see Portable agent rules above):
  for code changes, end with the freshly built app running (`build\LightCleaner.exe`)
  left open for inspection; report any check that was not run or failed.
  Subagents and docs-only tasks stop at phase 1.
- Phase 2 only: stop the running instance before building (the linker cannot
  overwrite the running exe). In phase 1, report the lock instead of killing it.

## Verification

- `scripts\build.bat` ends with `TEST_OK <n> checks` and `BUILD_OK` (zero warnings).
- Tests cover parser/rules/classifier/guard/plan/exclusions, settings/schedule/
  format/report/startup logic/uninstall logic, sandbox scan/clean/registry
  backup (temp dirs + HKCU\Software\LightCleanerTests only), Task Scheduler
  create/query/delete, app levels/grouping.
- Manual matrix: Standard levels + global level bar + Options dialog, Expert
  tree search/details/items/preview/exclude, Session Guard confirmation,
  Analyze sizes, schedule create/Run now/auto-clean, startup toggle/delete,
  uninstaller leftovers scan, exclusions add/remove, settings toggles, light/dark
  captures, resize/min size.

## Skills

- `skills\lightcleaner-engineering\SKILL.md` - safety/implementation invariants
  plus lessons from audits (COM per thread, no permanent escalation, per-target
  admin gating, reparse checks, StartupApproved per hive, leftover heuristics).
- `skills\lightcleaner-ui\SKILL.md` - UI rules, visual gate, modal dialog
  lifecycle, exact-pixel icons, min-size layouts.
- `skills\lightcleaner-qa\SKILL.md` - safe sandbox QA, UI automation via
  PostMessage/PrintWindow, AV/temp-cleaner pitfalls.
- `skills\lightcleaner-release\SKILL.md` - version, packaging, repo hygiene,
  git/GitHub prerelease workflow.
- `docs\memory.md` - short non-normative handoff log (newest/current entries
  operative; promote lasting invariants into this file or a skill).

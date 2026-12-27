# LightCleaner - Agent Guide

Tiny native C++17/Win32 cleaner, scheduler, startup manager, uninstaller.
Portable exe + optional all-users installer (UAC; `%ProgramFiles%\LightCleaner`);
no service/driver/telemetry/admin for the app (elevated-only parts flagged/
skipped without admin). Owner-drawn Win11 UI (DirectWrite, off-screen canvas).

## Standalone rules (condensed)

- Precedence: user request > safety/Safe testing > this file > active
  skill > memory/history (never normative); fix a conflicting lower copy
  in the same task. Repo works without any outer file.
- Phase 1 (default; investigation/tests/subagents/audits/docs): never
  launch/close/kill/elevate/install/schedule, synthetic input, UAC, or
  touching the live session; pure tests/static review/temp-sandbox only.
- Phase 2: parent only, code changes only, user present or explicit
  request; subagents never deliver (build + checks + not verified live).
- Debugging zoom: one-place = smallest repro + exact call site; multi-
  surface = shared layer. Before editing shared state (scan/clean pipeline,
  registries, caches, config) enumerate every consumer/writer; no pointer
  held across mutating calls; cache key covers every affecting input.
- Git/language: never commit/push/tag/publish unless asked; Conventional
  Commits English. Chat Spanish; artifacts English.
- Tests by phase: iterating = `skip-tests` + pure tests if pure logic
  changed; full gate only at delivery/pre-release/release. Real output;
  plainly state what was not run/failed.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build app+setup+tests, run tests (`TEST_OK`/`BUILD_OK`); `skip-tests` = compile only |
| `build\LightCleaner.exe` | Launch; flags `--minimized`/`--tray`, `--silent`, `--quit`, `--version` |
| `build\LightCleaner.exe --auto-clean --profile "<name>" [--quiet]` / `--analyze [--profile "<name>"] --json <path>` | Headless clean / dry-run JSON |
| `build\LightCleanerSetup.exe` | Installer UI; `--uninstall`; QA `--unattended --dir <path> --no-system [--no-shortcuts]` |
| `scripts\check-winapp2.ps1 [-Update]` · `scripts\release-local.ps1 [-BackupDir <dir>]` | Winapp2 snapshot check/update · build+test+package zip/setup+SHA-256 |

Version source: `src\app_version.h`; title/VERSIONINFO derive from it.

## Module map

- `src\main.cpp` - `wWinMain` (DPI, COM, AppUserModelID, CLI, single-instance mutex, message loop).
- `src\app.*` wrapper owning `MainWindow`; `src\app_model.*` settings + rule DB (301/302 + custom/winapp3), grouping, selection, `--analyze` JSON; `src\auto_clean.*` headless flows (mutex, Session Guard filter, ordered TXT log, legacy CSV readable).
- `src\core\` (pure, tested): `rule`, `ini_parser`, `env_expand`, `rules_loader`, `rule_classifier`, `session_guard`, `clean_plan`, `exclusions`, `levels`, `settings`, `schedule`, `format`/`report`, `startup_logic`, `uninstall_logic`.
- `src\platform\`: `util`/`storage`, `scan` (scanner+cleaner, `.reg` backup, Recycle Bin), `fs_clean`, `registry`, `reg_backup`, `process_state`, `task_scheduler`, `startup`, `uninstall`, `notify`, `shell_integration`, `lightlink` (vendored; protocol in `LightSuite\AGENTS.md`).
- `src\setup\setup.cpp` (+`.rc`/`.manifest`) installer/uninstaller: embeds app (501), `asInvoker` + self-elevate `--auto`, HKLM key, shortcuts, unelevated Finish launch via shell token; uninstalls from `%TEMP%` copy, self-deletes.
- `src\ui\`: `theme`/`text`/`gfx`/`ui_style.h`/`app_icon`/`tray`/`themed_menu`/`widgets`/`dialogs` (never `MessageBoxW`), `main_window` (+tray flyout), `clean_view` (Standard/Expert, ScanPool), `schedule/startup/uninstall/exclusions/settings_view`, `app_options`.
- `data\` builtin rules (301), winapp2 (302), notice (303). `scripts\` build (MinGW). `src\tests\`: main/rules/data/platform/system/levels tests.

## Invariants - safety and data protection (never soften)

- **Session Guard**: `Risk=session` rules never selected by default, manual enable requires confirmation, never in schedules or `--auto-clean` (hard filter in core, UI and CLI). Winapp3 = aggressive, Expert mode + confirmation only.
- **Safe defaults**: only builtin `safe` + `Default=on` start checked; every external Winapp2 entry starts unchecked.
- **Levels**: `enabled_rule_ids` is the single source of truth; levels derived. 1 = safe, 2 = safe+privacy, 3 = +session (confirmation); aggressive/Winapp3 never in levels. Standard lists every detected app (curated first).
- **Path safety**: `delete_target_block_reason`/`registry_target_block_reason` enforced in scan and clean; never follow reparse points at any path segment; never kill processes automatically; skip locked files and report them; HKLM/HKCR/HKU/HKCC and machine-wide targets skipped without elevation.
- **Never delete live shell/association state** (hard-blocked in `clean_plan.cpp`, Aggressive in `rule_classifier.cpp`): `Explorer\FileExts/Taskband/Streams/StartPage*/ComDlg32`, `UFH\SHC`, `Shell Extensions\Cached`, `BagMRU/Bags`, `HKCU\Software\Classes\MIME\Database\Content Type`, every `HKCU\Software\Classes\.ext`, live shell packages (`MicrosoftWindows.Client.CBS_*\LocalState\EBWebview`, `AppData`, `ShellExperienceHost_*\LocalCache`). Builtin `windows.recent` keeps only `OpenSavePidlMRU`. Browser `favicon`/`bookmark` targets (favicons, `Bookmarks.bak`, backups) are Aggressive, never in Standard levels.
- **Processes**: manual clean may prompt once to close running apps whose targets are selected (close only, never reopen); schedules, `--auto-clean` and Boost never close apps. Browser profile rules skipped while their browser runs (also excluded from Boost preview).
- **Recycle Bin never escalates**: failures reported as failed/skipped, never permanent deletion fallback.
- **Registry**: `.reg` export before any key/value delete; skip delete if backup fails and a backup dir was requested; HKLM skipped unless elevated.
- **Batch toggles** (group/category/All rules) follow Standard defaults silently, never prompt for or enable aggressive/Winapp3/Session; single-rule and direct `set_rules_enabled` keep Include/Skip aggressive/Cancel unless `suppress_alerts` is on.
- **Shortcuts**: prompted once on first interactive launch (`shortcuts_prompted`); existing Desktop+Start Menu shortcuts refreshed silently; Settings > Application toggles; installer/uninstaller remove them.
- **No hardcoded user paths/drives**: resolve via `%APPDATA%` (data), `%LOCALAPPDATA%`, `%TEMP%`, `%WinDir%`, known folders, env vars. Never commit machine-specific paths, usernames, app lists, registry dumps, config/logs or personal screenshots; `docs\screenshots\` only from a fresh default profile. Credits stay in README/LICENSE/About.
- No admin required, no telemetry, no runtime network; rule files are declarative data, never downloaded or executed.

## Delivery (this repo's recipe)

- Phase 2 (parent, code changes): stop the running instance first
  (linker lock; phase 1 reports it, never kills), rebuild, end with the
  fresh `build\LightCleaner.exe` running, verified process/window +
  SHA-256 vs latest build. On failure/block, real output + which build
  remains. Docs/audit end at phase 1.

## Verification

- `scripts\build.bat` ends `TEST_OK <n> checks` + `BUILD_OK`, zero warnings.
- Tests: parser/rules/classifier/guard/plan/exclusions/logic, sandbox scan/clean/registry (temp + `HKCU\Software\LightCleanerTests` only), Task Scheduler, levels/grouping.
- Manual: Standard levels/bar/Options, Expert tree/search/details/items, Session Guard, Analyze, schedule/auto-clean, startup, leftovers, exclusions, settings, light/dark, min size.

## Skills and canonical pointers

- `skills\lightcleaner-engineering\SKILL.md` - implementation invariants + shared state.
- `skills\lightcleaner-ui\SKILL.md` - UI rules, the single measures table, visual gate.
- `skills\lightcleaner-qa\SKILL.md` - repo QA cases (sandbox/automation safety).
- `skills\lightcleaner-release\SKILL.md` - release checklist.
- Canonical pointers (repo works without them): phases/Safe/QA in `windows_tools\AGENTS.md`; language/shell/diagnosis in `~/.config/opencode/AGENTS.md`. `docs\memory.md` non-normative log; executed plan in `docs\history\plan.md`.

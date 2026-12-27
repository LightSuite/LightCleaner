# LightCleaner - Agent Guide

Tiny native C++17/Win32 cleaner, scheduler, startup manager, uninstaller.
Portable exe + optional all-users installer (UAC; `%ProgramFiles%\LightCleaner`);
no service/driver/telemetry/admin for the app (elevated-only parts flagged/
skipped without admin). Owner-drawn Win11 UI (DirectWrite, off-screen canvas).

## Standalone rules (condensed)

- Precedence: user request > safety/Safe testing > this file > active skill > memory (never normative); fix a conflicting lower copy in the same task. Repo works without any outer file.
- Phase 1 (default): never launch/close/kill/elevate/install/schedule, synthetic input, UAC or touch the live session; pure tests/static review/temp-sandbox only. Phase 2: parent only, code changes only, user present/explicit; subagents never deliver.
- Debug zoom: one-place = smallest repro + call site; multi-surface = shared layer. Before editing shared state (scan/clean pipeline, registries, caches, config) enumerate consumers/writers; no pointer held across mutating calls; cache key covers all inputs.
- Git/language: never commit/push/tag/publish unless asked; Conventional Commits English. Chat Spanish; artifacts English.
- Tests by phase: iterating = `skip-tests` + pure tests if pure logic changed; full gate only at delivery/pre-release/release. Real output; state what was not run/failed.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build app+setup+tests, run tests (`TEST_OK`/`BUILD_OK`); `skip-tests` = compile only |
| `build\LightCleaner.exe` | Launch; `--minimized`/`--tray`, `--silent`, `--quit`, `--version` |
| `build\LightCleaner.exe --auto-clean --profile "<name>" [--quiet]` / `--analyze [--profile "<name>"] --json <path>` | Headless clean / dry-run JSON |
| `build\LightCleanerSetup.exe` | Installer UI; `--uninstall`; QA `--unattended --dir <path> --no-system [--no-shortcuts]` |
| `scripts\check-winapp2.ps1 [-Update]` · `scripts\release-local.ps1` | Winapp2 snapshot · package zip/setup/SHA-256 |

Version source: `src\app_version.h`; title/VERSIONINFO derive from it.

## DEV sandbox build
- `build\LightCleaner-DEV.exe` (`scripts\build.bat` copies `LightCleaner.exe`; or `--dev`): detect before AUMID/mutex/data; fail closed if elevated, data leaf not `LightCleaner-DEV`, or `--dev-root` invalid (non-reparse dev subfolder of `%TEMP%`; default `%TEMP%\LightCleaner-dev-sandbox`).
- Identity: `%APPDATA%\LightCleaner-DEV` (local leaf same), mutex `Local\LightCleaner-DEV.SingleInstance`/`.AutoClean`, AUMID `LightSuite.LightCleaner-DEV`, classes `LightCleaner-DEV.*`, title/tray tip `LightCleaner v<ver> (DEV)`.
- Walls: deletes only under the DEV root (scan/clean/leftovers re-check; registry blocked); no scheduler/startup/shortcut/uninstaller/self-delete/LightLink/shortcuts-prompt/close-apps/memory-trim/elevation. Parent runs at most one DEV minimized (phase 2); subagents never launch DEV; windowless harness uses fake state in `build\qa\`.
- Harness: `LightCleaner-render.exe --render build\qa\renders`; `--flows build\qa\flows [flow]` (PASS/FAIL + PNG/step; HWND-only parts reported not covered).

## Module map

- `src\main.cpp` - `wWinMain` (DPI, COM, AUMID, CLI, mutex, loop); `src\app.*` owns `MainWindow`; `src\app_model.*` settings + rule DB (301/302 + custom/winapp3), grouping, `--analyze` JSON; `src\auto_clean.*` headless flows.
- `src\core\` (pure, tested): `rule`/parser/env/rules_loader/classifier/guard/`clean_plan`/exclusions/levels/settings/schedule/format/report/startup/uninstall logic.
- `src\platform\`: `util`/`storage`, `scan` (scanner+cleaner, `.reg` backup, Recycle Bin), `fs_clean`, `registry`, `reg_backup`, `process_state`, `task_scheduler`, `startup`, `uninstall`, `notify`, `shell_integration`, `lightlink` (vendored).
- `src\setup\setup.cpp` (+`.rc`/`.manifest`): embeds app (501), `asInvoker` + self-elevate `--auto`, HKLM key, shortcuts, Finish launch; uninstalls from `%TEMP%` copy, self-deletes.
- `src\ui\`: `theme`/`text`/`gfx`/`ui_style.h`/`app_icon`/`tray`/`themed_menu`/`widgets`/`dialogs` (never `MessageBoxW`), `main_window` (+flyout), `clean_view`, view per page, `app_options`.
- `data\` builtin (301)/winapp2 (302)/notice (303). `scripts\` build (MinGW). `src\tests\`: core/platform/system/levels/dev; `src\tests\render\` harness.

## Invariants - safety and data protection (never soften)

- **Session Guard**: `Risk=session` rules never selected by default, manual enable requires confirmation, never in schedules or `--auto-clean` (hard filter in core, UI and CLI). Winapp3 = aggressive, Expert mode + confirmation only.
- **Safe defaults**: only builtin `safe` + `Default=on` start checked; every external Winapp2 entry starts unchecked.
- **Levels**: `enabled_rule_ids` is the single source of truth; levels derived. 1 safe, 2 safe+privacy, 3 +session (confirm); aggressive/Winapp3 never in levels. Standard lists every detected app (curated first).
- **Path safety**: `delete_target_block_reason`/`registry_target_block_reason` enforced in scan and clean; never follow reparse points; never auto-kill processes; skip/report locked files; HKLM/HKCR/HKU/HKCC and machine-wide targets skipped unelevated.
- **Never delete live shell/association state** (hard-blocked `clean_plan.cpp`, Aggressive `rule_classifier.cpp`): Explorer\FileExts/Taskband/Streams/StartPage*/ComDlg32, UFH\SHC, Shell Extensions\Cached, BagMRU/Bags, HKCU\Software\Classes\MIME\Database\Content Type, every HKCU\Software\Classes\.ext, live shell packages (MicrosoftWindows.Client.CBS_*\LocalState\EBWebview, AppData, ShellExperienceHost_*\LocalCache). `windows.recent` keeps only OpenSavePidlMRU. Browser favicon/bookmark targets (favicons, Bookmarks.bak, backups) are Aggressive, never in Standard levels.
- **Processes**: manual clean may prompt once to close running apps whose targets are selected (close only, never reopen); schedules, `--auto-clean`, Boost never close apps. Browser profile rules skipped while browser runs (also excluded from Boost preview).
- **Recycle Bin never escalates**: failures reported as failed/skipped, never permanent deletion fallback.
- **Registry**: `.reg` export before any key/value delete; skip delete if backup fails and a backup dir was requested; HKLM skipped unless elevated.
- **Batch toggles** (group/category/All rules) follow Standard defaults silently, never prompt/enable aggressive/Winapp3/Session; single-rule and `set_rules_enabled` keep Include/Skip aggressive/Cancel unless `suppress_alerts`.
- **Shortcuts**: prompted once on first interactive launch (`shortcuts_prompted`); existing Desktop+Start Menu shortcuts refreshed silently; Settings > Application toggles; installer/uninstaller remove them.
- **No hardcoded user paths/drives**: resolve via `%APPDATA%`, `%LOCALAPPDATA%`, `%TEMP%`, `%WinDir%`, known folders, env vars. Never commit machine paths, usernames, app lists, registry dumps, configs/logs or personal screenshots; `docs\screenshots\` only from a fresh profile.
- No admin/telemetry/runtime network; rule files are declarative data, never downloaded or executed.

## Delivery (this repo's recipe)

- Phase 2 (parent, code changes): stop the running instance first
  (linker lock; phase 1 reports it, never kills), rebuild, end with the
  fresh `build\LightCleaner.exe` running, verified process/window +
  SHA-256 vs latest build. On failure/block, real output + which build
  remains. Docs/audit end at phase 1.

## Verification

- `scripts\build.bat` ends `TEST_OK <n> checks` + `BUILD_OK`, zero warnings.
- Tests: parser/rules/classifier/guard/plan/exclusions/logic, sandbox scan/clean/registry (temp + `HKCU\Software\LightCleanerTests` only), Task Scheduler, levels/grouping, DEV identity/walls.
- Manual: Standard/Expert/Analyze/Session Guard, schedule/auto-clean, startup, leftovers, exclusions, settings. Phase 1: `--render` + `--flows` (light/dark × 96/144).

## Links

- `skills\lightcleaner-{engineering,ui,qa,release}\SKILL.md`: invariants/shared state, UI + render/flow gate, QA, release.
- Outer: phases/Safe/QA in `windows_tools\AGENTS.md`; language/shell/diagnosis in `~/.config/opencode/AGENTS.md`. `docs\memory.md` log; plan `docs\history\plan.md`.

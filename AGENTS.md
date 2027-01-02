# LightCleaner — Repo Agent Rules

Extends global (`~/.config/opencode/AGENTS.md`) and workspace (`windows_tools/AGENTS.md`).
Read `docs/agents/memory.md` first and update it at task close.

## UI look (mandatory)

**UI look**: read `windows_tools/UI-STANDARD.md` before any UI edit; it overrides older style wording.
Known visual gaps (seen in screenshots; some captures were mid-edit: confirm in code, delete the line if already fixed, fix only when that view is in scope):
- Settings on/off options are checkboxes: use toggles.
- Nav selection: apply the standard fill + accent pill.
- Clean view: buttons inside bars align to 16px card padding while page header Analyze/cards align to 16px window margin; list checkboxes are 14x14.

## Purpose and architecture

- Portable Win32 C++17 cleaner with scheduler, startup manager, and uninstaller; owner-drawn
  UI (DirectWrite), no telemetry/network at runtime. External `.ini` rules only by explicit
  user action.
- `src/core/`: pure tested logic (`rule`, `rule_classifier`, `rules_loader`, `clean_plan`,
  `exclusions`, `levels`, `session_guard`, `settings`, `schedule`, `startup_logic`,
  `uninstall_logic`, `report`, `format`, `ini_parser`, `env_expand`, `tune`, `debloat`,
  `shell_entries`, `default_apps`). Keep Win32-free.
- `src/platform/`: `util` (identity/DEV), `storage`, `scan`/`fs_clean` (scan/clean, recycle,
  backup), `registry`/`reg_backup`, `process_state`, `task_scheduler`, `system_tasks`,
  `startup`, `uninstall`, `notify`, `shell_integration`, `lightlink`, `tune`, `debloat`,
  `shell_health`, `shell_entries`, `default_apps`. (`assoc_hash` removed: never forge
  UserChoice/UserChoiceLatest hashes.)
- `src/ui/`: `theme`, `text`, `gfx`, `ui_style.h`, `app_icon`, `tray`, `themed_menu`,
  `widgets`, `dialogs`, `main_window`, and page views (`clean_view`, `optimize_view`,
  `debloat_view`, `schedule_view`, `startup_view`, `uninstall_view`, `integrations_view`,
  `exclusions_view`, `settings_view`, `app_options`).
- `src/setup/`: self-elevating installer/uninstaller (`--auto`, UAC, HKLM uninstall entry).
- `src/tests/`: `test_main.cpp` (rules/data/platform/system/levels/dev tests) and render
  harness `src/tests/render/render_cleaner.cpp`.

## Build, tests, and harness

- Build/tests: `scripts\build.bat` (runs `build-incremental.ps1`, then
  `build\LightCleaner-tests.exe`; expects `TEST_OK <n> checks` / `BUILD_OK`). `skip-tests`
  omits test execution. Requires MinGW-w64 UCRT64 `g++`/`windres` in PATH.
- Outputs: `build\LightCleaner.exe`, `build\LightCleaner-DEV.exe`,
  `build\LightCleaner-tests.exe`, `build\LightCleaner-render.exe`, `build\LightCleanerSetup.exe`.
- Harness (windowless, injected fake state; never scans/cleans real files):
  - `build\LightCleaner-render.exe --render <out_dir> [screen|all]` (default lean light-96;
    `all` = full light/dark × 96/144).
  - `build\LightCleaner-render.exe --flows <out_dir> [flow]` (alias `--ux`).
  - Outputs `RENDER_DONE`, `FLOWS_DONE`, `FLOWS_NOT_COVERED`; no `--qa` flag.
- `scripts\check-winapp2.ps1 [-Update]` is the only upstream network maintenance tool; never
  edit `data\winapp2.ini` by hand. Build step `scripts\pack-winapp2.py` (Python stdlib +
  ntdll, requires `python` in PATH) packs it to `build\winapp2.lznt1` (magic `LCLZNT1\0`,
  uint32 original size, LZNT1 stream); resource 302 embeds that blob and
  `load_resource_text` expands it at runtime. Keep the raw `data\winapp2.ini` out of the PE.
- `scripts\release-local.ps1` kills `LightCleaner` processes, builds full, packages `dist\`;
  full GitHub release/tag/push requires explicit approval, while local release/install and
  relaunch of the installed app are part of the global delivery rule.

## DEV sandbox and safety

- DEV if exe is `*-DEV.*` or `--dev`; fail-closed if elevated, invalid sandbox root, data leaf
  is not `LightCleaner-DEV`, or DEV mutex cannot be created.
- Production GUI requests elevation by default via a single `runas` self-relaunch in
  `main.cpp` (manifest stays `asInvoker` so DEV stays unelevated); UAC decline shows a clear
  message and exits. Autostart uses an elevated logon Task Scheduler task (`--minimized`);
  legacy HKCU Run is migrated. Scheduled cleans register highest level when created elevated.
- DEV roots: sandbox `%TEMP%\LightCleaner-dev-sandbox` (validated non-reparse child under
  `%TEMP%`), data `%APPDATA%\LightCleaner-DEV`; DEV identity/mutex/AUMID/classes/titles.
- Walls: destructive targets must resolve inside the sandbox root and reject reparse points;
  registry targets are blocked entirely in DEV; optimize tweak writes, dead shell-handler
  deletion, cache rebuild and Explorer restart are blocked entirely in DEV; scheduler/startup/
  shortcuts/uninstall/LightLink/notifications remain no-ops/blocks. Re-check containment at
  clean time too.
- Never run real clean, uninstall, scheduler, or registry writes against user data. Platform
  tests may use only `%TEMP%\LightCleaner-tests-*` and `HKCU\Software\LightCleanerTests`;
  DEV tests clean only test prefixes. Do not kill a user's running `LightCleaner`.
- Production elevation default: because Optimize HKLM tweaks, dead shell-handler cleanup,
  cache rebuild, and other core features require admin, the production LightCleaner app must
  request elevation by default via a standard mechanism (manifest `requireAdministrator` or
  a single `runas` self-relaunch accepted through UAC) so a normal install is fully usable
  without manually selecting "Run as administrator"; declining elevation must fail gracefully
  with a clear message. DEV stays unelevated and fail-closed (aborts if elevated); setup/
  uninstaller elevation remains. After QA, delivery must install/rebuild the local release
  into `%ProgramFiles%\LightCleaner`, relaunch the elevated installed copy, verify its hash
  against the build output, and leave it open for the user.

## Invariants

- Session Guard: `Risk=session` rules are never enabled by default, require confirmation to
  enable, and are excluded from schedules and `--auto-clean`. `Winapp3` maps to Aggressive;
  shell/MIME live protections stay hard-blocked.
- Safe defaults: only builtin `safe` + `Default=on` are selected; external Winapp2 rules start
  unchecked. Levels: 1 safe, 2 +privacy, 3 +session (confirm); aggressive/Winapp3 never in
  levels. `enabled_rule_ids` is the source of truth.
- Deletion pipeline: never follow reparse points; validate in both scan and clean; recycle
  failure never escalates to permanent delete; registry deletion requires `.reg` backup
  first (if backup fails, skip delete); HKLM/HKCR/HKU/HKCC and machine-wide entries skipped
  without elevation; never kill processes automatically.
- UI: never `MessageBoxW` in views; dialogs per `UI-STANDARD.md` §5; paint only
  on canvas; call `relayout()` after changes; use `Theme`/`style_*` only; batch/group actions
  never show aggressive/Session confirmations, individual toggles do.
- Optimize: never disable visual effects, animations or previews/thumbnails; behaviour/service
  tweaks are marked Advanced and ask for confirmation. Every tweak records originals
  (`tune_state.ini` + `.bak`, write-ahead before mutation) with exact raw registry types/bytes
  and reverts exactly (empty keys created by apply are removed); service start-type ops go
  through SCM (`TuneOp::service_name`) and restore prior running state; shell-handler deletion
  is dead-entries only and requires a `.reg` backup plus elevation for HKLM; cache
  rebuild/Explorer restart require explicit confirmation.
- Debloat: 87 rows / 10 categories, all reversible from the same page (`debloat_state.ini` +
  `.bak`); safe preset = 38 non-advanced rows and never removes apps/OneDrive. Appx/OneDrive
  rows are Advanced, require confirmation and reinstall via winget/Store on revert (pending on
  failure, retry via the same row). Registry/service/task ops write-ahead and roll back on
  failure; missing services/tasks/packages are skipped, never created. No op pair may overlap
  with Optimize (ownership test); never touch Defender, Windows Update, UAC/BitLocker/VBS,
  firewall, visuals/previews or edition spoofing. All mutations are blocked in DEV.
- Integrations: default-app enumeration is read-only (`UserChoiceLatest` -> `UserChoice` ->
  `HKCU\Software\Classes` -> `HKCR`); "Change" opens documented `ms-settings:defaultapps`
  (with `registeredAppUser` when known, generic fallback otherwise) and Windows asks the
  user to confirm. Never write or forge `UserChoice`/`UserChoiceLatest` hashes or restore
  programmatic associations. Shell menu toggles stay HKCU-only with `shell-backup.ini`
  snapshot/restore and one non-blocking `SHChangeNotify` (`SHCNF_FLUSH` forbidden); uninstall
  restores the shell backup best-effort and discards legacy `assoc-backup.ini`.
- Explorer restart (`shell_restart_explorer` / cache rebuild): graceful `WM_CLOSE` to
  `Shell_TrayWnd` first, wait, `TerminateProcess` only as fallback after the wait; always
  attempt relaunch and report start failures clearly; never runs in DEV.
- Version: single source `src\app_version.h`; bump also `src\app.manifest` to `X.Y.Z.0`;
  release tags `v<version>`. Setup/uninstaller is the same binary as the app (mode selected
  by filename/args), so `LightCleanerSetup.exe` is a copy of `LightCleaner.exe` with no
  embedded payload.
- Defender false-positive hardening (no feature regressions): registry backup export/import
  is native `.reg` text via Win32 registry APIs (never spawn `reg.exe`); no runtime
  `LoadLibrary`/`GetProcAddress` API-name lookups (link `dwmapi`, `ntdll`, `user32` directly);
  uninstallation runs in-process and moves the running executable out of the install dir
  before removing it (schedule that single moved file for reboot deletion; never copy the
  exe to `%TEMP%` and spawn it hidden); Explorer restart/update/setup launch through
  `ShellExecute`; embedded winapp2 rules stay LZNT1-packed in RCDATA.

## Docs and QA

- Update `docs\qa-coverage.md` when adding controls/flows; never report uncovered steps as
  PASS. `docs\agents\memory.md` is authoritative floating memory. Don't commit machine paths,
  profiles, dumps, logs, or non-clean screenshots.
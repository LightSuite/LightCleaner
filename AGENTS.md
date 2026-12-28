# LightCleaner — Repo Agent Rules

Extends global (`~/.config/opencode/AGENTS.md`) and workspace (`windows_tools/AGENTS.md`).
Read `docs/agents/memory.md` first and update it at task close.

## Purpose and architecture

- Portable Win32 C++17 cleaner with scheduler, startup manager, and uninstaller; owner-drawn
  UI (DirectWrite), no telemetry/network at runtime. External `.ini` rules only by explicit
  user action.
- `src/core/`: pure tested logic (`rule`, `rule_classifier`, `rules_loader`, `clean_plan`,
  `exclusions`, `levels`, `session_guard`, `settings`, `schedule`, `startup_logic`,
  `uninstall_logic`, `report`, `format`, `ini_parser`, `env_expand`). Keep Win32-free.
- `src/platform/`: `util` (identity/DEV), `storage`, `scan`/`fs_clean` (scan/clean, recycle,
  backup), `registry`/`reg_backup`, `process_state`, `task_scheduler`, `startup`, `uninstall`,
  `notify`, `shell_integration`, `lightlink`.
- `src/ui/`: `theme`, `text`, `gfx`, `ui_style.h`, `app_icon`, `tray`, `themed_menu`,
  `widgets`, `dialogs`, `main_window`, and page views (`clean_view`, `schedule_view`,
  `startup_view`, `uninstall_view`, `exclusions_view`, `settings_view`, `app_options`).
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
  edit `data\winapp2.ini` by hand.
- `scripts\release-local.ps1` kills `LightCleaner` processes, builds full, packages `dist\`;
  run only with explicit permission.

## DEV sandbox and safety

- DEV if exe is `*-DEV.*` or `--dev`; fail-closed if elevated, invalid sandbox root, data leaf
  is not `LightCleaner-DEV`, or DEV mutex cannot be created.
- DEV roots: sandbox `%TEMP%\LightCleaner-dev-sandbox` (validated non-reparse child under
  `%TEMP%`), data `%APPDATA%\LightCleaner-DEV`; DEV identity/mutex/AUMID/classes/titles.
- Walls: destructive targets must resolve inside the sandbox root and reject reparse points;
  registry targets are blocked entirely in DEV; scheduler/startup/shortcuts/uninstall/
  LightLink/notifications remain no-ops/blocks. Re-check containment at clean time too.
- Never run real clean, uninstall, scheduler, or registry writes against user data. Platform
  tests may use only `%TEMP%\LightCleaner-tests-*` and `HKCU\Software\LightCleanerTests`;
  DEV tests clean only test prefixes. Do not kill a user's running `LightCleaner`.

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
- UI: never `MessageBoxW` in views; use themed `dialog_message`/`dialog_prompt`; paint only
  on canvas; call `relayout()` after changes; use `Theme`/`style_*` only; batch/group actions
  never show aggressive/Session confirmations, individual toggles do.
- Version: single source `src\app_version.h`; bump also `src\app.manifest` and
  `src\setup\setup.manifest` to `X.Y.Z.0`; release tags `v<version>`.

## Docs and QA

- Update `docs\qa-coverage.md` when adding controls/flows; never report uncovered steps as
  PASS. `docs\memory.md` is legacy notes; `docs\agents\memory.md` is authoritative floating
  memory. Don't commit machine paths, profiles, dumps, logs, or non-clean screenshots.

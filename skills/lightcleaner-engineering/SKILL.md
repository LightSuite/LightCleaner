---
name: lightcleaner-engineering
description: Hard implementation invariants for LightCleaner (safety model, rules, scan/clean pipeline, Session Guard, schedules, startup/uninstaller). Load before editing any non-UI code.
---

# LightCleaner Engineering - Hard Rules

## Start Here

1. Read `AGENTS.md` and `plan.md` (sections 4, 5, 12).
2. Identify the owning module: `core` = pure logic (unit-tested), `platform` =
   Win32 IO (sandbox-tested), `ui` = custom-drawn UI, `app_model` = data access.
3. Keep changes minimal and add/adjust tests for core logic changes.
4. After edits: `cmd /c scripts\build.bat` must print `TEST_OK <n> checks` and
   `BUILD_OK` with zero warnings; then relaunch the app.

## Safety Invariants (hard)

- **Session Guard**: session rules are never in a schedule or `--auto-clean`
  plan. Filtering happens in `session_guard.cpp` (`filter_schedule_rule_ids`),
  again in `clean_view.cpp` (`start_clean`), and again in `auto_clean.cpp`.
  Do not weaken any of the three.
- Only builtin `safe` rules with `Default=on` start enabled on first run
  (`rule_initially_checked`). External Winapp2 entries always start unchecked.
- Risk classification: explicit `Risk=` (builtin/custom) wins; Winapp3 is always
  Aggressive; session fingerprints override external entries; unknown external
  rules are at least Privacy (never Safe).
- Path validation (`delete_target_block_reason`, `registry_target_block_reason`)
  runs in the scanner before anything is listed. Roots, known folder tops,
  shallow paths, unresolved tokens and traversal are rejected.
- Never follow reparse points while scanning/deleting; skip system files unless
  the rule has `AllowSystem`; skip locked files without terminating processes.
- Registry deletions require a successful `.reg` export first when a backup
  directory is supplied; HKLM/HKCR/HKU operations are skipped when not elevated.
- No admin requirement, no telemetry, no runtime network access, no download or
  execution of rule files. Winapp2.ini is declarative data only.

## Levels and Selection (hard)

- `settings.enabled_rule_ids` is the single source of truth.
- `CleanLevel`: Off / Minimal (Safe) / Standard (Safe+Privacy) / Full
  (Safe+Privacy+Session; confirmation with Session Guard on). Aggressive and
  Winapp3 rules never take part in levels.
- Standard groups come from `build_app_groups(rules, true, true)`: every detected
  app (curated apps first, Winapp2 apps grouped by Section/name heuristic;
  category "Windows" joins the curated Windows bucket; aggressive/Winapp3 rules
  omitted).
- Global bar (`global_std_level` / `apply_global_level`) compares each app's
  enabled set with the exact set each level would produce; apps with empty
  reachable selection still match.
- Adding a featured app: add builtin rules with `Id=<prefix>.<name>` and a
  matching `CuratedApp` entry in `core\levels.cpp`, plus paths in
  `data\builtin_rules.ini`.

## Data and Persistence

- `%APPDATA%\LightCleaner\config.ini` via `settings_to_ini/from_ini`; all writes
  atomic (`write_text_file_atomic`). Never hardcode user paths.
- Logs: `logs\clean-<timestamp>.csv`; registry backups:
  `backups\registry\<timestamp>\*.reg`; retained per `log_keep_days`.
- Embedded resources: 301 builtin rules, 302 winapp2.ini, 303 notice. Update
  `scripts\check-winapp2.ps1 -Update` to refresh the snapshot.

## Platform notes

- Task Scheduler: per-user task `LightCleaner Auto Clean - <profile>`, logon
  trigger needs the explicit current user; NextRunTime is local `DATE`.
- `reg.exe import` does not accept `/s`; use `reg.exe import "<file>"`.
- `IFileOperation` fallback deletes permanently when COM setup fails.

## Lessons from audits (hard rules - do not regress)

- **COM is per thread**: any worker thread that reaches shell COM
  (`IFileOperation`, `SHCreateItemFromParsingName`) must have an STA.
  `fs_recycle_paths` initializes COM locally (`LocalCom` RAII); keep that even
  though the UI thread already initializes COM.
- **Recycle Bin never escalates**: when `IFileOperation` fails or a path cannot
  be queued, report the item as failed/skipped. Never fall back to permanent
  deletion for privacy/aggressive rules. `fs_recycle_paths` returns only the
  number of paths actually handed to the shell.
- **Admin gating is per target**: `rule.needs_admin` is UI metadata only.
  `scan_rule`/`clean_rule` gate each directory with `path_requires_admin()` and
  each registry target with `reg_path_requires_admin()` (everything except
  HKCU needs elevation) so mixed rules still clean their user-writable parts.
- **Reparse points at every segment**: `expand_dir_pattern` must reject
  reparse points on plain (non-wildcard) intermediate directories too, not only
  on the final directory or wildcard matches.
- **Registry guard**: depth < 2 blocked, plus depth-2 protected branches under
  `Software` (`Classes`, `Policies`, `Microsoft`, `WOW6432Node`, `Clients`,
  `RegisteredApplications`, `Windows NT`).
- **StartupApproved lives in the entry's hive**: HKLM Run -> `HKLM\...\Explorer\
  StartupApproved\Run`, WOW6432 Run -> `...\Run32`, HKLM RunOnce ->
  `...\RunOnce`, all-users Startup folder -> `HKLM\...\StartupApproved\
  StartupFolder`. Machine flags need elevation; the UI disables the toggle and
  explains why without admin.
- **Aggressive batch toggles ask once**: group/category checkboxes go through
  `set_rules_enabled`, which must present Include aggressive / Skip aggressive /
  Cancel whenever aggressive or Winapp3 rules would be enabled.
- **Builtin `safe` rules must never touch sign-in surfaces**: no Firefox
  `Profiles\*\storage\*` in cache rules (removed `storage\temporary`);
  `INetCache` is cache only (`INetCookies` holds WinINet cookies). Verify any
  new `Risk=safe Default=on` rule against the session fingerprints and the
  real folder layout before tagging it safe.
- **Leftover heuristics are conservative**: tokens come from the display name
  only (min 4 chars, no generic multi-product vendors such as google,
  microsoft, valve, ...), matching is exact or prefix/word-prefix (never
  arbitrary substring), and every name-guessed item starts **unchecked**
  (`LeftoverItem::selected = false`); only exact uninstall-entry snapshot
  targets are preselected. Snapshot heuristic matches are tracked in
  `TraceSnapshot::guessed_*`.
- **Session Guard persistence**: manually confirmed session rules stay enabled
  across restarts while Session Guard is on (plan §4.2), are stripped when the
  guard is turned on, and are always stripped from schedules / `--auto-clean`.
- **Scanner cancellation**: `scan_rule(..., const std::atomic<bool>* cancel)`
  is passed `ScanPool::stop_flag_` so closing the window joins workers quickly.
  Keep cancel checks inside directory loops and wildcard expansion.
- **Detection is OR, not AND**: upstream Winapp2.ini documents "if at least one
  detection key matches ... the entry is displayed". Audit findings that
  contradict upstream docs must be verified against the docs before changing
  code (we checked `CONTRIBUTING.md` and rejected the AND claim). Same for
  `HKCU\Software` (already rejected by `comps.size() < 2`).
- **No duplicate work**: `load_all_rules` already runs detection
  (`evaluate_all_detections`); `AppModel` must not evaluate again.
- **UTF-8 JSON**: convert `std::string` UTF-8 to `std::wstring` with
  `MultiByteToWideChar`, never with the byte-range constructor.

## Definition of Done

- [ ] `scripts\build.bat`: `TEST_OK <n> checks` and `BUILD_OK`, no warnings.
- [ ] New/changed core logic covered in `src\tests\`.
- [ ] Tests never touch real user data or registry outside
      `HKCU\Software\LightCleanerTests` / `%TEMP%\LightCleaner-tests-*`.
- [ ] App rebuilt, relaunched, left running; docs/plan updated when behavior changes.

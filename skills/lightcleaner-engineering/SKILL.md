---
name: lightcleaner-engineering
description: Hard implementation invariants for LightCleaner (safety model, rules, scan/clean pipeline, Session Guard, schedules, startup/uninstaller). Load before editing any non-UI code.
---

# LightCleaner Engineering - Hard Rules

Start: read `AGENTS.md` (invariants) + this skill; history in
`docs\history\plan.md` only if needed. Modules: `core` = pure logic
(unit-tested), `platform` = Win32 IO (sandbox-tested), `ui` = owner-drawn,
`app_model` = data access. Minimal changes; tests for core logic changes.
Done = `scripts\build.bat` prints `TEST_OK <n> checks` + `BUILD_OK`, zero
warnings; relaunch only in phase 2 (parent session).

## Shared state (enumerate before editing it)

Scan/clean pipeline state (`ScanPool::stop_flag_`, `CleanShared`), rule
registries (`load_all_rules` output, `enabled_rule_ids`), platform IO, and
UI text caches. One-place symptom = local repro/call site; multi-surface =
shared layer. Cached rasterized text must composite in the renderer's
blending space (ClearType = linear light + sRGB transfer; gamma-space
compositing = rainbow fringes). Levels: N0 path/rule · N1 module ·
N2 scan/clean pipeline · N3 global state/config/session rules · N4 OS.

## Safety invariants (hard)

- **Session Guard**: session rules never in a schedule or `--auto-clean`
  plan; filter in `session_guard.cpp` (`filter_schedule_rule_ids`), again
  in `clean_view.cpp` (`start_clean`), again in `auto_clean.cpp`. Never
  weaken any of the three. Manually confirmed session rules persist across
  restarts with the guard on, are stripped when it is turned on, and are
  always stripped from schedules/`--auto-clean`.
- Only builtin `safe` + `Default=on` start enabled (`rule_initially_checked`);
  external Winapp2 entries always start unchecked.
- Risk: explicit `Risk=` (builtin/custom) wins; Winapp3 always Aggressive;
  session fingerprints override external entries; unknown external rules
  are at least Privacy (never Safe). Rebuildable-named externals (cache/
  temp/logs/crash dumps/thumbnails/telemetry/diagnostics, no fingerprint,
  no `Warning=`) classify Safe (`rule_looks_rebuildable`): level 1,
  permanent delete. Tests assert every external Safe is rebuildable and
  Cookies/Passwords stay Session.
- Path validation (`delete_target_block_reason` /
  `registry_target_block_reason`) runs in the scanner before listing:
  roots, known-folder tops, shallow paths, unresolved tokens, traversal
  rejected. Registry guard: depth < 2 blocked, plus protected depth-2
  branches under `Software` (Classes, Policies, Microsoft, WOW6432Node,
  Clients, RegisteredApplications, Windows NT).
- Never follow reparse points scanning/deleting, at every segment
  (`expand_dir_pattern` rejects plain intermediate dirs too); skip system
  files unless `AllowSystem`; skip locked files and report them.
- **Live shell state is never deletable** (v1.1.x incident: Explorer/sihost
  >100% CPU, lost UserChoice): `clean_plan.cpp` hard-blocks
  `Explorer\FileExts/Taskband/Streams/StartPage*/ComDlg32`, `UFH\SHC`,
  `Shell Extensions\Cached`, `BagMRU/Bags`, `Classes\MIME\Database\Content
  Type`, every `HKCU\Software\Classes\.ext`, and live shell packages
  (`MicrosoftWindows.Client.CBS_*\LocalState\EBWebview`, `AppData`,
  `ShellExperienceHost_*\LocalCache`); `rule_classifier.cpp` marks rules
  touching them (incl. external `ComDlg32`) Aggressive. Builtin
  `windows.recent` keeps `OpenSavePidlMRU`. Keep guards + tests.
- Browser user-facing data is not cache: any `favicon`/`bookmark` token
  (case-insensitive, any section/FileKey) = Aggressive; never narrow to
  Edge/Chrome names. Standard cleans browser cache/history/telemetry only.
- Builtin `safe` rules never touch sign-in surfaces (no Firefox
  `Profiles\*\storage\*` cache rules; `INetCache` only, cookies live in
  `INetCookies`); verify new `safe`+`Default=on` rules against session
  fingerprints and the real folder layout first.
- Never clean a browser profile while its browser runs: `clean_rule()`
  hard-skips (`rule_blocked_by_running_browser`); `safe_boost_rules()`
  excludes them from Boost preview too.
- Processes: never auto-kill to unlock files. Manual clean only may prompt
  once (`AppProcess` map: Edge/Chrome/Firefox/Brave/Opera/Vivaldi, Discord,
  Steam, VS Code, Spotify, Slack, Telegram, OBS), then `WM_CLOSE`, wait
  1.8 s, terminate rest; never reopen; never in schedules/`--auto-clean`/
  Boost. The prompt is never suppressed by `suppress_alerts`.
- Registry deletes need a successful `.reg` export first when a backup dir
  is supplied (skip delete on failure); HKLM/HKCR/HKU skipped un-elevated.
  `reg.exe import` takes no `/s`.
- Admin gating is per target: `rule.needs_admin` is UI metadata only;
  `scan_rule`/`clean_rule` gate each dir (`path_requires_admin`) and each
  registry target (`reg_path_requires_admin`: all but HKCU need elevation).
- Without elevation, `%WinDir%`/`%ProgramFiles%`/`%ProgramData%` targets
  are skipped by design — state that in feedback/reporting, not as failure.
- **Recycle Bin never escalates**: `IFileOperation` failure or unqueueable
  path = failed/skipped, never permanent deletion (privacy/aggressive
  included); `fs_recycle_paths` returns only paths handed to the shell and
  initializes COM locally (`LocalCom`, STA per worker thread — shell COM
  from any worker needs an STA; keep even though UI thread inits COM).
- No admin requirement, telemetry, runtime network, or download/execution
  of rule files; Winapp2.ini is declarative data only.

## Levels, selection, persistence

- `settings.enabled_rule_ids` is the single source of truth. CleanLevel:
  Off/Minimal(Safe)/Standard(Safe+Privacy)/Full(+Session, confirmation);
  Aggressive/Winapp3 never in levels.
- Standard groups from `build_app_groups(rules, true, true)`: every
  detected app (curated first; Winapp2 grouped by Section/name; "Windows"
  joins the curated bucket). Global bar compares exact per-app enabled
  sets; empty-reachable apps still match.
- Featured app: builtin rules `Id=<prefix>.<name>` in
  `data\builtin_rules.ini` + matching `CuratedApp` in `core\levels.cpp`.
- Aggressive/Winapp3 never persist: `ensure_valid_selection` drops them on
  load; `apply_group_level_impl` purges them on any level apply (a rule
  reclassified Privacy→Aggressive must not survive in `config.ini`).
- Batch toggles (group/category/All rules) pre-filter to Standard-eligible
  (`eligible`), never prompt/enable aggressive/Winapp3/Session-while-guard;
  second click clears all. Direct `set_rules_enabled` with aggressive/
  Winapp3 targets shows Include/Skip/Cancel unless `suppress_alerts`.
- `suppress_alerts` (default off): skips aggressive/session + level
  confirmations; never the close-apps prompt nor schedule Session Guard.
- Config `%APPDATA%\LightCleaner\config.ini` via `settings_to_ini/from_ini`,
  all writes atomic; never hardcode user paths. Logs: ordered
  `clean-<timestamp>.txt` (`report_to_text`, rules sorted by bytes freed,
  largest first, per-rule counters only, zero-byte rules included); legacy
  CSV read/parsed for old logs, never written.
  Registry backups `backups\registry\<timestamp>\*.reg`, pruned per
  `log_keep_days`. Resources 301/302/303; refresh via
  `scripts\check-winapp2.ps1 -Update`.

## Pipeline correctness

- **Cross-rule dedupe mandatory** (key: lowercased path, `|value` for
  RegValue; first/lowest-index rule owns the item): in
  `clean_view.cpp start_clean()`, `auto_clean.cpp run_profile_clean()`,
  and `recompute_effective_totals()` (footer/rows/details; lazy via
  `totals_dirty_`). Without it logs double-count (28.5 GB for ~15 GB).
- Selection changes never enqueue invisible per-rule scans: toggle →
  `enabled_rule_ids` + debounced (650 ms, timer 3) single visible Analyze
  (`schedule_auto_analyze`; only if a scan generation exists).
  `start_analyze()` cancels timer 3; explicit Analyze/clean cancels it.
- Clean progress visible: `clean_rule(..., progress)` ticks per item;
  `CleanShared::items_done` feeds the footer; timer 1 repaints while busy.
- Scanner cancellation: `scan_rule(..., cancel)` gets
  `ScanPool::stop_flag_`; keep cancel checks in dir loops + wildcard
  expansion so close joins workers fast.
- Detection is OR, not AND (upstream Winapp2 semantics; verify audit
  claims against upstream docs before changing code). `HKCU\Software`
  already rejected by `comps.size() < 2`. `load_all_rules` already runs
  detection — `AppModel` must not re-evaluate.
- UTF-8 JSON: convert with `MultiByteToWideChar`, never the byte-range
  constructor.

## Boost, startup, uninstaller

- Boost = Safe rules only (`safe_boost_rules()`), scanned off-thread,
  never prompts/closes apps, logs mode `boost`; RAM trim =
  `release_working_sets()` (accessible user processes, skip self/System/
  Idle, best-effort) after the clean thread; status
  `<bytes> freed · memory X% → Y%`. One-click Boost during scan/review
  queues via `boost_after_scan_`. Sidebar `last_page` migrated by
  `nav_version` (v2 when Boost inserted after Clean).
- StartupApproved lives in the entry's hive (HKLM Run→`StartupApproved\Run`,
  WOW6432→`Run32`, HKLM RunOnce→`RunOnce`, all-users folder→HKLM
  `StartupApproved\StartupFolder`); machine flags need elevation — UI
  disables the toggle and explains without admin.
- Leftover heuristics conservative: tokens from display name only (min 4
  chars, generic vendors excluded), exact or prefix/word-prefix match
  (never substring); name-guessed items start unchecked, only exact
  snapshot targets preselected (`TraceSnapshot::guessed_*`).

## Installer and shortcuts

- `setup.cpp` = installer + uninstaller (`--uninstall`); embeds app as
  RCDATA 501 (`.rc` depends on built app; incremental build rebuilds setup
  when app changes). `asInvoker`; Install/Uninstall self-elevate
  (`runas`) carrying flags + `--elevated` + `--auto` (no second click).
  Finish launches the app unelevated via duplicated shell token only on
  success + checkbox (`CreateProcessWithTokenW`, explorer fallback).
- Install: `SHCreateDirectoryExW`; close running app first
  (`WM_APP_QUIT`); copy self as `Uninstall.exe`; HKLM key only elevated
  and not `--no-system`.
- **Uninstall never deletes the install dir from the running
  Uninstall.exe**: spawn `%TEMP%\LightCleanerUninstall.exe`
  (`--uninstall-continue "<dir>" <0|1> [--no-system]`), which removes
  shortcuts, HKCU Run value, HKLM key, install dir, optionally
  `%APPDATA%\LightCleaner`, then self-deletes (`cmd /c ping... & del`);
  the CreateProcessW command vector must be null-terminated.
- Shortcuts (`shell_integration.*`): first interactive launch prompts
  once when missing (`shortcuts_prompted`); existing ones refreshed
  silently every launch; FOLDERID paths, never hardcoded profiles.
- QA flags: `--unattended --dir <sandbox> --no-system`; poll until dir,
  temp copy and shortcuts disappear.

## Platform notes

- Task Scheduler: per-user `LightCleaner Auto Clean - <profile>`; logon
  trigger needs the explicit current user; NextRunTime is local `DATE`.
- `fs_recycle_paths` never falls back to permanent deletion on COM/shell
  failure (returns 0/error; caller counts failed) — code over stale header.

## Definition of Done

- [ ] `scripts\build.bat`: `TEST_OK` + `BUILD_OK`, no warnings.
- [ ] New/changed core logic covered in `src\tests\`.
- [ ] Tests never touch real user data or registry outside
      `HKCU\Software\LightCleanerTests` / `%TEMP%\LightCleaner-tests-*`.
- [ ] Relaunched/left running only in phase 2; docs updated on behavior change.

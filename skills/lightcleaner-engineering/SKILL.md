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

## Context Zoom (hard method)

- **Zoom in**: smallest repro, exact call site, verify locally. For
  well-localized defects only.
- **Zoom out**: before editing shared infrastructure (scan/clean pipeline
  state, rule registries, platform IO caches, custom-drawn UI text caches),
  enumerate every consumer and writer of the shared state and re-check
  invariants: never hold a pointer into a container across nested calls that
  can mutate it (swap/realloc — copy the value or re-fetch); cache keys must
  include every dimension that changes the artifact unless provably
  compensated at use; cached rasterized text must composite in the
  renderer's blending space (DirectWrite ClearType = linear light, sRGB
  transfer; gamma-space compositing produces rainbow fringes).
- Symptom in several surfaces at once ⇒ shared layer (zoom out); in exactly
  one place ⇒ zoom in. Full definition in the global rules and in
  `windows_tools\AGENTS.md`.
- Levels: N0 path/rule · N1 module/component · N2 scan/clean pipeline ·
  N3 global state/config/session rules · N4 OS/permissions/schedules.
  Declare the level; one hypothesis + prediction at a time, cheapest
  refuting test first.
- Mandatory zoom-out triggers: 2 failed attempts at one level; a measurement
  contradicts the local code; the fix needs magic numbers/sleeps/special
  cases; works isolated, fails integrated; same symptom elsewhere; previous
  fix moved the problem. After 3 zoom-outs without progress, stop and hand
  over the log.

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
  the rule has `AllowSystem`; skip locked files. Manual cleaning may prompt once
  to close running apps whose targets are selected (`AppProcess` mapping in
  clean_view.cpp + `close_running_processes`: WM_CLOSE, wait, terminate), only
  after explicit confirmation and never in schedules / `--auto-clean`; locked
  files are still skipped and reported. Apps are not reopened afterwards.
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
- **Live Windows shell state is protected (v1.1.x incident)**: deleting
  `HKCU\...\CurrentVersion\Explorer\FileExts`, `Taskband`, `Streams`,
  `StartPage*`, `UFH\SHC`, `Shell Extensions\Cached` or the `BagMRU`/`Bags`
  trees while Explorer/Start Menu/sihost are running left Explorer and sihost
  spinning at >100% CPU and lost UserChoice associations. `clean_plan.cpp`
  hard-blocks those registry prefixes and live shell package data
  (`MicrosoftWindows.Client.CBS_*\LocalState\EBWebview`, `AppData`,
  `ShellExperienceHost_*\LocalCache`), and `rule_classifier.cpp` marks rules
  touching them (including external `ComDlg32` rules) Aggressive so Standard
  levels never select them. Builtin `windows.recent` keeps its `OpenSavePidlMRU`
  target. Never delete live shell state from a running shell; keep these
  guards and their tests.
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

## Lessons from the v1.1.x live-shell and Standard-default audit (hard rules)

- **Live Windows shell/association state is never deletable from levels**:
  `clean_plan.cpp` blocks `HKCU\Software\Classes\MIME\Database\Content Type`
  (MIME/association mapping), every `HKCU\Software\Classes\.ext` per-user
  association class, `Explorer\FileExts/Taskband/Streams/StartPage*/ComDlg32`,
  `UFH`, `Shell Extensions\Cached`, `BagMRU/Bags` and live shell package data
  (`MicrosoftWindows.Client.CBS_*\LocalState\EBWebview`, `AppData`,
  `ShellExperienceHost_*\LocalCache`). `rule_classifier.cpp` marks rules
  touching them **Aggressive** so Standard levels 1-3 never run them. Deleting
  them while Explorer/Start Menu/sihost are live caused Explorer/sihost >100%
  CPU spinning and lost file associations (incident fixed and tested).
- **Browser user-facing data is not a cache**: `Bookmark Favicons`
  (`favicons*`) and `Bookmark Backups` (`Bookmarks.bak`) for Edge/Chrome are
  classified Aggressive and excluded from every level. Standard may clean
  browser cache/history/telemetry only; never bookmark icons/backups or other
  user-facing browser DBs. If a user-facing file is ever recycled by mistake,
  it is recoverable from the Recycle Bin (`recycle_user_data=1` for Privacy
  rules): close the app, restore the file to the profile, reopen.
- **Batch checkboxes follow Standard defaults silently**: in Expert mode the
  master `All rules` row and every category/group checkbox select only
  Standard-eligible rules (exclude Aggressive, Winapp3, and Session rules while
  Session Guard is on). Never prompt for aggressive/session rules from a
  batch toggle. Counts and checkbox state in `expert_group_checked` are
  computed from selectable rules only; clicking a fully selected group clears
  every rule in it (second click always unselects, including previously
  manually enabled aggressive rules). Single-rule checkboxes keep the
  confirmation dialog.
- **Aggressive / Winapp3 rules never persist**: `AppModel::ensure_valid_selection`
  drops them from `enabled_rule_ids` on load (and saves), and
  `apply_group_level_impl` purges any enabled aggressive/Winapp3 rule whenever a
  level is applied. This prevents a rule reclassified from Privacy to
  Aggressive (e.g. browser Bookmark Favicons/Backups) from staying enabled in
  `config.ini` and running inside a Standard level clean. They can still be
  ticked explicitly in Expert mode for a single session.
- **`suppress_alerts` setting**: default off; when on it skips confirmation
  dialogs for single aggressive/session rule toggles, Full level confirmation
  and Level 1/2/3 clicks. Batch toggles still exclude aggressive/session
  silently (never enable aggressive silently). Schedules/`--auto-clean` keep
  Session Guard stripping. The close-running-apps prompt is never suppressed
  (closing apps can lose unsaved work and requires explicit confirmation).
- **Never clean browser profile data while its browser is running**:
  deleting cache / code cache / Service Worker / GPU cache files under a live
  Edge/Chrome/Firefox process leaves pages unstyled or missing CSS until a
  manual refresh. `clean_rule()` hard-skips any rule whose
  `browser_process_for_rule()` is running (`rule_blocked_by_running_browser` +
  `any_process_running`), and `safe_boost_rules()` excludes those rules while
  the browser is open. Manual cleaning may close the browser first with explicit
  confirmation; Boost, schedules and `--auto-clean` skip and report skipped.
- **Manual close-apps prompt (only close, never reopen)**: `start_clean()`
  detects running apps whose selected rules target their data
  (`AppProcess` mapping in `clean_view.cpp`: Edge/Chrome/Firefox/Brave/Opera/
  Vivaldi, Discord, Steam, VS Code, Spotify, Slack, Telegram, OBS), shows one
  confirmation listing them, then `close_running_processes` sends `WM_CLOSE`,
  waits 1.8 s and terminates remaining PIDs. Manual cleaning only; schedules
  and `--auto-clean` never close apps; nothing is reopened afterwards.
- **Clean logs are ordered TXT**: `clean-<timestamp>.txt` (`report_to_text`)
  with header (timestamp, mode, summary/totals) and rules sorted by bytes freed
  (largest first), each with rule id, freed bytes and cleaned/skipped/failed
  counters. Legacy `report_to_csv` / `report_parse_last_totals` stay for old
  logs and tests; new GUI and `--auto-clean` runs write `.txt` only. Rules
  with zero bytes still appear (registry/history). The log still stores only
  per-rule counters (no item paths/reasons); a future item-level log would make
  support feedback precise. Without elevation, `%WinDir%`/`%ProgramFiles%`/
  `%ProgramData%` targets are skipped by design — document that in feedback
  instead of treating it as failure.
- **Any browser bookmark/favicon rule is Aggressive**: tokens `favicon` and
  `bookmark` (case-insensitive, any rule section/file key) keep every
  Chromium/Gecko/WebView/browser rule that deletes bookmarks, favicons, backup
  files or `favorite*.bak/.json` out of all Standard levels. Never narrow that
  match to Edge/Chrome names.

## Boost page and tray Boost (v1.2.x)

- Sidebar has a `Boost` page right after `Clean` (`PageBoost`); persisted
  `last_page` indices are migrated with `settings.nav_version` (old configs
  without `nav_version` shift `last_page >= 1` by one; new saves write
  `nav_version=2`).
- Boost is **Safe rules only** (temporary files/caches): `safe_boost_rules()`
  picks available `RiskClass::Safe` rules; preview scans them off-thread via
  the existing `ScanPool` and shows `Memory usage %` (`GlobalMemoryStatusEx`)
  and `Temporary files` size. It never includes Privacy/Session/Aggressive
  rules, never prompts to close apps (`active_mode_ == L"boost"` skips the
  close-apps prompt), never reopens apps, and logs with mode `boost`.
- RAM release = `release_working_sets()` in `platform/process_state.*`:
  `SetProcessWorkingSetSize(-1,-1)` on accessible user processes (skips
  self/System/Idle; best-effort, no standby-list admin call). Runs after the
  clean thread finishes; `finish_clean` records
  `"<bytes> freed · memory X% → Y%"` and keeps it on the Boost page/toast.
- Tray quick panel is a **custom-drawn flyout window** (`LightCleaner.TrayMenu`,
  `show_custom_tray_menu` in main_window.cpp), NOT a Win32 HMENU: header
  (accent lightning tile + LightCleaner/version), PC boost card (memory %,
  temporary files, accent Boost button) and rows (Open, Analyze now, schedule
  profiles when present); never put Quit in the flyout. It uses `Canvas`/
  `apply_window_theme`, rounded window region, Esc/Enter, and returns action ids
  (`4` Boost runs `open_show(); switch_page(PageBoost); start_boost_clean();`,
  `1` Open, `2` Analyze, `100+i` schedule page/profile). Tray clicks: single
  left click opens the flyout when `AppSettings::tray_mini_layout` is true
  (default; when off left click does nothing), double click opens the main
  window, right click shows `show_themed_menu` with a checked "Show quick panel"
  toggle and Quit. Position it bottom-right of the monitor work area (8 px
  margin, clamped); dismiss on any outside mouse button-up, deactivation,
  capture loss, foreground poll, Esc and WM_CLOSE. Guard against double-open
  and arm dismiss handlers only after showing/focusing. Keep `tray_layout` as
  the single source for paint + hit rects.
- One-click Boost while scan/review is in flight queues `boost_after_scan_`;
  do not kill/close apps or delete Privacy data from Boost.

## Lessons from the 28.5 GB clean report (correctness + perceived speed)

- **Cross-rule dedupe is mandatory**: builtin rules and Winapp2 entries overlap
  heavily at level 2 (for example `builtin:windows.temp` and
  `winapp2:Windows Temporary Files`, Edge/Crash dumps/History/etc.). Without
  dedupe the same files are cleaned/attempted twice and the log double-counts
  bytes (`TOTAL 28.5 GB` for ~15 GB of real data). Key = lowercased `path`
  (plus `|value` for RegValue). The **first owning rule (lowest rule index)**
  keeps the item:
  - `clean_view.cpp start_clean()` filters duplicate items across jobs before
    starting the thread;
  - `auto_clean.cpp run_profile_clean()` does the same for scheduled runs;
  - `MainWindow::recompute_effective_totals()` computes `effective_rule_bytes_`
    / `effective_rule_items_` used by the footer, Standard rows, Expert rows and
    the details pane (cached, recomputed lazily via `totals_dirty_`).
- **Never enqueue invisible per-rule scans on selection changes**: toggling a
  level or a checkbox only updates `enabled_rule_ids` and calls
  `schedule_auto_analyze()`, which debounces (650 ms, timer id 3) a single
  visible `start_analyze()` run (progress bar + Stop) and only when a scan
  generation already exists. `start_analyze()` cancels timer 3. Explicit
  Analyze/clean cancels the pending timer. This avoids ~120 silent scans plus
  a second full Analyze when the user clicks Analyze right after.
- **Rebuildable-named external rules are Safe** (`rule_looks_rebuildable` in
  `rule_classifier.cpp`): if no session/privacy/aggressive fingerprint matched
  and the rule has no `Warning=`, names containing cache/caches, temporary,
  temp files/folder, logs, log file(s), crash reports, crash dumps, crashpad,
  dumps, thumbnails, telemetry, diagnostics, error reporting classify as
  `Safe`. They join level 1 Minimal and are deleted permanently (fast, frees
  disk immediately) instead of going to the Recycle Bin. Tests assert that
  every external Safe rule has a rebuildable name and that every
  Cookies/Passwords entry stays Session.
- **Clean progress must be visible**: `clean_rule(..., std::atomic<size_t>*
  progress = nullptr)` increments per processed item (RAII tick inside the item
  loop), `CleanShared::items_done` feeds the footer text
  (`Cleaning · <rule> · N items (i/total)`), and timer 1 repaints the window
  while `scanning_ || cleaning_` (previously the footer froze for the whole
  duration of a long rule).
- **QA lesson**: never delete logs by "modified in the last N minutes" when
  restoring user state - it also deletes the user's real clean logs. Delete
  only the exact QA artifacts created (specific filenames/timestamps).

## Installer and shortcuts invariants (v1.1.0)

- `src\setup\setup.cpp` is a single exe with two faces: installer (default)
  and uninstaller (`--uninstall` or `--uninstall --unattended`). It embeds
  `build\LightCleaner.exe` as RCDATA 501 (`resources\LightCleanerSetup.rc`
  depends on the built app; build-incremental rebuilds the setup when the app
  exe changes). Manifest stays `asInvoker`; Install/Uninstall self-elevate via
  `ShellExecuteExW runas` carrying the user's checkbox flags (`--no-desktop`,
  `--no-startmenu`, `--no-launch`, `--dir`, `--remove-data`) plus `--elevated`
  and `--auto`: the elevated copy runs Install/Uninstall directly without
  waiting for another click.
- Install: `SHCreateDirectoryExW` for the target dir (not CreateDirectory:
  parents may not exist), write payload to `<dir>\LightCleaner.exe`, copy self
  to `<dir>\Uninstall.exe` (skip when already that path), create shortcuts
  per options, close a running app first (`PostMessage(WM_APP_QUIT)`), write
  HKLM Uninstall entry only when elevated and not `--no-system`. The install
  does not launch the app by itself: clicking Finish on the unelevated setup UI
  closes it and, only when the install succeeded and "Launch LightCleaner after
  installing" is checked, starts the installed exe at normal integrity by
  duplicating explorer's shell token (`CreateProcessWithTokenW`; direct spawn
  when not elevated, `explorer.exe "<exe>"` as last resort; `AllowSetForegroundWindow`
  for the child).
- Uninstall: never delete the install dir from the running Uninstall.exe.
  Always spawn the cleanup from `%TEMP%\LightCleanerUninstall.exe`
  (`--uninstall-continue "<dir>" <0|1> [--no-system]`, wait=false) and exit.
  The temp copy closes the app, removes Desktop + Start Menu shortcuts, the
  HKCU Run value `LightCleaner`, the HKLM Uninstall key, the install dir and
  optionally `%APPDATA%\LightCleaner`, then self-deletes via
  `cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q "<self>"` - remember the
  command-line vector passed to CreateProcessW must be null-terminated (a
  missing trailing L'\0' silently broke self-delete).
- App shortcuts (`platform\shell_integration.*`): first interactive launch
  (not `--minimized`) prompts once when shortcuts are missing
  (`shortcuts_prompted` in config.ini); existing Desktop+Start Menu shortcuts
  are refreshed silently to the current exe on every launch (update case).
  Shortcut paths use FOLDERID_Desktop / FOLDERID_Programs (respects
  redirections), never hardcoded profile paths.
- QA flags: `--unattended --dir <sandbox> --no-system` install, re-run for
  update, `Uninstall.exe --uninstall --unattended --dir <sandbox> --no-system`
  to remove; poll for install dir + temp copy + shortcuts to disappear.

## Definition of Done

- [ ] `scripts\build.bat`: `TEST_OK <n> checks` and `BUILD_OK`, no warnings.
- [ ] New/changed core logic covered in `src\tests\`.
- [ ] Tests never touch real user data or registry outside
      `HKCU\Software\LightCleanerTests` / `%TEMP%\LightCleaner-tests-*`.
- [ ] App rebuilt, relaunched, left running; docs/plan updated when behavior changes.

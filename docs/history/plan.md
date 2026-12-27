# LightCleaner - Implementation Plan

> Status: executing. Name: `LightCleaner` (repo target `LightSuite/LightCleaner`,
> worked from this repo root wherever it is cloned). Decisions from the 2026-12-24
> debate are resolved in section 12.

## 1. Vision

A tiny, native Win32 system toolkit for the Light suite: the CCleaner + Enhancer
(Winapp2.ini) + Revo Uninstaller replacement we actually want to run.

- **Ultra fast, ultra light**: native C++17 / Win32, single portable exe, no web
  runtime, no telemetry, no installer, no admin requirement. DirectWrite UI on
  an off-screen canvas, virtualized lists, parallel background scanner.
- **Safe by default, never poison**: nothing that can sign the user out (browser
  cookies, local storage, login data, app sessions such as Spotify, Steam or
  Discord) is ever checked by default, and schedules can never include those
  rules while Session Guard is on. The user has to opt in explicitly, with a
  clear warning.
- **Total control, still easy**: tri-state category tree, per-rule details with
  the exact expanded paths and registry keys, scan preview before any delete,
  per-rule and global exclusions, dry-run, full log, registry backup.
- **Bundled Winapp2.ini**: the community database is injected into the repo and
  embedded in the exe now; we maintain it ourselves and re-check upstream
  periodically (`scripts\check-winapp2.ps1`). No on-demand download in the app.
- **PC boost**: Boost page (memory usage %, temporary files size, one-click
  Boost) plus tray menu default Boost item: cleans Safe temporary rules, then
  trims user process working sets; never Privacy/Session data, never closes or
  reopens apps.
- **Scheduled automatic cleaning**: per-user Windows Task Scheduler task (works
  with the app closed), idle/battery/metered/fullscreen conditions, clean
  profiles, tray summary notification and CSV log.
- **Startup manager**: Run/RunOnce keys (both registry views), Startup folders,
  StartupApproved enabled/disabled state like Task Manager, backup before
  delete, open file location / registry key.
- **Uninstaller + leftovers (Revo-style)**: list installed programs from the
  Uninstall registry keys, snapshot the trace before running the vendor
  uninstaller, then scan and remove leftover files/folders, shortcuts and
  registry keys that the uninstaller forgot. Also a standalone leftovers scan.
- **Native Windows 11 look**: same custom-drawn Win32 + DirectWrite + theme
  pipeline as LightMusic/LightAPO (follows Windows light/dark and accent,
  per-monitor DPI aware, 4/8/12/16 spacing, defined text hierarchy, Fluent
  icons, custom popups instead of `MessageBoxW`). UI in English.

## 2. Goals and non-goals

### Goals (v1)

- Built-in curated cleaning rules (Windows, browsers, common apps) + bundled
  Winapp2.ini (4,000+ entries), plus optional manual import of custom rules and
  Winapp3.ini.
- Analyze -> review -> clean workflow with exact size/file counts per rule and a
  per-rule item preview.
- Session Guard risk classification with four classes and safe defaults.
- File and registry cleaning with backups (`reg export` before any registry
  delete) and per-user exclusions.
- Scheduled cleaning via per-user Task Scheduler tasks, multiple profiles,
  `--auto-clean` headless mode, tray notification and CSV logs.
- Startup manager (enable/disable/delete items, startup folders, approval
  state).
- Uninstaller with trace snapshot + leftover scan/clean, and a standalone
  leftovers scan.
- Single portable `LightCleaner.exe`; `%APPDATA%\LightCleaner` for user data.

### Non-goals (v1)

- No "PC optimizer", no RAM cleaners, no registry "defrag", no fake speed
  claims.
- No background service, no kernel driver, no UAC requirement at startup.
- No automatic process killing to unlock files (skip locked files and report
  them). Manual cleaning may ask once to close running apps whose targets are
  selected, close them (graceful then terminate) and never reopens them;
  schedules/`--auto-clean` never close apps.
- No telemetry, ads, bundles or account system.
- No software updater / driver updater.
- No real-time protection / antivirus behavior.

## 3. Constraints and conventions

- Native C++17 / Win32, MinGW-w64 `g++` + `windres` (same as LightAPM /
  LightMusic), statically linked libgcc/libstdc++, only Windows system DLLs
  (`user32`, `gdi32`, `shell32`, `shlwapi`, `advapi32`, `ole32`, `oleaut32`,
  `uuid`, `comctl32`, `taskschd`, `dwmapi`, `gdiplus`, `dwrite`, `ole32`).
- Single source of truth for version: `src\app_version.h`; window title
  `LightCleaner v<version>`.
- Data in `%APPDATA%\LightCleaner` (config, cache, backups, logs); atomic
  temp+replace writes. No hardcoded user paths or drive letters.
- All app UI, code, comments, docs and commit messages in English.
- UI follows Windows light/dark + accent automatically; no theme switch.
- Never commit, push, tag or publish unless explicitly asked.
- No admin required for normal use. HKLM/Windows rules and common startup items
  are flagged "Requires administrator" and skipped (or cleaned only when the
  app was explicitly launched elevated); never auto-elevate in the background.
- Subagent routing (global rule): implementation/editing/fixing on
  `ollama-cloud/deepseek-v4.1-flash:1214`; audits/reviews on
  `opencode-go/glm-5.3-flash` and `opencode-go/qwen3.8-flash`.

## 4. Safety model

### 4.1 Risk classes

Every rule, built-in or external, gets exactly one class:

| Class | Meaning | Default | Examples |
|---|---|---|---|
| `safe` | Rebuildable temp/cache/log data, no account state, no user content | ON for built-in `safe` rules only | `%TEMP%`, browser HTTP cache, GPU/shader caches, app `Cache`/`Code Cache`/`GPUCache`, crash dumps, thumbnails |
| `privacy` | Erases records the user may want to keep, does not sign out | OFF | history, download history, recent files, jump lists, Win+R history |
| `session` | Can sign the user out or delete credentials (cookies, storage, tokens, app login state) | OFF, Session Guard protected | browser `Cookies`, `Local Storage`, `Session Storage`, `IndexedDB`, `Login Data`, `Web Data`, `Local State`, `Sessions`; Spotify/Steam/Discord login data |
| `aggressive` | Settings, user content or high-risk operations | OFF, double confirmation | Winapp3.ini entries, `Documents`/`Downloads`/`Desktop` contents, Recycle Bin, config/preferences files |

- Every external Winapp2.ini entry starts unchecked regardless of any `Default=`
  key; only our built-in `safe` rules start checked. Rules with a `Warning=` are
  never checked by default.
- External entries are shown when their `Detect*` keys match the system
  (winapp2 semantics), with a "Show undetected entries" power toggle. The
  bundled database always exposes the detected set; the rest is hidden.
- Winapp3.ini rules are never bundled: manual import only, all classified
  `aggressive`, hidden behind the power toggle and a confirmation dialog.

### 4.2 Session Guard (default ON)

- Master switch ON (default):
  - `session` rules are never selected by default; every new/unseen session
    rule starts unchecked. A session rule the user explicitly confirmed stays
    enabled while Session Guard stays on (persisted selection); turning the
    guard on unchecks them, and batch/group enables ask once before including
    them.
  - Schedules never include `session` rules; the CLI `--auto-clean` path
    re-validates the plan and strips any `session` rule (Session Guard is
    always on for schedules).
  - Manually checking a `session` rule shows an inline confirmation naming the
    affected app/browser ("Deleting cookies and site data signs you out of
    Chrome and every website you are logged into"); the checkbox only flips
    after confirming.
- Turning Session Guard off asks for confirmation; it never enables anything by
  itself.
- Session state is protected at the path-fingerprint level too (defense in
  depth), so a winapp2 entry that forgets to mention cookies is still caught:

```
Session fingerprints (case-insensitive, any depth)
  files:   cookies*, login data*, local state*, web data*, *token*,
           session*, *session*, preferences*, secure preferences, key4.db,
           logins.json, key3.db, signons.sqlite, cookies.sqlite, places.sqlite
  dirs:    local storage, session storage, indexeddb, service worker*,
           sessions, network, storage, userdata, users, profiles, cache\data,
           localcache, leveldb*, *.ldb, *.log (leveldb) under profile roots
  apps:    Spotify %APPDATA%\Spotify\users, Steam %LOCALAPPDATA%\Steam\userdata,
           %APPDATA%\Steam\config, Discord Local Storage/Cookies/IndexedDB,
           Telegram tdata, WhatsApp session data, Teams/Slack storage, OneDrive
           settings, Battle.net/Epic/EA/Ubisoft login caches
```

- Classification order: explicit `Risk=` annotation (built-in / custom) >
  explicit fingerprint list > path/file-name heuristics > default `privacy` for
  unknown external rules (never silently `safe`).
- The classifier always overrides Winapp2.ini intent: an entry named "* Cookies
  *" or containing `Cookies*`/`Local Storage` is `session` even if the database
  does not flag it.

### 4.3 Path and registry validation (before any delete)

- A delete target is canonicalized (`GetFullPathNameW`, `\\?\` for long paths)
  and rejected if it is:
  - a drive root, `%SystemDrive%`, `%WinDir%`, `%UserProfile%`, `%APPDATA%`,
    `%LOCALAPPDATA%`, `%ProgramData%`, `%ProgramFiles%`, `%ProgramFiles(x86)%`,
    `%PUBLIC%` or a top-level known folder (`Desktop`, `Documents`, `Downloads`,
    `Pictures`, `Music`, `Videos`, `Favorites`, `Contacts`);
  - shallower than two path components below a drive root, unless the rule is
    a built-in with an explicit allow marker.
- Recursive delete never follows reparse points (junctions/symlinks): links are
  skipped and reported; only explicitly matched link files may be removed.
- Files with the system attribute are skipped unless a built-in rule explicitly
  allows them.
- Locked/in-use files: skipped, counted, reported ("Close Chrome for a full
  clean"); never terminate or suspend processes.
- Registry: only explicit keys from rule keys are touched (no enumeration from
  a root); whole-key deletes use `RegDeleteTreeW`; every target key is exported
  to a `.reg` backup in `%APPDATA%\LightCleaner\backups\registry\<timestamp>\`
  before deletion; restore by double-click or app action.
- The clean plan is validated twice: when built and again immediately before
  execution.

### 4.4 Clean workflow

1. **Analyze**: scan checked rules in parallel, stream sizes/counts to the UI,
   keep the exact file list for the plan.
2. **Review**: per-rule details (expanded paths, patterns, flags, warning, risk
   badge, exclusions) and item preview; user can exclude an item/dir/pattern.
3. **Clean**: execute the validated plan; permanent delete for caches
   (`safe`), Recycle Bin (`IFileOperation`) by default for `privacy`/
   `aggressive` file rules, permanent for registry after backup. A failed
   Recycle Bin operation is reported as failed/skipped and never escalated to
   permanent deletion.
4. **Report**: cleaned/skipped/failed counts and bytes, elapsed time, log file;
   tray notification for scheduled/unattended runs.

## 5. Rules engine

### 5.1 Rule model

- `Rule`: id, source (`built-in`, `custom`, `winapp2`, `winapp3`), display name,
  category, description, warning, risk class, default flag, file keys,
  registry keys, exclude keys, detect keys.
- `FileKey`: base directory (env vars, wildcards allowed in path segments),
  patterns (`;`-separated, `*`/`?`), flags (`RECURSE`, `REMOVESELF`).
- `RegKey`: key path + optional `|value` (value only) or whole key.
- `ExcludeKey`: `FILE|dir|pattern`, `PATH|dir|pattern` (subtree),
  `REG|keypath`.
- Built-in rules live in `data\builtin_rules.ini` embedded as RCDATA (301),
  using the Winapp2 syntax plus `Id=`, `Risk=`, `Default=on|off`,
  `Description=`, `AllowSystem=`, `AllowShallow=`.

### 5.2 Winapp2.ini compatibility

Supported keys (tolerant parser: BOM, CRLF/LF, `;` comments, blank lines,
case-insensitive key names, numbered suffixes `Detect1..N`, `FileKeyN`,
`RegKeyN`, `ExcludeKeyN`):

- `[Section Name *]`, `LangSecRef=3001..3044`, `Section=<group>`
- `Detect*`, `DetectFile*` (wildcard accepted in last path segment and as a
  superset), `DetectOS`, `SpecialDetect` (mapped for known browser tokens;
  unknown tokens keep the entry hidden and flagged)
- `Warning=`
- `FileKeyN=`, `RegKeyN=`, `ExcludeKeyN=`
- `Default=` parsed but never used to enable external entries

Environment variables: standard Windows ones plus the CCleaner-only aliases
used by the database (`%Documents%`, `%Music%`, `%Pictures%`, `%Video%`,
`%LocalLowAppData%`, `%CommonAppData%`, `%CommonProgramFiles%`,
`%ProgramFiles%` both views).

- Parsing: single pass, no regex, < 120 ms cold for the full ~5 MB database,
  < 30 ms from a binary cache (`cache\rules.cache`) keyed by SHA-256 + mtime +
  format version.
- Grouping: Winapp2 entries grouped by `Section=` when present, else by the
  `LangSecRef` category table (Applications 3021, Internet 3022, Multimedia
  3023, Utilities 3024, Windows 3025, browsers 3026..3044, Games).
- Sources, in priority order: embedded built-in rules -> embedded Winapp2.ini
  -> `custom.ini` (`%APPDATA%\LightCleaner\rules\custom.ini`) -> manually
  imported `winapp3.ini` (`%APPDATA%\LightCleaner\winapp3.ini`). Duplicate
  section names across external sources are kept once (first source wins).
- Winapp2.ini is CC-BY-SA-4.0 (MoscaDotTo/Winapp2): the license notice and
  attribution ship in `data\WINAPP2-NOTICE.txt` and the README/about.
- Maintenance: `scripts\check-winapp2.ps1` fetches the upstream header/version
  and reports or updates `data\winapp2.ini` with hash and entry count; run
  periodically by us, never on demand from the app.

### 5.3 Built-in curated rules (initial set, all `safe` unless noted)

- Windows: user temp (`%TEMP%`), Windows temp (admin flagged), crash dumps and
  minidumps, Windows Error Reporting queue, thumbnail/icon cache (rebuildable),
  DirectX/NVIDIA/AMD/Intel shader caches, Delivery Optimization cache (review),
  Windows Update download cache (admin flagged), Windows Recent/Jump Lists/
  TypedPaths/RunMRU (`privacy`), Recycle Bin (`aggressive`).
- Browsers (Chrome, Edge, Firefox, Brave, Opera, Vivaldi; all profiles):
  `Cache`, `Code Cache`, `GPUCache`, `ShaderCache`, `GrShaderCache`,
  `Service Worker\CacheStorage`, `Crashpad\reports`, `DawnCache`,
  `component_crx_cache`, Firefox `cache2`, `startupCache`, `jumpListCache`
  (`safe`); History, Session, Form data, Cookies, Local Storage, IndexedDB,
  Login Data, Local State (`privacy` / `session` — never checked by default).
- Apps: Spotify cache dirs, Discord cache dirs, Steam `htmlcache`/logs/shader
  cache, Teams/Slack/Telegram/WhatsApp caches, OBS logs, Office recent
  (`privacy`), Microsoft Store cache. Each app: only cache paths default on;
  login/session paths always `session`.
- No registry rules enabled by default. Registry cleaning rules (`privacy`)
  exist only for well-known transient history keys (RecentDocs, RunMRU,
  TypedPaths, Recent file lists) and are opt-in.

## 6. UX

Window ~1180x760 logical, min 1000x640, per-monitor DPI aware, custom-drawn.
Navigation sidebar: Clean, Schedule, Startup, Uninstaller, Exclusions, Settings.

### 6.1 Standard vs Expert mode (Clean page)

- **Standard mode (default)**: the Clean page does not expand every rule.
  Instead it lists **every detected app on the PC**: curated apps with
  built-in rules first (Windows, Google Chrome, Microsoft Edge, Brave, Opera,
  Vivaldi, Mozilla Firefox, Spotify, Discord, Steam, Slack, WhatsApp, Telegram,
  Visual Studio Code, OBS Studio, Microsoft Office), then every other app
  detected through Winapp2.ini, each with one level selector:
  - **Global level bar** (`All apps`): one click applies `Off`, `1 Minimal`,
    `2 Standard` or `3 Full` to every listed app at once (level 3 asks Session
    Guard confirmation once). It shows the common level, `Mixed levels` or
    `Custom per-app selection`.
  - `Off` - nothing cleaned.
  - `1 Minimal` - only `safe` rules of that app (caches, temp, logs).
  - `2 Standard` - `safe` + `privacy` rules (adds history, recent lists; never
    signs you out).
  - `3 Full` - `safe` + `privacy` + `session` rules (cookies, site storage,
    logins). Asking for level 3 with Session Guard on shows a confirmation
    ("Signs you out"); schedules never include `session` rules, so a scheduled
    "Full" app runs at Standard.
  - Aggressive/Winapp3 rules never take part in levels.
  - Each app row shows: name, description, level selector, selected rule count,
    scanned size/item count (after Analyze) and an `Options` button.
  - `Options` opens a themed window for that app listing every individual rule
    mapped to it (built-in + Winapp2.ini, with risk badges and checkboxes) -
    the same rules Expert mode shows, filtered to the app.
  - A group whose selection is a custom subset (changed from Expert mode or the
    Options window) shows `Custom` in the selector; clicking a level applies
    that level's full set again.
  - Analyze scans every enabled rule (all apps' selected levels); Clean runs
    the validated plan.
- **Expert mode**: full tri-state rule tree grouped by category -> Winapp2
  section -> rule, with search, risk badges, size/count columns, details pane
  (expanded paths/patterns, warning, risk signals, View items, Exclude), and
  the same Analyze/Clean footer. Toggle `Standard | Expert` in the Clean header,
  persisted as `expert_mode`.
- Single source of truth for selection stays `enabled_rule_ids`; levels are
  computed sets applied to those ids (rules 1/2/3 are derived, never stored twice).

```
+--------------------------------------------------------------------------+
|  LightCleaner          [Search...]                   [Analyze (1.2 GB)]  |
+------------------+-------------------------------------------------------+
|  Clean           |  Windows                                              |
|  Schedule        |  [x] Temp files                       412 MB  1,203  |
|  Startup         |  [~] Windows Update cache             680 MB     42  |
|  Uninstaller     |  Applications                                         |
|  Exclusions      |  [x] Chrome cache                      98 MB    512  |
|  Settings        |  [ ] Chrome cookies         Signs you out  --       |
+------------------+-------------------------------------------------------+
|  Selected: 34 rules   1.2 GB to clean   12 skipped      [Clean 1.2 GB]  |
+--------------------------------------------------------------------------+
```

- **Navigation sidebar** (left, ~200 px): wordmark `LightCleaner` at the top.
- **Clean view (Expert mode)**:
  - Top bar: search box (filters rules/groups instantly), `Analyze` accent
    button, running state with progress and `Stop`.
  - Virtualized grouped rule tree: tri-state group checkboxes, per-row name,
    risk badge (`Signs you out`, `Aggressive`, `Admin`), size and item count;
    only visible rows painted; hover/selection/alternate tints match the suite.
  - Details pane: rule description, expanded paths/patterns/registry keys,
    warning text, `View items` list (scanned files with size; per-item exclude)
    and `Exclude...` action.
  - Footer: selection summary and `Clean` accent button (disabled while
    scanning or nothing selected), last clean summary + `Open log`.
  - Clean progress inline bar with cancel; final summary with cleaned/skipped/
    failed counts, bytes freed, elapsed time, `Open log`.
  - Checking a `session` rule triggers the Session Guard confirmation; group
    checkboxes apply the same policy to children.
- **Schedule view**: list of profiles (name, enabled toggle, next run, last
  result), editor card: frequency (once a day at HH:MM, every N days, weekly
  day/time, at logon + delay, idle), conditions (only when idle X min, skip on
  battery, skip when fullscreen/game is foreground), rule set (mirrors the
  Clean tree with its own checked snapshot; Session Guard rules cannot be
  checked), notification toggle, `Run now`, `Open Task Scheduler` link.
- **Startup view**: list of startup items (name, command, location, enabled
  state) from HKCU/HKLM Run/RunOnce (64/32 views) + Startup folders, with
  Task Manager style StartupApproved enable/disable, `Delete`, `Open file
  location`, `Open registry key`, `Refresh`; admin-required items flagged.
- **Uninstaller view**: searchable installed-programs table (Name, Publisher,
  Version, Size, Installed) with details pane; `Uninstall` runs the vendor
  uninstaller and after it exits scans leftovers (files, folders, shortcuts,
  registry keys from the pre-uninstall snapshot and name heuristics), shows
  them with checkboxes and sizes, and removes the confirmed ones (files to
  Recycle Bin, registry backed up). `Scan leftovers` works without running an
  uninstaller. `Refresh`.
- **Exclusions view**: user exclusions (`PATH|...`, `REG|...`), add/remove,
  plus read-only list of rule-level excludes from winapp2.ini.
- **Settings view**: Session Guard switch, delete mode (Recycle Bin for user
  data), Winapp2.ini info (bundled version, entries, detected), import
  custom/Winapp3, show undetected toggle, log retention, tray behavior (close
  to tray), start with Windows (`HKCU\...\Run`), keep backup copies of
  registry, about/attribution.
- **Tray**: icon states (idle / analyzing / cleaning / error), menu: Open,
  Analyze, Scheduled profiles submenu, Quit. `--minimized` starts hidden.
  Notifications through `Shell_NotifyIconW` (NIF_INFO).
- **Dialogs**: custom borderless themed confirm/notice windows, never
  `MessageBoxW`; themed owner-drawn menus and tooltips.
- **Theme/spacing/text**: identical rules to LightMusic/LightAPO: 4/8/12/16
  scale, >= 8 px gutters, hierarchy title/subtitle/section/body/hint/status,
  accent for positive actions, semantic amber/red only for risk badges, theme
  via `Theme` only, Fluent icon glyphs.

## 7. Scheduling

- Single source of truth: Windows Task Scheduler per-user task(s), named
  `LightCleaner Auto Clean - <profile>` (Task Scheduler COM `ITaskService`,
  interactive token, `TASK_RUNLEVEL_LUA`, no admin).
- Action: `"<current exe>" --auto-clean --profile "<name>" --quiet`.
- Triggers: daily/weekly with time, logon + delay, idle; settings: only when
  user logged on, start only if idle, stop on battery (`DisallowStartIfOnBatteries`,
  `StopIfGoingOnBatteries`), `MultipleInstancesPolicy=IgnoreNew`, execution
  time limit (default 30 min).
- `--auto-clean`: headless; loads config + rules, rebuilds the profile rule set,
  re-validates every rule against Session Guard and path validation, analyzes,
  cleans, writes CSV log, shows a temporary tray notification with the summary,
  exits with 0 (success) / non-zero (aborted, e.g. profile missing or
  validation failure). Never elevates, never prompts, never kills processes.
- App running: the task starts its own headless `--auto-clean` process, guarded
  by the mutex `Local\LightCleaner.AutoClean` so only one scheduled clean runs
  at a time (it can run alongside an open GUI; the GUI simply re-analyzes when
  the user asks). "Run now" in the UI performs the profile clean inside the
  visible Clean view instead.
- Schedule changes in the UI immediately create/update/delete the task through
  the COM helper; `Run now` executes the same path with visible progress.
- Next run time is read back from the task (`NextRunTime`) and shown in the UI;
  last run result/log path comes from the app's CSV log.

## 8. Architecture

```
LightCleaner/
  AGENTS.md
  plan.md
  README.md
  LICENSE
  SECURITY.md
  data/
    builtin_rules.ini        curated rules (embedded as RCDATA 301)
    winapp2.ini              bundled Winapp2.ini snapshot (RCDATA 302)
    WINAPP2-NOTICE.txt       CC-BY-SA-4.0 attribution
  resources/
    lightcleaner.ico, LightCleaner.rc
  scripts/
    build.bat                MinGW C++17 build + tests (TEST_OK / BUILD_OK)
    build-incremental.ps1
    check-winapp2.ps1        upstream version/entry check or update
    release-local.ps1        zip + sha256
  src/
    app_version.h
    main.cpp                 wWinMain, DPI, single instance, CLI flags
    app.*                    controller: window, tray, settings, rules, scan, clean
    core/                    pure logic, unit-tested (no Win32 UI)
      rule.*                 Rule model, FileKey/RegKey/ExcludeKey, flags
      ini_parser.*           INI section/key parser (winapp2 + built-in + custom)
      env_expand.*           %VAR% expansion, path normalization, wildcard match
      rules_loader.*         merge sources, detection evaluation, dedupe
      rule_classifier.*      risk classes + session fingerprints
      session_guard.*        policy: defaults, schedule filtering, confirmations
      clean_plan.*           plan building + safety validation
      scanner_logic.*        rule -> work items, aggregation, progress model
      exclusions.*           user + rule exclusions matching
      settings.*             AppSettings INI, enabled rules, profiles
      schedule.*             schedule model, validation, next-run calc
      format.*               sizes, counts, durations, dates
      report.*               CSV/text log formatting
      startup_logic.*        pure startup entry model, approval-state bytes
      uninstall_logic.*      pure installed-program/leftover models + matching
    platform/                Win32 integration
      util.*                 QPC, paths, known folders, process info
      storage.*              %APPDATA%\LightCleaner atomic files
      fs_scan.*              FindFirstFileExW walk + worker pool, reparse safety
      fs_clean.*             deletion engine, recycle bin, locked handling
      registry.*             RegKey scan/delete (WOW64 views)
      reg_backup.*           .reg export/import backup
      task_scheduler.*       per-user scheduled task COM helper
      process_state.*        running app detection, foreground fullscreen check
      startup.*              Run/RunOnce/StartupApproved/folders enumerate+act
      uninstall.*            installed programs enumerate, run uninstaller,
                             snapshot + leftover scan/delete
      startup_self.*         HKCU Run key for LightCleaner itself
      tray.*                 Shell_NotifyIconW wrapper + notifications
    ui/                      custom-drawn Win32 UI (suite patterns)
      theme.* text.* gfx.* ui_style.h app_icon.* themed_menu.*
      main_window.*          shell, navigation, commands, hotkeys
      clean_view.*           analyze controls, virtual rule tree, details pane
      schedule_view.*        profiles list + editor
      startup_view.*         startup manager
      uninstall_view.*       uninstaller + leftovers
      exclusions_view.*      exclusions manager
      settings_view.*        settings + about
      dialogs.*              themed confirm/notice/prompt windows
      widgets.*              checkbox/tri-state, buttons, badges, progress, scrollbar
  src/tests/                 test_main.cpp + per-area tests
  skills/
    lightcleaner-engineering/SKILL.md
    lightcleaner-ui/SKILL.md
```

### 8.1 CLI flags

- (none): open the main window.
- `--minimized` / `--tray`: start hidden in the tray.
- `--auto-clean --profile "<name>" [--quiet]`: run a schedule profile headless.
- `--analyze [--profile "<name>"] --json <path>`: dry-run scan for automation
  (writes a JSON summary, changes nothing).
- `--quit`: close the running instance cleanly.
- `--version`: print version.

### 8.2 Threading

- UI thread never blocks on I/O: scanning runs on a worker pool (2..8 threads,
  `hardware_concurrency` clamped) using overlapped directory listings
  (`FindFirstFileExW` with `FIND_FIRST_EX_LARGE_FETCH`), results streamed to the
  UI in ~100 ms batches (`WM_APP` progress messages, invalidate at most 10 Hz).
- Cleaning runs on a dedicated worker with per-rule progress; cancellation
  checked between files; UI shows progress and can cancel.
- All persistent writes are atomic temp+replace. State changes persist
  immediately (checkbox toggles debounced 300 ms).

### 8.3 Performance budgets

| Metric | Budget |
|---|---|
| Cold start to usable window (cache present) | < 150 ms |
| Idle memory (no scan, winapp2.ini loaded) | < 40 MB |
| Parse full winapp2.ini (~5 MB, 4k entries) | < 30 ms cached, < 150 ms cold |
| Detect pass over all winapp2 entries | < 60 ms |
| Analyze typical checked set (~40 rules, 50k files) | < 3 s on SSD |
| UI thread block during scan/clean | never > 16 ms |
| Rule tree scroll/filter with 4k+ rows | 60 fps (virtualized) |
| Binary size | one exe ~10 MB static incl. embedded winapp2.ini |

### 8.4 Tests

- `src\tests\`: pure logic tests for INI parser (real winapp2 subsets + full
  file, malformed lines, BOM/CRLF, numbered keys), env expansion, wildcard
  matching, detection evaluation, rule classifier (cookies/login/local
  state/spotify/steam/discord -> `session`; caches -> `safe`; unknown external
  -> `privacy`), session guard (defaults, schedule filtering, plan
  re-validation), path validation (roots, known folders, depth, reparse
  points, `..` traversal), exclusions, scanner aggregation, clean plan safety,
  settings round-trip, schedule model/next-run, startup approval bytes,
  uninstall/leftover matching, report formatting.
- Platform smoke tests run only against temp sandbox trees under
  `%TEMP%\LightCleaner-tests-*` (created junction traps, locked files, long
  paths, read-only files) and never touch real user data or the registry
  outside a throwaway `HKCU\Software\LightCleanerTests` key.
- `scripts\build.bat` ends with `TEST_OK <n> checks` and `BUILD_OK`.

## 9. Milestones (checklist)

### Phase 0 - Skeleton and spikes
- [x] Decide name (`LightCleaner`), scope and open questions.
- [x] Inject `data\winapp2.ini` (official snapshot version 261121, 4068 entries
      + notice) and embed it as RCDATA 302.
- [x] Repo layout: `AGENTS.md`, `README.md`, `LICENSE`, `SECURITY.md`,
      `.gitignore`, `skills/` guides; `app_version.h` (0.1.0), icon,
      `LightCleaner.rc`, `app.manifest`.
- [x] `scripts\build.bat` + `build-incremental.ps1` + `check-winapp2.ps1` +
      `release-local.ps1` + `make-icon.ps1`.
- [x] Port suite UI foundations from LightMusic (`theme`, `text`, `gfx`,
      `ui_style`, `app_icon`, `tray`, `themed_menu`).
- [x] Spike: parse and detect the full winapp2.ini (4068 entries parsed, 152
      detected on the dev PC, 0 invalid).
- [x] Spike: per-user Task Scheduler task create/update/delete/run without
      admin; `NextRunTime` read-back verified.

### Phase 1 - Core engine
- [x] `rule`, `ini_parser`, `env_expand`, `rules_loader` + tests.
- [x] `rule_classifier`, `session_guard` + tests (all session fingerprints).
- [x] `clean_plan` validation + tests (root/known-folder/depth/reparse guards).
- [x] `scanner_logic`, `exclusions`, `format`, `report` + tests.
- [x] `settings` (enabled rules, exclusions, profiles), `schedule` + tests.
- [x] `startup_logic`, `uninstall_logic` (programs, snapshot, leftover
      matching) + tests.
- [x] `data\builtin_rules.ini`: Windows, browsers, apps curated rules,
      embedded as RCDATA 301, classified and tested.
- [x] `levels` / app grouping: all detected apps in Standard mode, global
      level derivation, curated + Winapp2-detected buckets.

### Phase 2 - Platform layer
- [x] `util`, `storage`, `fs_scan` worker pool + sandbox tests/bench.
- [x] `fs_clean` deletion engine (permanent + Recycle Bin, locked files,
      read-only, long paths) + sandbox tests.
- [x] `registry` scan/delete + `reg_backup` export/import + sandbox tests.
- [x] `task_scheduler` COM helper (create/update/delete/run/query) + test.
- [x] `startup` (Run/RunOnce 64/32, StartupApproved, startup folders) +
      `startup_self`.
- [x] `uninstall` (installed programs, run uninstaller, snapshot, leftover
      scan/delete) + `process_state`.

### Phase 3 - Clean UI
- [x] Main window shell + nav (Clean, Schedule, Startup, Uninstaller,
      Exclusions, Settings) + tray + CLI flags (`--minimized`, `--quit`,
      `--version`).
- [x] Standard mode: every detected app with `Off | 1 Minimal | 2 Standard |
      3 Full` levels (derived from enabled ids), size/count, `Options` window
      with the app's individual rules, `Custom` marker for expert subsets,
      global `All apps` level bar (one click applies a level to everything).
- [x] Expert mode: search, Analyze/Stop, virtual tri-state rule tree, risk
      badges, size/count columns, details pane, item preview, exclude action,
      `Standard | Expert` toggle persisted as `expert_mode`.
- [x] Session Guard confirmation dialogs; admin-required badges.
- [x] Clean execution: progress, cancel, summary, log file, Open log (engine
      tested in sandbox + `--auto-clean`; real user data left untouched).
- [x] Visual verification gate (default 1180x760 + minimum 1000x640, light
      theme; dark uses the shared LightMusic palette) with PrintWindow captures.

### Phase 4 - Schedule, Startup, Uninstaller UI
- [x] Schedule view: profile list, editor, conditions, rule snapshot, Run now,
      next-run display.
- [x] `--auto-clean` headless flow: validation, Session Guard filtering, CSV
      log, tray summary notification, exit codes, single-run mutex (verified
      with a sandbox custom rule; session rule stripped).
- [x] Task created/updated/deleted without admin and verified while the app
      was closed (`--auto-clean` end-to-end sandbox run).
- [x] Startup view: list, enable/disable via StartupApproved, delete with
      backup, open file location / registry key, admin flags.
- [x] Uninstaller view: programs table, details, Uninstall + post-uninstall
      leftovers, Scan leftovers, confirm + remove (Recycle Bin / registry
      backup).
- [x] Exclusions view, Settings view (Session Guard, Winapp2 info, import
      custom/Winapp3, delete mode, startup, logs), About/attribution.

### Phase 5 - Polish, docs, audit, release
- [x] Performance pass: analyze of 14 rules / ~37k files in ~1.2 s, 4k-entry
      tree scrolls/filters instantly, startup < 1 s.
- [x] README (English, suite style) + screenshots + skills guides.
- [x] Audit by `opencode-go/glm-5.3-flash` and `opencode-go/qwen3.8-flash`;
      all valid findings fixed (batch aggressive confirmation, no permanent
      escalation on Recycle Bin failure, COM init for worker-thread recycling,
      per-target admin gating, reparse-point checks on plain path segments,
      HKLM StartupApproved keys per hive, modal quit/close handling, registry
      depth-2 branch blocklist, conservative leftover heuristics (unchecked
      guesses), scanner cancellation, schedule steppers at min size, JSON UTF-8
      conversion). Findings verified wrong against upstream docs (multiple
      Detect* = OR; HKCU\Software already blocked) were documented and kept.
- [x] `scripts\release-local.ps1` (zip + SHA-256), CI workflow.
- [x] Final verification matrix and delivery (app running on latest build,
      `TEST_OK 5165 checks`, `BUILD_OK`, 0 warnings).

### Later (post-MVP)
- [ ] Disk analyzer (folder size tree) and duplicate finder.
- [ ] Custom rule editor UI and per-profile rule sets export/import.
- [ ] Scheduled-task logon entries in Startup manager.

## 10. Verification matrix (MVP)

- `scripts\build.bat` -> `TEST_OK <n> checks` and `BUILD_OK`.
- Fresh start: clean config, built-in + bundled winapp2 rules loaded, only
  built-in `safe` rules checked, all `session` rules unchecked with "Signs you
  out" badge.
- Bundle: 4,000+ winapp2 entries parsed; detected subset shown, undetected
  hidden until toggle; every external entry unchecked; check a "* Cookies *"
  entry -> Session Guard confirmation; cancel leaves it unchecked.
- Schedule a profile with safe rules -> task created without admin, next run
  correct, `--auto-clean --quiet` cleans and logs, notification shows summary;
  session rule attempt -> blocked.
- Analyze a real system set (user temp + browser caches): preview matches
  cleaned result, locked files reported skipped, no process killed.
- Registry rule (throwaway HKCU key): backup `.reg` created before delete,
  restore works.
- Startup manager: disable/enable an item reflects in StartupApproved and
  survives refresh; delete backs up and removes; admin items flagged.
- Uninstaller: scan with a throwaway sandbox app entry shows leftovers; remove
  confirmed ones; snapshot protects against deleting unrelated data.
- Sandbox deletion traps: junction target survives, roots/known folders
  rejected, `..` traversal rejected, long path works.
- Visual captures (light/dark, default/min size): alignment, >= 8 px gutters,
  text hierarchy, virtual tree scroll with 4k rows, no stale hit rects.

## 11. Risks and mitigations

- **Winapp2.ini is a footgun surface** (cookies, session data, Winapp3,
  config/preferences entries): classifier overrides, Session Guard, external
  rules off by default, Winapp3 gated, preview before clean, path validation.
- **Accidental over-deletion from wildcards or env expansion bugs**: single
  expansion/wildcard module, validation at plan build and pre-execution, sandbox
  trap tests, no traversal of reparse points, no root/known-folder targets.
- **Locked files / running browsers**: skip and report, never kill processes;
  browser session/privacy rules skipped with a message when the browser process
  is running (LevelDB/SQLite corruption risk).
- **Registry damage**: explicit keys only, `.reg` backup before delete, HKLM
  needs administrator and is skipped otherwise, no default registry rules.
- **Uninstaller deletes user data**: leftovers only from the trace snapshot or
  narrow name/publisher heuristics outside known folders; never system
  components; always previewed with checkboxes; files to Recycle Bin by
  default.
- **Startup manager damage**: disable writes only StartupApproved (reversible),
  delete requires confirmation and `.reg` backup; HKLM/common items need admin
  and are flagged.
- **Task Scheduler differences across machines**: COM helper tested on clean
  Windows 10/11 users; failures surface in the UI with the actual error code
  and never leave a half-created task (delete on failure).
- **Antivirus/SmartScreen false positives**: no obfuscation, no process
  killing, optional code signing later, open source repo.

## 12. Decisions (resolved 2026-12-24)

1. Name: `LightCleaner` (`LightSuite/LightCleaner`).
2. Scope v1: Clean + Schedule + Startup manager + Uninstaller/leftovers +
   Exclusions + Settings.
3. Registry cleaning: included, opt-in rules only, `.reg` backup before delete.
4. Winapp2.ini: bundled/injected now into the repo and embedded in the exe;
   maintained by us and re-checked periodically with a script; no on-demand
   download in the app. Winapp3.ini: manual file import only, gated.
5. Session Guard: default ON, confirmation to check a session rule, schedules
   never include session rules.
6. Recycle Bin: default for `privacy`/`aggressive` file rules; caches permanent.
7. Admin/system rules: skipped unless the app was launched elevated; flagged in
   the UI.
8. Scheduling backend: per-user Task Scheduler task as single source of truth.
9. External rule selection: all unchecked on load; user's selection remembered
   by section name across reloads.
10. Built-in defaults: all built-in `safe` rules checked; nothing else.
11. UI language: English only.
12. First extra tools: Startup manager and Uninstaller/leftovers shipped in v1.
13. UX (2026-12-24): Clean page has **Standard** and **Expert** modes.
    Standard (default) lists every detected app (curated + Winapp2-detected)
    with levels `Off / 1 Minimal / 2 Standard / 3 Full`, a global `All apps`
    level bar (one click applies a level to everything), plus an `Options`
    window per app with its individual rules; Expert exposes the full rule
    tree (including every Winapp2.ini entry). Repo:
    `https://github.com/LightSuite/LightCleaner`.
14. Public-repo hygiene: nothing machine-specific is committed - no personal
    paths, user names, installed-app lists, config/log/test output or
    unsanitized screenshots. Runtime paths come only from env vars/shell known
    folders; tests use temp sandboxes; `docs/screenshots/` holds the generated
    app icon plus sanitized captures produced from a fresh default profile
    (`main.png`, `collage.png`).
15. Credits (2026-12-24): project created by Daniel Khadour; repository
    `https://github.com/LightSuite/LightCleaner`. Attribution appears in the
    README, LICENSE and Settings > About card.
16. Theme fidelity (2026-12-24): accent colors come straight from Windows
    (`DWM\AccentColor` / `AccentPalette` entries 3 light, 1 dark), `on_accent`
    is contrast-derived, and `Theme::icon_accent` feeds the app icon so the
    taskbar/tray/sidebar/titlebar icons match the real system accent live on
    `ImmersiveColorSet` changes. Sidebar wordmark has extra air above the
    `TOOLKIT` label and nav rows.
17. Cleaning accuracy and responsiveness (2026-12-24): cross-rule dedupe by
    lowercased path (first owning rule keeps the item) in UI clean, headless
    auto-clean and UI effective totals, so overlapping builtin/Winapp2 rules
    are never cleaned or counted twice. Rebuildable-named external rules
    (Caches, Logs, Telemetry, crash reports, ...) without fingerprints or
    Warning= are classified Safe (level 1 Minimal, permanent delete instead of
    Recycle Bin). Selection changes debounce (650 ms) into one visible Analyze
    run instead of silent per-rule scans; clean progress shows live item counts
    and repaints while busy.
18. v1.0.0 readiness gate (2026-12-24, all verified with sandbox data only,
    user config backed up and restored by exact hash):
    - interactive Clean (two overlapping rules, one Safe + one Privacy):
      3 files cleaned once, 12 B, second rule not double-reported, keep file
      intact, CSV log + "Open log/Dismiss" footer summary;
    - real Task Scheduler trigger while the app was closed: task created in
      the UI, fired at the scheduled minute, headless clean ran (3 files,
      12 B, CSV written, LastTaskResult=0);
    - full Uninstaller flow with a fake HKCU Uninstall entry: vendor cmd
      uninstaller removed app.dat, leftover scan preselected the remaining
      folder + uninstall registry key, "Remove selected" removed both
      (folder recycled, key exported as leftover-<id>.reg backup), program
      list refreshed;
    - dark theme visual pass (Standard, Expert, Settings) plus light theme;
    - CI green on GitHub Actions (windows-latest, MSYS2 UCRT64).
    Released as v1.0.0 and repository made public.
19. Installer and shortcuts (2026-12-24, v1.1.0): `LightCleanerSetup.exe`
    embeds `LightCleaner.exe` (RCDATA 501), has its own themed install /
    uninstall UI (`src/setup/setup.cpp`, shares theme/text/gfx/widgets/icon),
    self-elevates via `ShellExecuteExW runas` on Install/Uninstall (carrying
    checkbox choices), installs to `%ProgramFiles%\LightCleaner`, copies itself
    as `Uninstall.exe`, writes the HKLM Uninstall entry (DisplayName,
    DisplayVersion, Publisher Daniel Khadour, DisplayIcon, InstallLocation,
    UninstallString/QuietUninstallString, EstimatedSize, InstallDate,
    URLInfoAbout, NoModify/NoRepair), creates Desktop + Start Menu shortcuts
    and optionally launches the app at normal integrity via explorer.exe.
    Uninstall copies itself to `%TEMP%\LightCleanerUninstall.exe`, closes a
    running app (`WM_APP_QUIT`), deletes shortcuts, HKCU Run autostart entry,
    HKLM uninstall key, install dir and (optionally) `%APPDATA%\LightCleaner`,
    then self-deletes. Hidden QA flags: `--unattended`, `--dir <path>`,
    `--no-system`, `--no-shortcuts`, `--no-desktop`, `--no-startmenu`,
    `--no-launch`, `--remove-data`.
    App shortcuts (`platform/shell_integration.*`): first interactive launch
    offers Create shortcuts / Not now once (`shortcuts_prompted` persisted;
    Enter creates, Esc cancels via `dialog_message` `primary_button`); existing
    Desktop+Start Menu shortcuts are refreshed silently without prompting
    (update case); Settings > Application has a third row to create/remove
    them. Release-local packages `LightCleaner-v<ver>-win64-setup.exe` +
    `.sha256` next to the portable zip.

## 13. Pending checklist (active)

- [x] Resolve open questions with the user.
- [x] Phase 0 skeleton + spikes.
- [x] Phase 1 core engine with tests.
- [x] Phase 2 platform layer with sandbox tests.
- [x] Phase 3 clean UI + visual gate.
- [x] Phase 4 schedule/startup/uninstaller UI + headless flow.
- [x] Phase 5 docs, perf, audits (glm-5.3-flash + qwen3.8-flash), release.
- [x] Final verification and delivery (app running on latest build).
- [ ] Initial commit and push to https://github.com/LightSuite/LightCleaner
      (not done; requires explicit request).
- [ ] Optional before public release: code signing, sanitized README
      screenshots, real scheduled run in normal daily use, 24h soak.

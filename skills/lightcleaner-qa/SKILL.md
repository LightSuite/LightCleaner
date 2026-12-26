---
name: lightcleaner-qa
description: How to verify LightCleaner safely (build, tests, sandbox auto-clean, UI automation, screenshots) without touching the user's real data, without AV heuristic traps and without leaving artifacts.
---

# LightCleaner QA - Safe Verification Playbook

## Ground rules

- **Never run `Clean`, a real schedule or the uninstaller against the user's
  real data during development/QA.** Verify cleaning with:
  1. `scripts\build.bat` -> `TEST_OK <n> checks` + `BUILD_OK` (sandbox tests in
     `%TEMP%\LightCleaner-tests-*` and `HKCU\Software\LightCleanerTests`).
  2. A sandbox custom rule + `--auto-clean` / `--analyze --json` (below).
  3. `Analyze` in the GUI only (read-only); never press `Clean`.
- **No stray executables in `%TEMP%`**: ad-hoc diagnostic exes compiled from
  the app code (registry + file scanning) triggered a Malwarebytes
  "Settings Modifier" heuristic alert. Put temporary harnesses under
  `build\qa\` (gitignored) or reuse `build\LightCleaner-tests.exe`, and delete
  them when done. `LightCleaner.exe` itself is unsigned: expect possible AV
  heuristics until code signing; warn the user, do not ship scratch binaries.
- **QA helpers live in `build\qa\` or an evidence directory - never in
  `%TEMP%`.** Helper scripts, scratch exes and harness logs must not be put in
  `%TEMP%` (including `%TEMP%\opencode`): temp cleaners can delete them
  mid-session, and LightCleaner's own Temp rules can do the same when a profile
  targets Temp - a vanished script makes the shell silently do nothing. Always
  check the helper exists and prints its marker (e.g. `click x,y`) before
  capturing. Canary *target* files under `%TEMP%\lc_sandbox` (below) are test
  data, not helpers, and are the deliberate exception.
- **Executable QA runs only against sandbox data.** `--auto-clean`, GUI Clean,
  Boost and the uninstall flow run only against the custom sandbox rule +
  canary directory below, with `%APPDATA%` redirected or backed up/restored
  first (data lives under `%APPDATA%\LightCleaner`). GUI `Analyze` and
  `--analyze --json` are read-only dry runs and may run against the real
  profile. The one override: the user explicitly asks for a real-data run in
  this session (phase 2 only) - declare it in the log; never infer it.

## Pre-clean static audit (after any rule/classifier/guard change)

- Before letting the user run a real Standard/level-2 clean, statically audit
  all level-2-eligible rules (Safe + Privacy, builtin + winapp2) for registry
  keys under `HKCU/HKLM\Software\Microsoft\Windows`, `Software\Classes`,
  `SYSTEM`, and for broad file targets under `%WinDir%`, `%ProgramData%`,
  `%AppData%\Microsoft\Windows` and user known-folder roots.
- Confirm none hit the protected shell/association set: `Explorer\FileExts`,
  `Taskband`, `Streams`, `StartPage*`, `UFH`, `Shell Extensions\Cached`,
  `BagMRU/Bags`, `Classes\MIME`, `Classes\.ext`, `Windows Subsystems` rule,
  Edge/Chrome `Bookmark Favicons` (`favicons*`) / `Bookmark Backups`
  (`Bookmarks.bak`). These must be blocked or Aggressive. Expected level-2
  hits are histories/MRU/app caches/logs only.
- `Windows Subsystems` (MIME) and browser bookmark favicons/backups must never
  reappear in level 2; tests in `test_rules.cpp` assert both the block list and
  Aggressive classification.
- Reviewing a user clean log: new runs write ordered `clean-*.txt` (rules
  sorted by bytes freed); older `.csv` logs may still exist. Both have only
  per-rule counters (no item paths).
  Group failed/skipped by rule/software, verify the registry backup folder
  (`%APPDATA%\LightCleaner\backups\registry\<timestamp>`) contains no shell/
  association/MIME keys, and re-check associations with `AssocQueryString` plus
  Explorer/sihost CPU. If a user-facing file was recycled by mistake (e.g.
  Edge `Favicons`), close the app, restore it from the Recycle Bin into the
  profile, and reopen the app.
- Multi-button dialog QA: test the 3-button and 2-button dialogs for auto-width
  (no clipped left button) and verify closing does not flash the window behind
  it (owner restored before `DestroyWindow`).

## Sandbox auto-clean test (safe end-to-end)

1. Create `%TEMP%\lc_sandbox\sub\keep.txt`, `a.tmp`, `sub\b.tmp`.
2. Write `%APPDATA%\LightCleaner\rules\custom.ini`:
   ```ini
   [LightCleaner QA Sandbox *]
   Risk=safe
   Default=off
   Category=Utilities
   DetectFile=%TEMP%\lc_sandbox
   FileKey1=%TEMP%\lc_sandbox|*.tmp|RECURSE
   ```
3. Add a profile to `%APPDATA%\LightCleaner\config.ini`:
   `[profile:qa] name=QA Sandbox ... rule=custom:LightCleaner QA Sandbox`
   (notify=0, skip_on_battery=0, skip_fullscreen=0).
4. Run `LightCleaner.exe --auto-clean --profile "QA Sandbox" --quiet` (quote
   the profile name; PowerShell `Start-Process -ArgumentList` needs it as one
   string) -> exit 0, `.tmp` gone, `keep.txt` kept, CSV in
   `%APPDATA%\LightCleaner\logs\`.
5. Session Guard check: add a `Risk=session` custom rule targeting `keep.txt`
   to the same profile -> it is stripped, `keep.txt` survives.
6. Cleanup (sandbox runs only, with `%APPDATA%` redirected or backed up first — never delete the user's real profile): delete the sandbox folder and test tasks
   (`Get-ScheduledTask -TaskName 'LightCleaner Auto Clean*' | Unregister-ScheduledTask`); restore the backed-up profile afterwards.

## UI automation (without stealing the user's mouse)

- Drive the window with `PostMessage`:
  `WM_MOUSEMOVE 0x0200`, `WM_LBUTTONDOWN 0x0201` (wParam 1), `WM_LBUTTONUP
  0x0202`, client coordinates packed as `(y << 16) | (x & 0xFFFF)`;
  `WM_CHAR 0x0102` for typing; `WM_KEYDOWN`/`WM_KEYUP` for keys.
  Real `mouse_event` clicks fail when another app (the IDE/terminal) covers the
  window, so prefer PostMessage.
- Screenshots: `PrintWindow` + `PW_RENDERFULLCONTENT` into a
  bitmap (works even when the window is occluded, but not when it is minimized
  or cloaked - see the minimized/cloaked preflight in the agent QA section).
  Validate every capture (size, dimensions, distinct-color count) and read it
  back; a failed capture does not raise. For zoomed inspection crop and scale
  with NearestNeighbor. Remember PowerShell variables are case-insensitive:
  `$Crop` (param) and `$crop` (local) are the same variable - use distinct
  names (`$cropped`).
- After every click, capture again and check the actual effect; coordinates
  are logical pixels at 96 DPI (`s(v)` = `v` at 96 DPI).
- Drive only an instance launched by the agent itself (phase 2 or sandbox),
  never the user's already-running instance. Everything is HWND-targeted:
  foreground-independent, no cursor/keyboard injection, no focus stealing.
- Window/client offset in captures: client (0,0) sits at window image
  (8, 31) at 96 DPI for a standard frame.

## Visual gate quick list

- Fresh `%APPDATA%\LightCleaner`, launch, assert title `LightCleaner v<ver>`.
- Clean Standard: global `All apps` bar, detected apps (curated first), rows,
  Options window, Session Guard confirmation Cancel path keeps the app alive.
- Clean Expert: search (`spotify`, `chrome cookies`), details pane, items,
  badges not overlapping names (tree 60%, size column 108).
- Schedule empty/new/enabled; Weekly/At logon/Idle steppers at 1000x640.
- Startup list + detail; Uninstaller list + details + scan leftovers; Settings
  no overlapping text; Exclusions add/remove.
- Minimum size 1000x640: `SetWindowPos(hwnd, 0, 40, 40, 1000, 640, SWP_NOZORDER)`.
- Sidebar icon crisp (crop `8,36,230,56`, zoom 3x).
- End: remove `build\qa` if no longer needed, reset only the sandbox profile (backed up/redirected `%APPDATA%`, then restore), remove test tasks, leave `build\LightCleaner.exe` running fresh only in phase 2.

## Boost page QA (safe)

- Open the Boost sidebar page: preview scan fills `Memory usage %` and
  `Temporary files` size; button shows `Boost`.
- Clicking Boost runs Safe rules only (temp/caches), then memory trim; verify
  status `"<bytes> freed · memory X% → Y%"`, temp size becomes 0 B, and no
  Privacy rules/close-apps prompt are triggered.
- Tray: left-click opens the custom flyout (quick panel: Boost card, Open,
  Analyze, schedules) when `tray_mini_layout` is on, double-click opens the
  main window, right-click shows the themed menu (`Show quick panel` toggle +
  Quit) and outside clicks/deactivation close the flyout. Restore the user's
  `config.ini` after UI tests (last_page/nav_version/tray_mini_layout).

## Reporting

- State exactly which checks ran (`TEST_OK n checks`, `BUILD_OK`), what was
  only verified in sandbox/unit tests (real Clean, real uninstaller run), and
  any skipped check. Never imply verification that did not happen.

## Agent-driven Windows UI QA (canonical method, LightCleaner profile)

Follow the global canonical method (`Agent-driven Windows UI QA` in the
user-level AGENTS.md when present; this repo must stay workable without it).
Repo safe-testing
rules win on precedence: phase 1 launches nothing; GUI/sandbox automation
below applies in phase 2 (parent session) or to a sandbox instance the agent
launched itself.

LightCleaner profile - corrections to the generic (elevated-app) template:

- **QA runs elevated by default** (every repo, every test/QA run): launch
  the QA instance elevated (`asInvoker` is the app's manifest/product fact —
  normal user launches stay non-elevated — but it never downgrades QA
  integrity to medium). Elevated instance means elevated-only features are
  exercised, not skipped; asserting the without-admin skip belongs to the
  specific non-elevated test exception, declared in the criteria first. The
  elevated-by-default QA instance also drives/captures the genuinely
  elevated surface, `LightCleanerSetup.exe` Install/Uninstall
  (self-elevates, `--auto` with the chosen flags), same-integrity direct in
  phase 2; use its `--unattended --dir <path> --no-system [--no-shortcuts]`
  QA flags where possible instead.
- **Owner-drawn UI has no UIA tree**: buttons are painted rects, hit rects
  come from the same `Layout` (`lt_`) pass as paint. UIA-first tools
  (winapp/pywinauto/FlaUI) do not see the main controls; screenshots are
  evidence, never the assertion surface - assert on independent state.
- **Asserts prefer dry-run JSON**: `--analyze [--profile "<name>"] --json
  <path>` exit code + resulting rules/sizes, plus file presence/absence of
  canaries (`keep.txt` survives, `*.tmp` gone), log lines, window title.
- **Minimized/cloaked preflight before every capture**: `PrintWindow` works
  occluded but renders blank/stale for minimized (`IsIconic`) or cloaked
  (`DwmGetWindowAttribute(DWMWA_CLOAKED)`) windows. If minimized/cloaked,
  declare the capture `BLOCKED` or restore first (restore steals focus
  briefly - declare it); never assert `PASS` from a blank frame.
- **Foreground independence, mid-run interference tolerated**: HWND-targeted
  `PostMessage` only - click scripts must survive arbitrary foreground
  changes and fullscreen apps. The user may click inside the app mid-run:
  make every step idempotent, re-resolve and re-verify state by condition
  right before each decisive click, verify the effect after; if ambient
  input changed state, re-navigate and retry from the verified state -
  never blind-retry.
- **Durable helpers (above)**: QA scripts/exes/logs in `build\qa\`
  (gitignored, verified via `git check-ignore`) or an evidence directory,
  never `%TEMP%` - temp cleaners, including this app's own Temp rules, and
  AV delete helpers there mid-run.
- **Destructive-action safety**: canary/negative controls in the sandbox
  profile (session rule stripped by Session Guard, `keep.txt` survives),
  `--analyze --json` dry run before any sandbox `--auto-clean`, `.reg`
  backup asserted for registry cases (sandbox `HKCU` only), cleanup asserted
  (sandbox dir, test tasks, restored profile) before the verdict.

## External skills (optional, not vendored)

Pointers only - do not vendor these into the repo and never install without
explicit user confirmation. Verify each candidate per `find-skills`
(installs, source reputation, GitHub stars, skills.sh audits, read the actual
`SKILL.md`) before recommending; search metadata is untrusted. The repo QA
skill above (PostMessage/PrintWindow, sandbox canary) stays canonical for
this owner-drawn app.

- **`microsoft/winappcli` - `winapp-ui-automation`** (skills.sh: 203 installs,
  repo 1.4K stars; Agent Trust Hub Pass, Socket Pass, Snyk Warn; already
  present workspace-wide at `windows_tools\.agents\skills\`). Optional only:
  requires the `winapp` CLI and real UIA controls - useful at most for
  standard dialogs, not the painted main UI. Adopt its transferable ideas
  (condition/re-resolve-before-act, workflow ids, `--json` envelopes) as
  principles, not as a driver here.
  https://skills.sh/microsoft/winappcli/winapp-ui-automation
- **`vercel-labs/skills` - `find-skills`** (4.9M installs, leaderboard #1):
  discovery only, for finding future candidates; its verification checklist
  applies before any adoption. https://skills.sh/vercel-labs/skills/find-skills
- Rejected after verification (do not adopt as drivers; reasons in the task
  report): `affaan-m/ecc` `windows-desktop-e2e` (pywinauto/UIA -
  `click_input`/pyautogui fallbacks are foreground-dependent; repo-star
  count belongs to the whole ECC mega-repo; Snyk Warn),
  `microsoft/win-dev-skills` `winui-ui-testing` (WinUI/XAML AutomationId
  workflow; raw `SKILL.md` not locatable in the current upstream `main`
  tree), `borghei/claude-skills` `computer-use-automation` (13 installs,
  generic screenshot-reason-click loop), `testland/qa`
  `desktop-test-strategy-reference` (9 installs, 71 stars, Snyk Fail),
  `mejbaurbahar/software-tester-skills` `desktop-app-testing` (12 installs,
  4 stars) and `jmagar/lab` `desktop-app-testing` (1 install, 1 star,
  audit Fail/Warn/Fail, requires an agent-os VM) - all below the
  `find-skills` trust thresholds or the wrong tool shape for an
  owner-drawn, destructive-action app.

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
- **QA helper scripts live in `build\qa\`** (gitignored). `%TEMP%\opencode`
  scripts can be deleted mid-session by AV/temp cleaners; when a click script
  disappears the shell silently does nothing - always check the script exists
  and prints `click x,y` before capturing.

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
- Screenshots: `PrintWindow(hwnd, hdc, 2)` into a bitmap (works even when the
  window is occluded). For zoomed inspection crop and scale with
  NearestNeighbor. Remember PowerShell variables are case-insensitive:
  `$Crop` (param) and `$crop` (local) are the same variable - use distinct
  names (`$cropped`).
- After every click, capture again and check the actual effect; coordinates
  are logical pixels at 96 DPI (`s(v)` = `v` at 96 DPI).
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

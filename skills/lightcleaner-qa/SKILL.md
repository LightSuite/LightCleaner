---
name: lightcleaner-qa
description: How to verify LightCleaner safely (build, tests, sandbox auto-clean, UI automation, screenshots) without touching the user's real data, without AV heuristic traps and without leaving artifacts.
---

# LightCleaner QA - Safe Verification Playbook

Method contract (canonical, do not copy): `windows_tools\AGENTS.md`
§ Agent-driven Windows UI QA — criteria first, biting negative controls,
wait-by-condition never sleep, `PrintWindow` capture validated, assertions
on independent state, cleanup as an assertion, elevated harness, HWND-only
input. This skill adds only LightCleaner cases. Repo Safe testing wins on
precedence: phase 1 launches nothing; GUI/sandbox automation runs in
phase 2 (parent) or on an agent-launched sandbox instance only.

Lean QA default per edit: one build/test pass and, for a UI change, inspect only the changed surface (at most 1-2 captures); rely on existing regression assertions; full matrices, pixel sweeps and coverage audits are pre-release only. Never weaken or delete a test to pass.

## Ground rules (repo-specific)

- **Never run Clean, a real schedule or the uninstaller against real user
  data in dev/QA.** Verify via build+tests (`%TEMP%\LightCleaner-tests-*`,
  `HKCU\Software\LightCleanerTests`), sandbox `--auto-clean`/
  `--analyze --json` below, and GUI `Analyze` (read-only) only. The one
  override is an explicit user request in this session (phase 2) — declare
  it in the log; never infer it. Executable flows (Clean, Boost, GUI
  uninstall flow) run only on the sandbox rule + `%APPDATA%` redirected
  or backed up/restored first. QA runs elevated by default (app manifest
  is `asInvoker`; that never downgrades QA integrity — a non-elevated
  assertion belongs to a declared exception in the criteria). The
  elevated harness drives `LightCleanerSetup.exe` the same way; prefer
  its `--unattended --dir <path> --no-system [--no-shortcuts]` flags.
- **Helpers live in `build\qa\` (gitignored — confirm with
  `git check-ignore`) or an evidence dir — never
  `%TEMP%`** (incl. `%TEMP%\opencode`): temp cleaners, this app's own Temp
  rules and AV tools delete helpers there mid-run (a vanished script makes
  the shell silently do nothing — always check the helper exists and
  prints its marker, e.g. `click x,y`, before capturing). Canary target
  files under `%TEMP%\lc_sandbox` are test data, the deliberate exception.
  Ad-hoc diagnostic exes in `%TEMP%` also triggered a Malwarebytes
  "Settings Modifier" alert; put harnesses in `build\qa\` or reuse
  `build\LightCleaner-tests.exe`, delete when done. The app exe is
  unsigned: expect AV heuristics until code signing.
- **Cleanup deletes only exact QA artifacts** (specific filenames/
  timestamps), never by "modified in last N minutes" — that deletes the
  user's real clean logs. Restore `%APPDATA%` profile and `config.ini`
  values (`last_page`/`nav_version`/`tray_mini_layout`) after UI tests.

## Pre-clean static audit (after any rule/classifier/guard change)

Before any real Standard/level-2 clean, audit all level-2-eligible rules
(Safe+Privacy, builtin+winapp2) for registry keys under
`HKCU/HKLM\Software\Microsoft\Windows`, `Software\Classes`, `SYSTEM`, and
broad file targets under `%WinDir%`, `%ProgramData%`,
`%AppData%\Microsoft\Windows` and known-folder roots. None may hit the
protected set: `Explorer\FileExts`, `Taskband`, `Streams`, `StartPage*`,
`UFH`, `Shell Extensions\Cached`, `BagMRU/Bags`, `Classes\MIME`,
`Classes\.ext`, `Windows Subsystems` rule, browser `Bookmark Favicons`
(`favicons*`) / `Bookmark Backups` (`Bookmarks.bak`) — blocked or
Aggressive (asserted in `test_rules.cpp`). Expected level-2 hits:
histories/MRU/app caches/logs only. Reviewing a user log: new runs are
ordered `clean-*.txt` (legacy `.csv` may exist); per-rule counters only.
Group failed/skipped by rule, verify the `.reg` backup folder has no
shell/association/MIME keys, re-check associations (`AssocQueryString`)
and Explorer/sihost CPU. A wrongly recycled user file: close the app,
restore from Recycle Bin into the profile, reopen. Multi-button dialogs:
auto-width (no clipped left button), no flash behind (owner restored
before `DestroyWindow`).

## Sandbox auto-clean test (safe end-to-end)

1. Create `%TEMP%\lc_sandbox\sub\keep.txt`, `a.tmp`, `sub\b.tmp`.
2. `%APPDATA%\LightCleaner\rules\custom.ini`:
   `[LightCleaner QA Sandbox *]`, `Risk=safe`, `Default=off`,
   `Category=Utilities`, `DetectFile=%TEMP%\lc_sandbox`,
   `FileKey1=%TEMP%\lc_sandbox|*.tmp|RECURSE`.
3. Profile in `config.ini`: `[profile:qa]`, `name=QA Sandbox`,
   `rule=custom:LightCleaner QA Sandbox` (notify/skip flags 0).
4. Run `--auto-clean --profile "QA Sandbox" --quiet` (quote the name;
   one string via `Start-Process -ArgumentList`) → exit 0, `*.tmp` gone,
   `keep.txt` kept, ordered TXT log in `logs\`. `--analyze --json` first.
5. Session Guard negative control: add a `Risk=session` rule targeting
   `keep.txt` to the profile → stripped, `keep.txt` survives.
6. Assert cleanup: sandbox dir and test tasks
   (`Get-ScheduledTask -TaskName 'LightCleaner Auto Clean*' |
   Unregister-ScheduledTask`) gone, backed-up profile restored.

## UI automation (owner-drawn specifics)

- No UIA tree: controls are painted rects from the same `Layout` pass;
  UIA-first tools cannot drive them. Drive by `PostMessage` to the HWND:
  `WM_MOUSEMOVE 0x0200`, `WM_LBUTTONDOWN 0x0201` (wParam 1),
  `WM_LBUTTONUP 0x0202`, coords `(y<<16)|(x&0xFFFF)`; `WM_CHAR 0x0102`
  typing, `WM_KEYDOWN/UP` keys. Real `mouse_event` fails under occlusion.
- `PrintWindow`+`PW_RENDERFULLCONTENT` works occluded, not minimized/
  cloaked: preflight `IsIconic`/`DwmGetWindowAttribute(DWMWA_CLOAKED)` —
  else `BLOCKED` or restore (declare it); never PASS a blank frame.
  Validate every capture (size, dimensions, distinct colors), read it
  back. Zoom crops with NearestNeighbor; PowerShell vars are
  case-insensitive (`$Crop`/`$crop` collide — use distinct names).
  Client (0,0) sits at window-image (8,31) at 96 DPI; coords are logical
  px at 96 DPI (`s(v)`). After every click, capture and verify effect.
- Agent-launched instance only (phase 2/sandbox), never the user's
  running one. Steps idempotent: re-resolve/re-verify by condition before
  each decisive click; ambient input → re-navigate from verified state,
  never blind-retry. Asserts prefer `--analyze --json` (exit + sizes),
  canary presence/absence, log lines, window title; `.reg` backup asserted
  for registry cases (sandbox `HKCU` only).

## Visual gate quick list

Fresh `%APPDATA%\LightCleaner`, assert title `LightCleaner v<ver>` ·
Clean Standard (bar, curated-first apps, Options, Session Guard Cancel
keeps app alive) · Expert (search `spotify`/`chrome cookies`, details,
items, badges; tree 60%, size column 108) · Schedule empty/new/enabled +
steppers at 1000x640 (`SetWindowPos(hwnd,0,40,40,1000,640,SWP_NOZORDER)`)
· Startup list+detail · Uninstaller list/details/leftovers · Exclusions
add/remove · Settings no overlap · sidebar icon crop (8,36,230,56) 3x ·
Boost: preview fills memory %/temp size, Safe-only clean + trim, status
`<bytes> freed · memory X% → Y%`, no Privacy/close-apps prompt; tray
flyout/menus per UI skill. End: helpers/tasks/captures removed, sandbox
profile reset+restored, app left running only in phase 2.

## External skills (optional, not vendored)

Pointers only: never install or vendor an external skill without explicit
user confirmation. Verify each candidate first (installs, source
reputation, GitHub stars, skills.sh audits, and read the actual
`SKILL.md`); search metadata is untrusted and never sufficient evidence.

## Reporting

State exactly which checks ran (`TEST_OK n checks`, `BUILD_OK`), what was
sandbox/unit-only (real Clean, real uninstaller), and any skipped check.
Never imply verification that did not happen.

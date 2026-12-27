---
name: lightcleaner-ui
description: Mandatory UI rules and visual verification gate for LightCleaner. Load before any layout, paint, input, dialog, theme or page change.
---

# LightCleaner UI - Hard Rules and Verification Gate

Any UI change is incomplete until the gate below passes. General QA
method (criteria, elevated harness, evidence): canonical contract in
`windows_tools\AGENTS.md` § Agent-driven Windows UI QA — this skill adds
only the LightCleaner specifics.

## Hard rules

- Paint only into the off-screen `Canvas` DIB, published in one
  `Canvas::end` BitBlt; never paint direct to the window DC.
- All rects come from the single `relayout()` pass (`Layout lt_`); paint
  and input use the same rects (`lt_`, `std_row_rect`, `expert_row_rect`,
  `expert_check_rect`). Call `relayout()` after any page/mode/size/DPI/
  scroll/option change and invalidate the full client. `WM_SIZE`/
  `WM_DPICHANGED` relayout + invalidate + synchronous repaint
  (`UpdateWindow` when visible); window class keeps `CS_HREDRAW|CS_VREDRAW`.
- Lists virtualized: paint only fully visible rows (partial rows skipped
  so card padding never shows stray content); scrollbars via the shared
  `draw_scrollbar` helpers. Hit tests mirror paint visibility — rows
  skipped as partial are ignored by clicks (Standard, Expert, details
  items, Exclusions remove, Startup, Uninstaller, leftovers, Options).
- Never draw text without clipping to its rect (`DT_END_ELLIPSIS` /
  `ellipsize_middle`); wrapped text never overlaps the next control.
- Colors only via `Theme`/`style_*` helpers; no hardcoded light/dark
  colors in views. Theme follows system light/dark + accent (no switch):
  light accent = DWM `AccentColor` (palette 3), dark = palette entry 1,
  `on_accent` by luminance (> 0.55 near-black, else white);
  `Theme::icon_accent` carries the exact DWM value for icons.
  `WM_SETTINGCHANGE`/`ImmersiveColorSet` reloads theme + icons live.
- Text hierarchy distinct: page title, subtitle (small secondary),
  section/column headers (uppercase), body/values, hints (small
  secondary), status (small semibold accent, bad for errors). Accent =
  primary/active; amber = privacy/warnings; red = session/aggressive/
  errors; green = good.
- **Icons at exact pixel size**: never stretch a smaller system icon to
  the sidebar draw size in the Measures table. Dedicated `icon_sidebar_`
  via `create_themed_app_icon` at that size, recreated on theme/DPI
  change, destroyed in `on_destroy`, drawn direct with `DrawIconEx`.
- Sidebar rhythm per the Measures table rows (wordmark/title/TOOLKIT
  bands and nav pitch/start).

## Dialogs and popups

- Never `MessageBoxW`; use `dialog_message`/`dialog_prompt` (themed,
  borderless, button widths auto-sized to labels, Esc/Enter = rightmost/
  cancel button). Button widths fit all buttons: `compute_size` takes
  `max(base, measure_buttons_width(st))`, kept in sync with
  `place_buttons` (3-button aggressive dialog must never clip left button).
- No popup flash: create hidden, disable owner, center+show, focus; on
  close re-enable owner and restore foreground BEFORE `DestroyWindow`;
  `WM_CLOSE` restores owner itself (Alt+F4). `WM_DESTROY` sets
  `done = true`; nested modal loops propagate `WM_QUIT`; only re-enable
  the owner if it was enabled at open. Modal loops never `PostQuitMessage`.
- Per-app Options is a themed modal window; main window disabled while open.
- Close-apps prompt: 2 buttons (`Close apps and clean` primary / `Cancel`,
  danger = -1), one bullet per app (`label (exe)`), manual `start_clean()`
  only, never schedules, apps closed not reopened.
- Tray: left click opens the custom flyout when `tray_mini_layout` on
  (default; off = nothing), double click opens main window, right click =
  `show_themed_menu` ("Show quick panel" toggle + Quit). Never Quit in the
  flyout. Flyout closes on any outside button-up, deactivation, capture
  loss, Esc, `WM_CLOSE`; guard double-open, arm dismiss only after
  show/focus; `tray_layout` is the single paint+hit source.

## Pages

- Sidebar order: Clean, Boost (lightning), Schedule, Startup, Uninstaller,
  Exclusions, Settings. Boost card: title + subtitle, two metric columns
  with accent bars (memory %, temporary files), status line, full-width
  accent Boost button; `lt_.boost_card`/`lt_.boost_btn` single layout source.
- Standard: global `All apps` bar (Off/1 Minimal/2 Standard/3 Full) above
  apps; rows: name, description, size, level pills, `Options`; Level 3/
  global Full ask Session Guard; `Custom` badge for non-matching subsets.
  `global_std_level()` compares exact enabled sets (session-only apps at
  level 2 must not spoof "mixed").
- Expert: same Levels bar above tree + details; tree starts with an
  `ALL RULES` row (no chevron) toggling Standard-eligible rules only;
  category/group chevron + tri-state + `on/total` from selectable rules
  only (second click clears all, incl. manually enabled aggressive);
  details: title, badges, metadata, TARGETS, items preview, View items/
  Exclude. Batch toggles never show aggressive/session dialogs.
- Settings is a card stack (`PRIVACY & SAFETY`, `CLEANING RULES`,
  `APPLICATION`, `RULE DATABASE`, `ABOUT`): rows have a checkbox sized
  per the Measures table, bold title, small description, hairline
  dividers; partially visible
  cards draw clipped background only; click anywhere on a row toggles.
  `suppress_alerts` lives under Privacy & Safety (skips rule/level
  confirmations, never close-apps prompt or schedule Session Guard).
- Minimum-width adaptations: Schedule steppers placed from `px` per the
  Measures table stepper row, labels from each stepper's own rect;
  conditions wrap to two rows per the table wrap row; `relayout()` on
  frequency/profile change. Editor layouts must work at window minimum.
- Setup window (`LightCleaner.Setup`): info line (install/update),
  location box, 3 checkboxes, status line, Cancel + accent
  Install/Update; Done = installed + Finish. Uninstaller: one
  remove-data checkbox, Cancel + danger Uninstall. First-run shortcut
  prompt: `Create shortcuts` primary/Enter (0), `Not now` cancel/Esc (-1).

## Measures (single table — the only place these numbers live)

| Measure | Value |
|---|---|
| Window min / default (logical) | 1000x640 / 1180x760 |
| Spacing scale via `s()` | 4/8/12/16 px; >= 8 px between controls |
| Scrollbar gutter | 8-14 px |
| Card padding | 12-20 px |
| Sidebar nav pitch / start | 40 px / `s(84)` |
| Sidebar wordmark/title/TOOLKIT bands | icon `s(20),s(18)`; title `s(15)..s(45)`; TOOLKIT `s(58)..s(72)` |
| Sidebar icon draw size | 24 px (`create_themed_app_icon(theme_, s(24))`, `DrawIconEx` at `s(24)`) |
| Standard row height | 58 px |
| Standard right gutter (scrollbar clearance) | 24 px (`std_list.right - s(24)`) |
| Row text padding (Standard) | 14 px |
| Tray flyout width | 324 logical px, 8 px work-area margin |
| Setup client | 560x396 |
| Schedule wrap threshold | editor < 560 logical px |
| Schedule stepper x (from `px`) | time 0/112, days 232, logon delay 0, idle 0 |
| Settings checkbox | 20 px |
| Sidebar icon QA crop | (8,36,230,56), zoom 3x |

## Visual gate (phase 2 runs it; phase 1 builds/tests only)

1. `scripts\build.bat` → `TEST_OK`, `BUILD_OK`. Phase 2 only: stop the
   old instance, relaunch `build\LightCleaner.exe`, verify title
   `LightCleaner v<version>`; phase 1 reports not verified live.
2. Capture by window (`PrintWindow`+`PW_RENDERFULLCONTENT`, helper in
   `build\qa\`, never `%TEMP%`); validate size/dimensions/color count,
   read back. Inspect: Clean Standard (bar, rows, Options, Session Guard
   Cancel keeps app alive), Expert (search `spotify`/`chrome cookies`,
   details, items, badges not overlapping names), Schedule (empty/new/
   enabled, steppers at min size), Startup (list + detail), Uninstaller
   (list, details, leftovers), Exclusions, Settings (no overlap), Boost
   (metrics fill, button states), tray flyout + right-click menu, setup
   and uninstaller UI (class `LightCleaner.Setup`).
3. At window minimum (Measures table): no clipped/overlapping controls,
   footer intact; sidebar icon crisp at the table QA crop.
4. Both themes when touching colors (light dev default; dark = shared
   `load_theme` palette).
5. Cleanup: remove temp captures/scripts and test tasks
   (`LightCleaner Auto Clean*`); reset only the sandbox profile
   (`%APPDATA%` redirected/backed up first — never the real profile).

## Windowless render gate (phase 1, tests-only exe)

- Build via `scripts\build.bat` (`build\LightCleaner-render.exe`), then run
  `build\LightCleaner-render.exe --render build\qa\renders [screen]`: paints
  the real UI code with fake in-memory state (no window, no scan/clean, no
  real scheduler/startup/uninstall/process enumeration), one child process
  per variant (light/dark × 96/144 DPI). The probe/blank checks fail loud
  when DirectWrite text renders nothing.
- Every visual change (layout, paint, theme, dialog, page) is reviewed from
  these PNGs before "done": open each affected screen/case in both themes
  (and both DPIs when sizes/fonts move) and report defects found; never
  claim a visual change done from code alone. Phase-1 renders do not replace
  the phase-2 live capture above (window, input, real data stay unchecked).
- PNG renders are lossless-compressed; pixel assertions are against decoded pixels.
- Flow harness (same tests-only exe, windowless): `build\LightCleaner-render.exe --flows build\qa\flows [flow]`
  drives real hit-tests/handlers with fake state (no window, no OS input):
  `clean-standard`, `clean-expert`, `boost`, `schedule`, `startup`,
  `uninstaller`, `exclusions`, `settings`, `nav-jump`, `dialogs`, `tray`,
  `setup-render`, `edges`; prints `FLOW_STEP <flow> NN <name> PASS|FAIL`,
  writes `flow-*.png` per step, exits nonzero on FAIL. Modal/HWND-only parts
  (dialog/tray/AppOptions loops, setup click-through) are listed under
  `FLOWS_NOT_COVERED` — report them as not covered, never as PASS.

## Never ship if

- A control overlaps/clips text at default or minimum size.
- A dialog/Options window exits the app when closed.
- A click target mismatches its painted rect after resize/DPI/mode/scroll.
- `session` rules appear checked by default, in a schedule, or unconfirmed.
- Tests fail, warnings ignored, temp artifacts remain, or the running exe
  is not the fresh build (phase 2).


## Coverage inventory

Every window/page/dialog/button/menu/shortcut listed from code with its status (probado / falla / no cubrible / pendiente) and code/harness reference: `docs\qa-coverage.md`. Keep it updated when a control or harness item is added; it is a reference map, not a per-iteration ritual.

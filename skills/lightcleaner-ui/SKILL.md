---
name: lightcleaner-ui
description: Mandatory UI rules and visual verification gate for LightCleaner. Load before any layout, paint, input, dialog, theme or page change.
---

# LightCleaner UI - Hard Rules and Verification Gate

Any UI change is incomplete until this gate passes.

## Hard Rules

### Layout and paint
- Everything is drawn into the off-screen `Canvas` DIB and published in one
  BitBlt (`Canvas::end`). Never paint direct to the window DC.
- All rects come from the single `relayout()` pass (`Layout lt_`); paint and
  input must use the same rects (`lt_`, row helpers `std_row_rect`,
  `expert_row_rect`, `expert_check_rect`). Call `relayout()` after any page,
  mode, size, DPI, scroll-affecting or option change and invalidate the full
  client.
- `WM_SIZE` / `WM_DPICHANGED` relayout, invalidate and repaint synchronously
  (`UpdateWindow` when visible). Window class keeps `CS_HREDRAW | CS_VREDRAW`.
  Minimum window 1000x640 logical; default 1180x760.
- Lists are virtualized (only fully visible rows painted; partial rows skipped
  so card padding never shows stray content). Scrollbars use the shared
  `draw_scrollbar` helpers with an 8-14 px gutter.
- Never draw text without clipping it to the target rect (`DT_END_ELLIPSIS` or
  `ellipsize_middle`); check wrapped text never overlaps the next control.

### Dialogs and popups
- Never use `MessageBoxW` for normal prompts. Use `dialog_message` /
  `dialog_prompt` (themed borderless windows, button widths auto-sized to the
  label, Esc/Enter = the rightmost/cancel button).
- **Dialog width fits all buttons**: `compute_size` takes
  `max(base, measure_buttons_width(st))`; a 3-button dialog such as
  `Include aggressive rules / Skip aggressive rules / Cancel` must never clip
  the left button. Keep `measure_buttons_width` in sync with `place_buttons`.
- **No popup flash**: create the dialog hidden, disable the owner, center+show
  it, then focus; on close re-enable the owner and return foreground BEFORE
  `DestroyWindow`. Same rule as the main window popup lifecycle. `WM_CLOSE`
  must restore the owner itself for Alt+F4 paths.
- **Close running apps prompt**: 2 buttons (`Close apps and clean` primary /
  `Cancel`, danger_button = -1); lists one bullet per running app
  (`label (exe)`); only shown from manual `start_clean()` when selected rules
  target a running app; never from schedules; apps are only closed, not
  reopened.
- The per-app Options window is a themed modal window (`app_options.cpp`); the
  main window is disabled while it is open and re-enabled on close.
- Tray menu uses `show_themed_menu` + `themed_menu_handle_message`.
- Modal loops must not call `PostQuitMessage` (it would terminate the main
  loop); they exit on their own `done` flag and `DestroyWindow`.

### Boost page (PC boost style)
- Sidebar order: Clean, Boost (lightning glyph), Schedule, Startup,
  Uninstaller, Exclusions, Settings (7 items, 40 px pitch).
- Boost card: `PC boost` title + `Free up resources to help your PC run faster.`
  subtitle; two metric columns with vertical accent bars (`NN% / Memory usage`
  and `size / Temporary files`); status line (`<bytes> freed · memory X% → Y%`
  after boost, or hint / `Scanning...`); full-width accent `Boost` button
  (`Boosting...` while cleaning). `lt_.boost_card` / `lt_.boost_btn` are the
  single layout source for paint and click. The tray flyout is a custom-drawn
  rounded flyout (`LightCleaner.TrayMenu`, 324 logical px wide) with header,
  a compact PC boost card (memory %, temporary files, Boost button), rows with
  Fluent glyphs (Open, Analyze now, optional schedule profiles) and hover
  states; never a classic Win32 popup menu. Tray clicks: single left click
  opens the flyout when `AppSettings::tray_mini_layout` is true (default; when
  off left click does nothing), double click opens the main window, right click
  uses `show_themed_menu` with checked "Show quick panel" toggle and Quit
  (never put Quit in the flyout).
  Position it bottom-right of the monitor work area (8 px margin, clamped),
  and make it close reliably on outside click (any mouse button-up),
  deactivation, capture loss, Esc and WM_CLOSE; guard against double-open and
  arm dismiss handlers only after showing/focusing so creation cannot dismiss
  it.

### Standard / Expert Clean page
- Standard mode: global `All apps` bar (Off / 1 Minimal / 2 Standard / 3 Full)
  above the app list; rows are 58 px with name, description, size column,
  level pills and `Options`. Level 3 and global Full ask Session Guard
  confirmation; `Custom` badge for subsets that match no level.
- Expert mode: the same global level bar (`Levels` + Off / 1 Minimal /
  2 Standard / 3 Full) sits above the tree and details cards so users can
  choose a level or fine-tune individual rules; tree header columns `Rule` and
  `Size · items`; category and group rows have chevron + tri-state checkbox +
  `on / total` counts computed from `expert_key_rules_` (independent of
  expansion); rule rows show risk badges right-aligned before the size column;
  details pane shows title, badges, metadata, description/warning, TARGETS,
  items preview and View items / Exclude buttons.

### Text, spacing, colors
- 4/8/12/16 logical px spacing through `s()`; >= 8 px between controls; card
  padding 12-20 px.
- Text hierarchy distinct: page title (title font), subtitle (small secondary),
  section/column headers (uppercase column/section font), body/values, hints
  (small secondary), status/feedback (small semibold accent or bad for errors).
- Colors only via `Theme` / `style_*` helpers. Accent = primary actions and
  active pills; amber = privacy/warnings; red = session/aggressive/errors;
  green = good status. No hardcoded light/dark colors in views.

## Lessons from UI audits (hard rules)

- **Icons are drawn at exact pixel size**: never stretch a 16 px system icon
  to 24 px (blurry/pixelated wordmark icon). Keep a dedicated `icon_sidebar_`
  created with `create_themed_app_icon(theme_, s(24))`, recreate it in
  `update_icons()` on theme/DPI change, destroy it in `on_destroy`, and draw
  it directly with `DrawIconEx(..., s(24), s(24), ...)`.
- **Modal dialogs**: `WM_DESTROY` must set `done = true` (Alt+F4 / external
  close cannot leave `GetMessage` waiting with the owner disabled). Nested
  modal loops must propagate `WM_QUIT` (`PostQuitMessage(msg.wParam)`) instead
  of swallowing it. Only re-enable the owner if it was enabled when the dialog
  opened (a confirmation opened from the Options window must not re-enable the
  main window behind it). Button widths auto-size to their labels.
- **Hit tests mirror paint visibility**: rows that paint skips because they are
  partially visible must also be ignored by click handlers (Standard rows,
  Expert tree, details items, exclusions remove button, Startup, Uninstaller,
  leftover list, Options window). The Remove link rect in Exclusions uses the
  exact same offsets in paint and click.
- **Editor layouts adapt to the minimum width (1000x640)**:
  - Schedule: frequency-dependent steppers are placed from `px`
    (time at 0/112, days at 232, logon delay at 0, idle at 0); labels are drawn
    from each stepper's own rect, never from another rect that may be zero.
  - Schedule conditions wrap to two rows when the editor is narrower than
    560 logical px.
  - Call `relayout()` when the frequency/profile selection changes.
- **Global All apps bar**: shows the common level, or `Custom per-app
  selection`; `global_std_level()` compares exact enabled sets per app so
  session-only apps at level 2 do not spoof "mixed".
- **Expert mode Levels bar and All rules row**: the same `Levels` bar
  (Off / 1 Minimal / 2 Standard / 3 Full) sits above tree and details.
  The tree begins with an `ALL RULES` category-like row (no chevron) whose
  checkbox toggles all standard-eligible rules; category/group checkboxes use
  the same selectable-only counts and clear every rule on the second click.
  Batch toggles never show aggressive/sign-out dialogs.
- **Settings > Privacy & Safety** includes `Suppress alert popups`
  (`suppress_alerts`, default off): skips rule/level confirmation dialogs but
  never the close-apps prompt or schedule Session Guard.
- **Settings is a card stack, not a flat list** (Windows 11 Settings style):
  scrollable viewport (`lt_.set_card`) with cards `PRIVACY & SAFETY`,
  `CLEANING RULES`, `APPLICATION`, `RULE DATABASE`, `ABOUT`; each option row
  has a 20 px checkbox, bold title and a small secondary description, with
  hairline dividers between rows. Cards fully inside the viewport draw their
  content; partially visible cards draw only a clipped background so text
  never bleeds over the header or neighbouring cards. Wheel + scrollbar gutter
  scroll by `settings_scroll_` and call `relayout()`. Clicking anywhere on an
  option row toggles it. The `ABOUT` card credits Daniel Khadour and links the
  GitHub repository and the Winapp2.ini project.
- **Standard Clean rows reserve a 24 px right gutter** (`std_row_rect` right =
  `std_list.right - s(24)`) so the `Options` button is never underneath the
  scrollbar; text padding inside rows is 14 px.
- **Theme follows real system colors**: light accent = `AccentPalette` entry 3
  (identical to `HKCU\Software\Microsoft\Windows\DWM\AccentColor`), dark accent
  = palette entry 1 (Windows dark toggle blue), `on_accent` is chosen by accent
  luminance (> 0.55 => near-black text, else white). `Theme::icon_accent`
  carries the exact DWM `AccentColor` (0xAABBGGRR) and is what
  `create_themed_app_icon` uses, so taskbar/tray/sidebar/titlebar icons match
  the system accent in both themes. `WM_SETTINGCHANGE`/`ImmersiveColorSet`
  reloads theme + icons live (verified by switching accent to purple and dark
  mode and back).
- **Sidebar rhythm**: wordmark icon at `s(20), s(18)` with the title vertically
  centered in `s(15)..s(45)`, `TOOLKIT` label at `s(58)..s(72)` (real gap below
  the wordmark, never glued to it), nav rows starting at `s(84)` on a 40 px
  pitch (hit-test uses the same `s(84)` base).

## Installer, uninstaller and shortcuts UI (v1.1.0)

- **Setup window** (`src/setup/setup.cpp`, class `LightCleaner.Setup`,
  560x396 client): icon 44 px + `LightCleaner Setup` / `Version <ver> ·
  Created by Daniel Khadour`, info line (install for all users / update in
  place when the target exe exists), `INSTALL LOCATION` box, three checkboxes
  (Desktop shortcut, Start Menu shortcut, Launch after installing), status
  line (accent / bad), Cancel + accent `Install`/`Update`. Done state shows
  `LightCleaner is installed.` + Finish. Uninstaller UI: title `Uninstall
  LightCleaner`, one checkbox `Also remove settings, logs, backups and saved
  selections`, Cancel + danger `Uninstall`. Shares theme/fonts/icon with the
  app (light/dark follow the system).
- **First-run shortcut prompt**: `dialog_message(..., {L"Create shortcuts",
  L"Not now"}, -1, /*primary_button=*/0)` so Create shortcuts is the accent
  button and Enter default, Not now is the rightmost cancel (Esc). Shown once
  per profile (`shortcuts_prompted`) only when the shortcuts are missing; if
  both exist they are refreshed silently on every launch (updates never ask).
- **Settings > Application** has a third row `Desktop & Start Menu shortcuts`
  (checked when both .lnk files exist, clicking toggles both).

## Mandatory Visual Gate

1. Build: `cmd /c scripts\build.bat` -> `TEST_OK <n> checks`, `BUILD_OK`.
2. Phase 2 only (parent session): stop the old instance, relaunch `build\LightCleaner.exe`, verify title
   `LightCleaner v<version>`. Phase 1 stops at build/tests and reports what was not verified live.
3. Capture with PrintWindow (`%TEMP%` helper) and inspect:
   - Clean Standard (global bar, app rows, Options dialog, Session Guard
     confirmation cancel path keeps the app alive).
   - Clean Expert (search filter, expanded group, rule details, items preview,
     badges not overlapping names).
   - Schedule (empty, new profile, enabled task, next run), Startup (list +
     selected detail), Uninstaller (list, details, leftovers view), Exclusions,
     Settings (no overlapping text).
   - Minimum size 1000x640: no clipped/overlapping controls, footer intact.
4. Check both themes when touching colors: light is the dev default; dark uses
   the shared `load_theme` palette.
5. Cleanup: remove temp captures/scripts, remove any test scheduled task
   (`LightCleaner Auto Clean*`), reset only the sandbox profile (`%APPDATA%`
   redirected or backed up first — never delete the user's real profile), and
   leave the app running on the latest build only in phase 2.

## Never Ship If

- A control overlaps or clips text at default or minimum size.
- A dialog or Options window exits the application when closed.
- A click target does not match its painted rect after resize/DPI/mode/scroll.
- `session` rules appear checked by default, in a schedule, or without the
  confirmation dialog.
- Tests fail, warnings are ignored, temp artifacts remain, or the running exe
  is not the fresh build.

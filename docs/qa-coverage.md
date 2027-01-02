# LightCleaner - QA coverage inventory (derived from code)

Source of truth: `src\ui\*.cpp`, `src\setup\setup.cpp`, `src\tests\render\render_cleaner.cpp`.
Harnesses: `build\LightCleaner-render.exe --flows build\qa\flows` (16 flows, 133 steps, 133 PNG; one variant per step) and `--render build\qa\renders` (62 PNG lean; full light/dark x 96/144 matrix = 248 PNG, not re-run in the core-pilot task; light-96 + light-144 settings top/scrolled and setup install inspected). Pure tests: `scripts\build.bat` -> `TEST_OK 4656 checks`.
Status: **probado** = driven by a flow step (or pure test) asserting real state/handler; **falla** = known defect; **no cubrible** = windowless cannot drive it (modal HWND loop, native OS UI, real OS effects); **pendiente** = drivable/not yet covered.
Counts: 130 rows - probado 83, falla 0, no cubrible 12, pendiente 35.
Top-level startup alerts use `TaskDialogIndirect` (v1.7.8, ComCtl6 manifest) with MessageBoxW fallback; still `no cubrible` windowless.
Not covered by the harness (printed `FLOWS_NOT_COVERED`): modal dialog HWND loop, tray flyout HWND proc/foreground/capture dismiss/taskbar click, AppOptions loop, setup.exe/Uninstaller click-through, real scan/clean/delete, Task Scheduler, startup registry, uninstaller process, UAC, live window input, real optimize registry writes, shell handler deletion/backup, cache rebuild and Explorer restart, real debloat registry/service/task mutations, Appx removal/reinstall (winget), OneDrive uninstaller. Integrations real shell-menu registry enumeration/toggles and real read-only default-app probing/`ms-settings` launch are also faked in the harness (pure helpers covered by `test_integrations.cpp`; no `UserChoice` hash forging).

## Main window shell / navigation

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Sidebar 10 nav items (Clean, Boost, Optimize, Debloat, Schedule, Startup, Uninstaller, Integrations, Exclusions, Settings) | `main_window.cpp` `kNavCount`, hit/paint/switch_page, `nav_version=5` migration | probado | `nav-jump 02,04` (pages=10), `nav-jump 03` (selection preserved), `nav-jump 06` (view caches released on leave), `boost 01`, `optimize 01`, `debloat 01`, `integrations 01` |
| Page title/subtitle + relayout at min size | `main_window.cpp:915-1183`, `:1854` | probado | every flow asserts page/title; renders `*-min` |
| Window min size / DPI change / theme change | `main_window.cpp:651,889,907` | pendiente | renders cover DPI variants; live `WM_DPICHANGED`/`WM_SETTINGCHANGE` not driven |
| Window placement persistence (normal rect + maximized, clamped to work area) | `core/settings.*`, `core/window_placement.h`, `main_window.cpp` `apply_saved_placement`/`capture_window_placement` | probado | settings round-trip + pure clamp checks in `test_data.cpp`; live move/resize/restore not driven windowless |
| Foreground activation from Start Menu/desktop/second instance (`AllowSetForegroundWindow` + `bring_to_front`) | `main.cpp` `activate_existing`, `main_window.cpp` `bring_to_front`/`open_show`, `ChangeWindowMessageFilterEx` | no cubrible | real HWND/foreground lock not testable windowless |
| Close to tray vs quit (`tray_on_close`) | `main_window.cpp:744-750` | pendiente | toggle covered (`settings 06`); actual WM_CLOSE branch not driven |
| Ctrl+F focus search, Esc unfocus/cancel clean, Ctrl+V/C clipboard, Enter in edits | `main_window.cpp:1376-1446` | pendiente | only Enter in schedule name driven (`schedule 02`); Esc during clean, Ctrl+F, clipboard not driven |
| Mouse wheel per page | `main_window.cpp:1343-1363` | pendiente | wheel not driven in any flow |
| LightLink state publish / commands (`refresh`, `analyze`, `boost`) | `main_window.cpp:1529-1711` | pendiente | DEV wall disables Link; not driven windowless |

## Clean page (Standard / Expert) + clean engine

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Mode toggle Standard / Expert | `clean_view.cpp:1746-1764` | probado | `clean-expert 01` |
| Expert search box (type filter, clear restores) | `clean_view.cpp:1765, 1461-1481` | probado | `clean-expert 05` |
| Header Analyze button | `clean_view.cpp:1770-1776` | probado | `clean-standard 12`, `clean-expert 09` |
| Footer action: Analyze→Clean / Stop / Cancel clean / Dismiss report | `clean_view.cpp:1779-1807` | probado | `clean-standard 13,14,15`, `edges 01` |
| Footer "View log" link (`open_log_file`) | `clean_view.cpp:1808, 970` | pendiente | not driven (ShellExecute) |
| Standard global All apps bar Off/1/2/3 | `clean_view.cpp:1817-1825` | probado | `clean-standard 02-06,09,10` |
| Standard per-app row pills Off/1/2/3 | `clean_view.cpp:1939-1946` | probado | `clean-standard 11` |
| Standard per-app `Options` button -> AppOptions modal | `clean_view.cpp:1930-1935`, `app_options.cpp:265` | no cubrible | render only (`setup-render 05,06`); modal loop listed not covered |
| Standard row selection highlight | `clean_view.cpp:1929` | pendiente | no flow asserts `std_selected_` |
| Standard/expert scrollbar drag + wheel | `clean_view.cpp:1829-1841,1903-1916,1964-1990,1994-2024` | pendiente | not driven |
| Expert ALL RULES row (safe-only batch; second click clears) | `clean_view.cpp:1908-1915`, `2076-2110` | probado | `clean-expert 07` |
| Expert category/group chevron expand-collapse | `clean_view.cpp:2090-2110` | probado | `clean-expert 02,03` |
| Expert rule checkbox (single-rule confirm for aggressive/session) | `clean_view.cpp:2095-2100`, `406-427` | probado | `clean-expert 04,06`, `clean-standard 08` |
| Expert details: View items toggle + item preview checkbox | `clean_view.cpp:1849-1853,1854-1873,1875-1896` | pendiente | only "Exclude..." prompt driven (`dialogs 05`) |
| Expert details: Exclude... prompt -> PATH exclusion | `clean_view.cpp:1854-1873` | probado | `dialogs 05` |
| Expert keyboard Up/Down/Space | `clean_view.cpp:2026-2074` | probado | `clean-expert 08` |
| 3-button aggressive batch dialog (Cancel/Skip/Include) | `clean_view.cpp:429-489` | probado | `dialogs 04` (fake dialog boundary); HWND dialog no cubrible |
| Session Guard confirmations (rule/group/global Full) | `clean_view.cpp:376-390,523-545,590-621` | probado | `clean-standard 04,05,06`, `clean-expert 06` |
| Clean confirm dialog (Cancel/Accept) | `clean_view.cpp:782-803` | probado | `clean-standard 13,14` |
| Close running apps prompt (2 buttons, manual clean only) | `clean_view.cpp:807-839` | pendiente | only static code; not driven (DEV wall + fake process set exists) |
| Clean progress / cancel / finish report | `clean_view.cpp:715-968` | probado | `clean-standard 14,15`, renders `clean-std/scanning` |
| Clean with no selected items -> status | `clean_view.cpp:772-777` | probado | `edges 01` (no queue), `boost 04` |

## Boost

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Boost page entry preview scan | `clean_view.cpp:1063-1072` | probado | `boost 01,02` |
| Boost button (no dialog, Safe-only, starts clean) | `clean_view.cpp:1097-1104, 1073-1096` | probado | `boost 03`; guard re-entry via `lc_dev_mode`/busy |
| Boost with no safe rules -> status only | `clean_view.cpp:1073-1096` | probado | `boost 06` |
| Primary accent button fill (Boost, Analyze/primary actions) | `main_window.cpp` `paint_btn` Accent | probado | renders light/dark 96/144 inspected (boost/optimize/settings) |
| Memory metric 0% / 100% render | `clean_view.cpp:1106-1158` | probado | `edges 13,14`; renders `boost/mem0,mem100` |
| Game boost checkboxes (9 optional tweaks, persisted) | `clean_view.cpp` `mouse_boost_down`, `core/settings.*`, `core/tune.*` | probado | `boost 03` (toggle), settings roundtrip `test_data.cpp`, catalog `test_tune.cpp`; real registry apply/revert covered by Optimize tests on test key |
| Game boost apply selected tweaks (uses Optimize tune state) | `clean_view.cpp` `apply_game_boost` | probado | `boost 03` (4 selected fake applies), already-active path in `boost 04` |
| Boost all (selected game tweaks + PC clean/memory) | `clean_view.cpp` `mouse_boost_down` | probado | `boost 04,05`; DEV wall reports Game boost disabled in DEV |

## Optimize

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| 25 tweak rows in 5 category cards (Explorer, System, Gaming, Services, Memory/Disk/Shutdown); apply/revert + original restore | `optimize_view.cpp` `optimize_toggle`, `core/tune.*`, `platform/tune.*` | probado | `optimize 02,03,05,06,12`; catalog/service-op/state checks + test-key apply/revert in `test_tune.cpp`; SCM service ops use `service_name` (read path tested) |
| Admin guard for HKLM tweaks | `optimize_view.cpp` `optimize_toggle` | probado | `optimize 04`; platform elevation guard in `test_tune.cpp` |
| Advanced tweak confirmation (cancel/apply) | `optimize_view.cpp` `optimize_toggle` | probado | `optimize 06` |
| Check Safe (level 1) / Check Standard (level 2) preview (marks eligible tweaks, unmark/re-mark) then staggered Apply progress + Revert all | `optimize_view.cpp` `optimize_preset_action`, `optimize_apply_tick`, `optimize_toggle`, `optimize_revert_all`, `main_window.cpp` timer 6 | probado | `optimize 07-11`; renders `optimize-preview/applying`; standard stages all remaining tweaks (`optimize 11 check-standard-preview`) |
| Rebuild icon/thumbnail caches + Restart Explorer confirmations in bottom bar | `optimize_view.cpp` `optimize_rebuild_cache`, `optimize_restart_explorer`, `platform/shell_health.cpp` | probado | `optimize 12,13` (fake boundary); real Explorer stop/start/cache delete not covered |
| Bottom summary bar (Check Safe / Check Standard / Revert all / Rebuild caches / Restart Explorer, mirrors Debloat; expanded `Standard`, `Failed`/`Unavailable` counts; sticky honest apply report with first failure reason) | `main_window.cpp` relayout/on_mouse_move/on_lbutton_up, `optimize_view.cpp` | probado | `optimize 14,15` (bottom bar clicks at scroll 0; thumb drag up lowers offset, flag clears on mouse up); renders `optimize-min/scrolled` |
| Real optimize registry writes, service SCM start-type changes, `tune_state.ini`, cache delete, Explorer restart | `platform/tune.cpp`, `platform/shell_health.cpp` | no cubrible | platform tests cover test-key writes/revert/DEV wall, read-only SCM query and pure graceful-close/force-fallback plan checks (`core/explorer_restart.h`); live OS/Explorer/service effects not driven |
| Optimize renders normal/scrolled/min/preview/applying | `src/tests/render/render_cleaner.cpp` | probado | `optimize-normal/scrolled/min/preview/applying` light/dark x 96/144 |

## Debloat

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| 87-row catalog in 10 category cards + status/availability refresh | `core/debloat.*`, `platform/debloat.cpp`, `ui/debloat_view.cpp` | probado | `debloat 01`; catalog invariants/ownership/codec in `test_debloat.cpp`; read-only live refresh probe in `test_debloat.cpp` |
| Safe row apply/revert + saved original | `ui/debloat_view.cpp` `debloat_toggle`, `platform/debloat.cpp` | probado | `debloat 02,03`; raw registry type/key-cleanup apply/revert in `test_debloat.cpp` |
| Admin guard | `ui/debloat_view.cpp` | probado | `debloat 04` |
| Advanced row confirm (cancel/apply) | `ui/debloat_view.cpp` | probado | `debloat 05` |
| App removal confirm + unavailable row inert | `ui/debloat_view.cpp` | probado | `debloat 06,07` |
| Drifted row restore (Restore pending badge) | `ui/debloat_view.cpp`, `platform/debloat.cpp` | probado | `debloat 08` |
| Check Safe (level 1) / Check Standard (level 2) preview (marks rows, unmark/re-mark) then staggered Apply progress + Revert all; expanded `Standard` + `Unavailable`/`Failed`, sticky honest report; drifted rows re-applied | `ui/debloat_view.cpp` `debloat_preset_action`, `debloat_apply_tick`, `debloat_toggle`, `debloat_revert_all`, `main_window.cpp` timer 5 | probado | `debloat 09-11,13`; renders `debloat-preview/applying`; safe count 38 and standard non-removal preset covered in `test_debloat.cpp`; `debloat check-standard-preview` |
| Sticky summary bar + wheel scroll + scrollbar thumb drag at min height | `main_window.cpp` relayout/on_mouse_move/on_lbutton_up, `ui/debloat_view.cpp` | probado | `debloat 12` (thumb drag up lowers offset, flag clears on mouse up); renders `debloat-min/scrolled` |
| Real registry/service/task mutations, Appx removal/reinstall (winget), OneDrive uninstaller | `platform/debloat.cpp`, `platform/system_tasks.cpp` | no cubrible | platform tests cover read-only refresh, test-key raw types, DEV wall; live OS/Appx/OneDrive effects not driven |

## Schedule

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| New profile (unique default name, selects it) | `schedule_view.cpp:355,107-129` | probado | `schedule 01` (unique-name loop not exercised with collisions) |
| Profile list select + scrollbar + wheel | `schedule_view.cpp:360-384,497-511` | pendiente | not driven |
| Profile name edit (type, Enter commits, rename replaces task) | `schedule_view.cpp:389-394`, `main_window.cpp:1405-1413` | probado | `schedule 02` (rename while disabled); rename while enabled / empty name not driven |
| Enabled checkbox (upsert/delete task + status) | `schedule_view.cpp:395-400,73-105` | probado | `schedule 03,07` |
| Frequency pills (daily / every N days / weekly / logon / idle) | `schedule_view.cpp:401-409` | probado | `schedule 04` (daily + every N days); weekly/logon/idle pills not driven |
| Hour / minute / days steppers with clamps | `schedule_view.cpp:410-434` | probado | `schedule 04`, `edges 05` (23:59 clamp) |
| Delay-after-logon / idle steppers | `schedule_view.cpp:431-434` | pendiente | not driven |
| Weekday toggles (last active day locked) | `schedule_view.cpp:435-446` | probado | `edges 05` |
| Skip on battery / fullscreen / Notify checkboxes | `schedule_view.cpp:447-461` | pendiente | not driven |
| Use Clean selection (session rules stripped) | `schedule_view.cpp:462-475` | probado | `schedule 05` |
| Run now (empty-rules status, busy status, starts analyze+clean) | `schedule_view.cpp:476-479,153-177` | pendiente | not driven |
| Open Task Scheduler | `schedule_view.cpp:480-483` | pendiente | ShellExecute, not driven |
| Delete + confirm dialog (Cancel/Accept, task_delete) | `schedule_view.cpp:484-487,131-151` | probado | `schedule 06,07` |
| Delete with no profile (no-op) | `schedule_view.cpp:133-134` | probado | `edges 04` |
| Task Scheduler error status line | `schedule_view.cpp:51-71,322-342` | pendiente | only render `schedule/error`; no failure injection in flows |

## Startup

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Refresh button | `startup_view.cpp:223-227` | pendiente | not driven |
| Entry list select | `startup_view.cpp:237-251` | probado | `startup 01` |
| Entry list scrollbar + wheel | `startup_view.cpp:228-235,286-296` | pendiente | not driven |
| Toggle enable/disable (admin-blocked) | `startup_view.cpp:252-257,25-50` | probado | `startup 02,03`, `edges 07` |
| Delete... + confirm dialog (Cancel/Accept) | `startup_view.cpp:258-261,57` | probado | `startup 04,05` |
| Open file location / Open registry | `startup_view.cpp:264-276,72-99` | pendiente | ShellExecute, not driven |
| Empty list (buttons disabled) | `startup_view.cpp:206-218` | probado | `edges 06` |

## Uninstaller

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Refresh button | `uninstall_view.cpp:575-581` | pendiente | not driven |
| Search box + live filter | `uninstall_view.cpp:584-589`, `main_window.cpp:1461-1481`, `uninstall_view.cpp:34-72` | pendiente | not driven |
| Program list select | `uninstall_view.cpp:600-613` | probado | `uninstaller 02` |
| Program list scrollbar + wheel | `uninstall_view.cpp:591-599,658-678` | pendiente | not driven |
| Uninstall... + confirm (Cancel/Accept, no-uninstaller guard) | `uninstall_view.cpp:645-648,74-144` | probado | `uninstaller 03,04`; no-uninstaller status guard (`:86-89`) not driven |
| Scan leftovers + Back to details | `uninstall_view.cpp:641-644,617-621` | probado | `uninstaller 07`, `edges 09` |
| Leftover item checkbox toggle | `uninstall_view.cpp:628-636` | pendiente | not driven |
| Remove leftovers + confirm (empty selection status, Cancel/Accept) | `uninstall_view.cpp:622-625,191-260` | probado | `uninstaller 05,06`; empty-selection status not driven |
| Empty list / long names / empty leftovers render | `uninstall_view.cpp` | probado | `edges 08,09`, renders `uninstall/*` |

## Exclusions

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Input box focus/type (white field, caret blink at system rate, empty-field caret) | `exclusions_view.cpp:137-142`, `widgets.cpp` `draw_text_edit`, `main_window.cpp` caret timer 7 | probado | `exclusions 01`; renders `exclusions/*` |
| Add exclusion button (valid -> add + clear + status) | `exclusions_view.cpp:144-147,8-30` | probado | `exclusions 01`, `edges 10,11` |
| Duplicate rejected + status | `exclusions_view.cpp:20-26` | probado | `exclusions 02` |
| Invalid rejected + status | `exclusions_view.cpp:13-16` | probado | `exclusions 03` |
| Enter in input adds exclusion | `main_window.cpp:1405-1408` | pendiente | not driven |
| Per-row Remove button (visible rows only) | `exclusions_view.cpp:159-174` | probado | `exclusions 04` |
| Scrollbar/wheel user + rule-exclusions read-only lists | `exclusions_view.cpp:148-190,200-224` | pendiente | not driven |
| Empty state / long path render | `exclusions_view.cpp:66-69,70-86` | probado | `edges 10,11`, renders `exclusions/*` |

## Integrations

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Page section switch `[Shell menu]` / `[Default apps]` + scrollable per-section content (bottom margin == side margin, DPI 96/144) | `ui/integrations_view.cpp`, `ui/main_window.cpp` relayout | probado | `integrations 01,03`; renders `integrations-shell/*`, `integrations-defaults/*` light-96 + light-144 spot checks |
| Shell menu list: program header rows (master switch) + indented entry rows (per-entry switch), virtual scroll clipping, shared switch rects, hover/muted/system-blocked states, busy switches disabled while a background job runs, live per-entry status text in the toolbar | `ui/integrations_view.cpp`, `core/shell_entries.*`, `platform/shell_entries.cpp` | probado | `integrations 01,02,03` (async jobs + wait); renders `integrations-shell/normal,filtered,empty,loading`; grouping/filter/search/master-toggle pure checks in `test_integrations.cpp` |
| Search box (AND tokens across program/entry/scope/command) + All/Enabled/Disabled filter + count summary | `ui/integrations_view.cpp`, `main_window.cpp` focus/char/key wiring | probado | `integrations 01` (type "aimp", filter Disabled, clear/All); render `integrations-shell/filtered` |
| Program master toggle (mixed -> disable enabled; all-off -> enable; all-on -> disable) + per-entry toggle through shared switch rects, one batch call + one SHChangeNotify | `ui/integrations_view.cpp`, `core/shell_entries.cpp` `shell_program_toggle_ids`, `platform/shell_entries.cpp` | probado | `integrations 02` (entry click + Dropbox master click: calls=2 notifies=2 ids=3); fake boundary in harness |
| `Default Windows` and `Restore` neutral buttons + confirmations (Default Windows enables disabled togglable entries in one batch; Restore reverts the snapshot saved on first change via `shell-backup.ini`) | `ui/integrations_view.cpp` `integrations_reset_shell_defaults`/`integrations_restore_shell_backup`, `platform/shell_entries.cpp` | probado | `integrations 03` (Default Windows enables Dropbox + Restore returns folder state and clears backup); target selection `shell_restore_all_ids` unit-tested; harness fake boundary |
| Shell menu registry enumeration (COM `shellex\ContextMenuHandlers` + static `shell\<verb>` across `*`, AllFilesystemObjects, Directory, Directory\Background, Folder, Drive, Desktop, LibraryFolder, common extensions; HKCR merged view; version-info cache) and HKCU `Shell Extensions\Blocked` / `LegacyDisable` toggles (HKLM system-blocked never touched; single non-blocking `SHChangeNotify`) | `platform/shell_entries.cpp` | no cubrible | real registry reads/writes not exercised windowless (faked in harness); DEV wall blocks mutations (`test_integrations.cpp`); state/scope/CLSID helpers unit-tested; uninstall restore snapshot helper DEV-walled |
| Default apps cards (7 categories: Browser, Music, Video, Images, PDF, Archives, Text): current effective default / `Mixed (N apps)` subtitle, `Change ▾` button -> themed candidate menu -> confirm dialog -> worker opens Windows Settings -> inline confirmation note, busy/disabled state; button label/notes never claim programmatic association changes | `ui/integrations_view.cpp`, `core/default_apps.*`, `platform/default_apps.cpp` | probado | `integrations 04` (Chrome menu pick, confirm message, per-app `registeredAppUser=Chrome` Settings URI opened via fake, confirmation note, current default stays Edge); renders `integrations-defaults/normal,busy,failed,empty,scrolled`; candidate/plan/current/mixed/URI/read-priority pure checks in `test_integrations.cpp` |
| `Open Windows default apps` button + bottom-bar confirmation hint/status (generic `ms-settings:defaultapps`; no `Restore previous defaults` button) | `ui/integrations_view.cpp`, `platform/default_apps.cpp` | probado | `integrations 05` (generic Settings call + status); no programmatic restore path remains |
| Read-only effective-ProgID probe + Settings URI helpers (`resolve_effective_progid`: UserChoiceLatest > UserChoice > HKCU Classes > HKCR; `encode_uri_component`/`default_apps_settings_uri`/`plan_default_app_settings`) | `core/default_apps.*`, `platform/default_apps.cpp` | probado | `test_integrations.cpp`: priority order, percent-encoding (ASCII reserved + UTF-8), generic vs registered URI, category plan; real registry reads and `ShellExecuteW ms-settings` not exercised windowless; no `UserChoice`/`UserChoiceLatest` writes or hashes anywhere |
| Default app discovery (`RegisteredApplications` + registered name, `StartMenuInternet`, `Applications\<exe>\SupportedTypes`, `OpenWithProgids`) | `platform/default_apps.cpp`, `core/default_apps.cpp` | no cubrible | registry discovery faked in harness; category lists, candidate selection, plan, summary unit-tested; uninstall best-effort shell snapshot restore + legacy `assoc-backup.ini` discard (DEV-blocked) not exercised live |
| DEV walls: shell toggles, Settings category/generic launch, uninstall restore rejected with DEV message; enumeration stays read-only | `platform/shell_entries.cpp`, `platform/default_apps.cpp`, `ui/integrations_view.cpp` | probado | `test_integrations.cpp` DEV checks (no registry/disk/ShellExecute); UI status text reviewed |

## Settings

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| Scroll to cards (card fully visible predicate) | `settings_view.cpp:163-174`, `:322-334` | probado | `settings 01-09` (reveal helper), `edges 12`; regression `edges 13` (hidden rows / partial-card buttons inert) |
| Session Guard row (confirm dialog on off; on clears session rules) | `settings_view.cpp:17-42,340-343` | probado | `settings 01` |
| Recycle Bin / Registry backups / Suppress alerts rows | `settings_view.cpp:43-55,344-355` | probado | `settings 02,03,04` |
| Show undetected Winapp2 entries row | `settings_view.cpp:49-52,356-359` | probado | `settings 05` |
| Close to tray row | `settings_view.cpp:53-55,360-363` | probado | `settings 06` |
| Start with Windows toggle (live task state on entering Settings; DEV status) | `settings_view.cpp:56-70,364-367`, `main_window.cpp` `switch_page`/`on_create` | probado | `settings 07` |
| Desktop shortcut toggle | `settings_view.cpp`, `platform/shell_integration.cpp` `create_desktop_shortcut`/`remove_desktop_shortcut` | probado | `settings 08` (independent create/remove; fake platform boundary) |
| Start Menu shortcut toggle | `settings_view.cpp`, `platform/shell_integration.cpp` `create_start_menu_shortcut`/`remove_start_menu_shortcut` | probado | `settings 08` (independent create/remove; fake platform boundary) |
| Log & backup retention stepper (0..365, step 5) | `settings_view.cpp:372-383` | probado | `settings 09`, `edges 12` |
| Import custom rules... / Import Winapp3.ini... | `settings_view.cpp:98-141,384-391` | pendiente | modal file dialog; fake OFN exists but not driven |
| Open rules folder | `settings_view.cpp:143-150,392-395` | pendiente | ShellExecute, not driven |
| About card: product name/version, description, "Created by Daniel Khadour", standard 32px neutral button `LightCleaner on GitHub` (explicit click via `open_external_url`, blocked in DEV), MIT + Winapp2 CC-BY-SA-4.0 credits text | `settings_view.cpp` About paint/click + `main_window.cpp` shared `set_repo_link` rect, `platform/shell_integration.cpp` `open_external_url` | probado | `settings 09` (fake link boundary: product URL + DEV block); renders `settings-scrolled` light-96 + light-144 |
| Updates card (Check for updates -> Download & install) | `settings_view.cpp` `settings_update_action`, `platform/update.cpp` | pendiente | network + installer; live GitHub check/download verified manually, not driven in harness |
| Wheel scroll | `settings_view.cpp:413-421` | pendiente | not driven |
| Scrollbar gutter click | `settings_view.cpp:326-334` | pendiente | not driven |

## Dialogs, tray flyout, AppOptions, setup

| Control / surface | Code | Status | Evidence / gap |
|---|---|---|---|
| `dialog_message`: 2/3 buttons, auto width, danger/primary paint | `dialogs.cpp:100-218` | probado | `dialogs 01,02` render/layout; real HWND loop no cubrible |
| `dialog_prompt`: label + edit + buttons layout | `dialogs.cpp:158-218,480-497` | probado | `dialogs 03` |
| Dialog button hit, Esc=cancel, Enter=default, prompt empty-OK guard, Alt+F4 owner restore | `dialogs.cpp:253-356,404-448` | no cubrible | modal HWND loop not driven (`FLOWS_NOT_COVERED`); handler logic reviewed only |
| First-run shortcut prompt (`maybe_offer_shortcuts`) | `main_window.cpp:554-575` | no cubrible | modal dialog at startup |
| Tray flyout layout/hit/paint (Boost card, rows, separators) | `main_window.cpp:96-231` | probado | `tray 01`, renders `tray/normal,boosting` |
| Tray flyout Boost button + re-entry guard + result status | `main_window.cpp:96-106,200-205,294-296` | probado | `tray 02,03` |
| Tray flyout row actions (Analyze now / profile / Open LightCleaner) | `main_window.cpp:1732-1742` | pendiente | hit/layout only (`tray 01`); dispatch not driven |
| Tray flyout Esc/Enter, outside click, deactivate/capture/timer dismiss, HWND proc | `main_window.cpp:258-358` | no cubrible | modal HWND loop |
| Tray icon left/double/right routing; `TrayMiniLayout` toggle; themed right-click menu (Show quick panel + Quit) | `main_window.cpp:708-726,1507-1510,1745-1760`, `tray.cpp:3-47` | no cubrible | native tray icon + popup menu |
| AppOptions modal window (row toggle, scroll, wheel, Done, Esc/Enter) | `app_options.cpp:150-239` | no cubrible | render only (`setup-render 05,06`); modal loop |
| Setup installer/uninstaller UI (Desktop/Start Menu/Launch/Start with Windows checkboxes, Install/Update/Uninstall/Cancel/Finish, progress, error, Done; 560x432 logical window) | `setup\setup.cpp` `paint_setup`, `ensure_autostart_task` | no cubrible | render only (`setup-render 01-04`); HWND click-through, UAC and real Task Scheduler task not covered |
| Setup unattended mode | `setup\setup.cpp` (`--unattended`) | pendiente | pure/sandbox installer tests not in flow harness |
| Headless CLI (`--auto-clean`, `--analyze --json`, `--version`, `--minimized/--silent/--tray/--quit`) | `main.cpp`, `auto_clean.cpp` | pendiente | not exercised by windowless flows; CLI flags need a launched exe |

## UX review notes (2026-12-27)

- Contradiction fixed: Settings hit-testing disagreed with paint visibility. `settings_view.cpp` painted only fully visible cards (`begin_card`) but `mouse_settings_down` hit rows/steppers/buttons/links through their scrolled layout rects (including rows above the viewport over the page header and invisible buttons of a partly visible card). Root fix: same `card.top >= view.top && card.bottom <= view.bottom` predicate in `mouse_settings_down` (`settings_view.cpp:322-410`). Regression: new `edges 13 settings-hidden-hits-mirror-paint` (scrolled-out Recycle row inert; partly visible RULE DATABASE import button inert); `settings` flow now scrolls each card into view before clicking (previously it clicked controls that were not painted at scroll 0).
- Finding (not changed): in DEV the painted flyout header shows `v<ver>` without the `(DEV)` suffix even though the window title / tray tip carry it (`main_window.cpp:159`, `:421`).
- Optimize (2026-12-27): page keeps default Windows visuals/previews; `optimize` flow covers fake registry apply/revert, admin guard, advanced confirm, dead-handler clean guard/cancel/accept/no-op, cache rebuild/Explorer restart confirmations, min-height hidden-hit and wheel clamp. Real registry writes/backups and Explorer restart remain platform-test-only/not covered by the windowless flow.
- Elevation/autostart (2026-12-27): production GUI `runas` self-relaunch, UAC-decline message, elevated autostart task and legacy Run migration are outside the windowless harness (manual/live verification only); subtitles bumped to 12 px (`small`/`small_strong`), renders re-checked light-96.
- Debloat (2026-12-28): 9th nav page with 87 reversible rows / 10 cards, Safe preset via two-step `Check Safe` (marks eligible rows, review/edit marks, button becomes `Apply Safe (N)`) then apply (no app removal), Advanced confirms, Appx/OneDrive reinstall warnings, sticky summary bar and drifted "Restore pending" state; `debloat` flow covers 13 steps. Safe apply is staggered one row per 25 ms timer tick with a progress indicator (`Applying safe tweaks done/total · current title`, thin progress bar, disabled buttons/rows) so the UI stays responsive; Appx refresh query is cached (120 s) and invalidated on Appx/OneDrive mutations. Optimize/Debloat row metadata uses plain secondary text labels (Admin/Advanced/Will apply; no Expl/Out/Reboot pills); Debloat header subtitle has no dash. Hardened Optimize engine stores raw registry types/bytes, write-ahead state (`.bak`), stable op identities, key-created cleanup and no silent default revert (confirmation). Live Appx/OneDrive/service/task mutations not exercised in tests.
- Clean polish (2026-12-29): Clean view header controls 32px aligned, 16px bar padding and single right edge, one primary action (Clean when work selected else Analyze), Expert "Items" column with aligned counts, 14x14 list checkboxes shared paint/hit, >=12px text, stronger empty-detail contrast, hover/pressed/focus states on rows/segments/chevrons; `clean-standard` initial checks header/right/pad/text12, `clean-expert` initial checks detail edge/check14 + checkbox toggle check14.
- Restore defaults (2026-12-29): Optimize and Debloat bottom bars each have a `Restore defaults` button (shared `paint_btn` neutral, 140px, disabled when nothing to restore) with confirmation dialog; restores saved originals exactly, writes catalog defaults for non-default unsaved rows (all realistic tweaks/rows, not just applied items), clears preview/staged selections and apply failure state, refreshes UI/status, and no-ops gracefully when already at defaults. `optimize` flow (17 steps) and `debloat` flow (15 steps) cover cancel, confirm, custom non-default unsaved row reset and post-restore no-op; real registry/service/task/Appx writes remain platform-test/manual only (blocked in DEV).
- Integrations (2026-12-30): 8th nav page (`nav_version=5`, before Exclusions) with Shell menu (COM handlers + static verbs grouped by owning program, program master + per-entry toggles via shared 40x20 switch rects, search + All/Enabled/Disabled filter, HKCU Blocked / LegacyDisable per-user disable with HKLM system-blocked read-only) and Default apps (7 category cards, candidate menu -> confirm -> open Windows Settings via documented `ms-settings:defaultapps` URI; read-only effective-state probe; confirmation note; no programmatic association writes or restore). `integrations` flow covers 5 steps (open/search/filter, entry+master toggle batch, Default Windows + Restore backup, choose Browser candidate -> open per-app Settings URI + confirmation note, open generic Settings button); renders `integrations-shell/*` (4) and `integrations-defaults/*` (5) light-96 plus light-144 spot checks; `test_integrations.cpp` covers pure grouping/filter/master toggle, categories/candidates/plans/summary, read-only priority/URI encoding/Settings plan and DEV walls. Default-app discovery resolves indirect `@...` display strings through `SHLoadIndirectString` and skips OpenWithProgids entries without a command exe. Real registry enumeration/read-only probing and `ms-settings` launch remain unverified windowless; no UserChoice hash forging/writes remain.
- Core pilot (2026-12-30): Settings option rows now use 40x20 right-aligned toggles (same left/right x); combined shortcut toggle split into independent `Desktop shortcut` / `Start Menu shortcut` (per-user create/remove helpers, live state, DEV blocked, uninstall cleans both); `Start with Windows` reads the real elevated task state when entering Settings; window placement persists normal rect + maximized and restores clamped via pure `window_placement_clamp` (settings + clamp checks in `test_data.cpp`); installer adds `Start with Windows (minimized to tray)` checkbox (fresh default OFF, update preserves existing `LightCleaner Autostart` task, `--startup`/`--no-startup` propagated, unattended explicit-else-preserve, elevated logon task `"<exe>" --minimized` with 5s delay/highest/no limit, uninstall already removes it); launcher prechecks existing window before elevation and calls `AllowSetForegroundWindow`/posts `WM_APP_SHOW`, `bring_to_front` uses AttachThreadInput/topmost-toggle/SwitchToThisWindow/SetFocus, `ChangeWindowMessageFilterEx` allows show/quit; descriptors/regression checks in `test_tune.cpp`/`test_integrations.cpp`.
- About/Credits (2026-12-30): Settings About card keeps product/version/description/author `Created by Daniel Khadour`, shows a standard 32px neutral button `LightCleaner on GitHub` (width `max(96, text+24)`, bottom-right aligned from shared `set_repo_link` rect), and MIT + Winapp2 CC-BY-SA-4.0 credits text; only the product URL opens via `open_external_url` (ShellExecute on explicit click, DEV blocked with status). `settings` flow step covers the product URL + DEV block via fake boundary; `settings-scrolled` renders the bottom of the card (light-96 + light-144 inspected). Real browser launch not exercised windowless.
- Integrations hardening (2027-01-01, v1.9.7): deleted `assoc_hash.*`/`assoc_tables.inc` (no `UserChoice`/`UserChoiceLatest` hash forging or writes); default-app "Change" opens `ms-settings:defaultapps?registeredAppUser=<encoded>` when known else generic `ms-settings:defaultapps` and shows a confirmation note; `Restore previous defaults` removed; Explorer restart uses graceful `Shell_TrayWnd` `WM_CLOSE` then force fallback only after wait and always attempts relaunch; uninstall restores `shell-backup.ini` best-effort and discards legacy `assoc-backup.ini`. Verified `TEST_OK 4656`, integrations flow 5/0, integrations-defaults renders 5/0, light-96 normal/failed inspected; live OS/Explorer/uninstall effects unverified windowless.
- Pending manual: clean/close-apps prompt, real scan/clean, uninstaller process, Tray Scheduler task error path, LightLink, real optimize apply/revert/shell-clean/cache-rebuild/Explorer restart, real debloat registry/service/task/Appx/OneDrive apply+restore, real foreground activation from Start Menu/desktop, real installer Start with Windows task create/delete, real About link browser launch.

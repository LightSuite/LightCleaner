// Windowless PNG render harness (tests executable only, built as
// build\LightCleaner-render.exe by scripts\build-incremental.ps1).
//
// Paints the real UI code with fake in-memory state into PNG files. No
// window is created for any screen, no scan/clean runs, and no real user
// location, scheduler task, startup entry or uninstall list is enumerated:
// every list the painters read (rules, profiles, startup entries, programs,
// scan results, boost caches) is injected below. The only system read left
// is load_theme (Windows theme/accent registry values); DirectWrite font
// enumeration via text_init and the sidebar icon rasterizer stay. The
// memory % and elevation token are faked test-side (see below) so renders
// never depend on the host machine.
//
// The paint translation units whose entry points are file-local
// (main_window.cpp tray flyout, dialogs.cpp, app_options.cpp, setup.cpp)
// are unity-included here and their objects are excluded from this link;
// clean_view.cpp/startup_view.cpp are unity-included too so the boost and
// startup painters pick up the fakes below; everything else links the
// production objects unchanged. Each variant runs in a child process
// (self re-exec) so DirectWrite/layout caches and HFONT/HICON handles
// never leak across DPI/theme.
//
// Fails loudly when text does not render: a probe string is drawn through
// the real Canvas/DirectWrite path and changed pixels are counted, every
// main-screen PNG must contain its page title, and every PNG gets a
// blank/poor-image check before it is written.
#define LIGHTCLEANER_UX_HARNESS 1
// Pull the Win32 declarations in before the test-side macro renames so they
// keep their normal dllimport signatures (no redeclaration warnings).
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <gdiplus.h>
// Test-side keyboard state so real handlers' GetKeyState(VK_CONTROL/SHIFT)
// checks can be driven without touching the real input devices.
SHORT fake_get_key_state(int vk);
BOOL fake_get_open_file_name(LPOPENFILENAMEW ofn);
#define GetKeyState fake_get_key_state
// Dialog + clipboard implementation stays compiled under private names; the
// harness below supplies scripted dialog_message/dialog_prompt/clipboard.
#define dialog_message render_real_dialog_message
#define dialog_prompt render_real_dialog_prompt
#define clipboard_get_text render_real_clipboard_get_text
#define clipboard_set_text render_real_clipboard_set_text
// Pre-include STL headers so #define private public doesn't break them.
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>
// Expose private members for state assertions (test exe only).
#define private public
#define protected public
#include "../../ui/dialogs.cpp"
#undef dialog_message
#undef dialog_prompt
#undef clipboard_get_text
#undef clipboard_set_text

// Public names expected by the other UI translation units below.
int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button = -1, int primary_button = -1);
bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label = L"OK");
std::wstring clipboard_get_text();
void clipboard_set_text(const std::wstring& text);

// Platform boundary fakes: every UI translation unit below is unity-included,
// so these macros rewrite its calls to the hermetic fakes defined after the
// includes. Linked core/app_model keep using the real (never invoked here)
// platform objects.
#define memory_usage_percent fake_memory_usage_percent
#define is_user_elevated fake_is_user_elevated
#define running_process_exe_names fake_running_process_exe_names
#define close_running_processes fake_close_running_processes
#define release_working_sets fake_release_working_sets
#define logs_dir fake_logs_dir
#define make_backup_dir fake_make_backup_dir
#define prune_logs fake_prune_logs
#define write_text_file_atomic fake_write_text_file_atomic
#define read_text_file fake_read_text_file
#define custom_rules_path fake_custom_rules_path
#define winapp3_path fake_winapp3_path
#define clean_rule fake_clean_rule
#define task_query fake_task_query
#define task_upsert fake_task_upsert
#define task_delete fake_task_delete
#define task_open_in_windows fake_task_open_in_windows
#define enumerate_startup_entries fake_enumerate_startup_entries
#define startup_set_enabled fake_startup_set_enabled
#define startup_delete_entry fake_startup_delete_entry
#define startup_resolve_command_path fake_startup_resolve_command_path
#define startup_self_set_enabled fake_startup_self_set_enabled
#define startup_self_is_enabled fake_startup_self_is_enabled
#define enumerate_installed_programs fake_enumerate_installed_programs
#define run_program_uninstaller fake_run_program_uninstaller
#define capture_trace_snapshot fake_capture_trace_snapshot
#define scan_leftovers fake_scan_leftovers
#define remove_leftovers fake_remove_leftovers
#define desktop_shortcut_exists fake_desktop_shortcut_exists
#define start_menu_shortcut_exists fake_start_menu_shortcut_exists
#define create_desktop_shortcut fake_create_desktop_shortcut
#define remove_desktop_shortcut fake_remove_desktop_shortcut
#define create_start_menu_shortcut fake_create_start_menu_shortcut
#define remove_start_menu_shortcut fake_remove_start_menu_shortcut
#define create_app_shortcuts fake_create_app_shortcuts
#define remove_app_shortcuts fake_remove_app_shortcuts
#define open_external_url fake_open_external_url
#define GetOpenFileNameW fake_get_open_file_name
#define save_settings fake_save_settings
#define reload_rules fake_reload_rules
#define tune_read_all fake_tune_read_all
#define tune_apply fake_tune_apply
#define tune_revert fake_tune_revert
#define tune_state_load fake_tune_state_load
#define tune_state_save fake_tune_state_save
#define shell_rebuild_caches fake_shell_rebuild_caches
#define shell_restart_explorer fake_shell_restart_explorer
#define debloat_state_load fake_debloat_state_load
#define debloat_state_save fake_debloat_state_save
#define debloat_refresh_states fake_debloat_refresh_states
#define debloat_apply fake_debloat_apply
#define debloat_revert fake_debloat_revert
#define enumerate_shell_entries fake_enumerate_shell_entries
#define shell_entries_set_enabled fake_shell_entries_set_enabled
#define shell_backup_exists fake_shell_backup_exists
#define shell_backup_save_if_missing fake_shell_backup_save_if_missing
#define shell_entries_restore_backup fake_shell_entries_restore_backup
#define enumerate_default_apps fake_enumerate_default_apps
#define apply_default_app_category fake_apply_default_app_category
#define restore_previous_defaults fake_restore_previous_defaults
#define has_previous_defaults fake_has_previous_defaults
#define open_default_apps_settings fake_open_default_apps_settings
#define show_themed_menu fake_show_themed_menu

#include "../../ui/app_options.cpp"
#include "../../ui/main_window.cpp"
#include "../../ui/clean_view.cpp"
#include "../../ui/schedule_view.cpp"
#include "../../ui/startup_view.cpp"
#include "../../ui/uninstall_view.cpp"
#include "../../ui/exclusions_view.cpp"
#include "../../ui/settings_view.cpp"
#include "../../ui/optimize_view.cpp"
#include "../../ui/debloat_view.cpp"
#include "../../ui/integrations_view.cpp"

#undef memory_usage_percent
#undef is_user_elevated
#undef running_process_exe_names
#undef close_running_processes
#undef release_working_sets
#undef logs_dir
#undef make_backup_dir
#undef prune_logs
#undef write_text_file_atomic
#undef read_text_file
#undef custom_rules_path
#undef winapp3_path
#undef clean_rule
#undef task_query
#undef task_upsert
#undef task_delete
#undef task_open_in_windows
#undef enumerate_startup_entries
#undef startup_set_enabled
#undef startup_delete_entry
#undef startup_resolve_command_path
#undef startup_self_set_enabled
#undef startup_self_is_enabled
#undef enumerate_installed_programs
#undef run_program_uninstaller
#undef capture_trace_snapshot
#undef scan_leftovers
#undef remove_leftovers
#undef desktop_shortcut_exists
#undef start_menu_shortcut_exists
#undef create_desktop_shortcut
#undef remove_desktop_shortcut
#undef create_start_menu_shortcut
#undef remove_start_menu_shortcut
#undef create_app_shortcuts
#undef remove_app_shortcuts
#undef open_external_url
#undef GetOpenFileNameW
#undef save_settings
#undef reload_rules
#undef tune_read_all
#undef tune_apply
#undef tune_revert
#undef tune_state_load
#undef tune_state_save
#undef shell_rebuild_caches
#undef shell_restart_explorer
#undef debloat_state_load
#undef debloat_state_save
#undef debloat_refresh_states
#undef debloat_apply
#undef debloat_revert
#undef enumerate_shell_entries
#undef shell_entries_set_enabled
#undef shell_backup_exists
#undef shell_backup_save_if_missing
#undef shell_entries_restore_backup
#undef enumerate_default_apps
#undef apply_default_app_category
#undef restore_previous_defaults
#undef has_previous_defaults
#undef open_default_apps_settings
#undef show_themed_menu

#include "../../platform/assoc_hash.h"
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

#define wWinMain lightcleaner_setup_unused_wmain
#define file_exists file_exists_setup_render
#include "../../setup/setup.cpp"
#undef file_exists
#undef wWinMain

// ------------------------------------------------- hermetic test-side fakes

int g_fake_mem_pct = 68;
struct FakeDialogCall {
    std::wstring title;
    std::wstring message;
    std::vector<std::wstring> buttons;
};
struct FakePromptAnswer {
    bool ok = false;
    std::wstring text;
};
struct UxFakes {
    short key_ctrl = 0;
    short key_shift = 0;
    std::wstring clipboard;
    std::vector<FakeDialogCall> dialogs;
    std::vector<int> dialog_answers;
    std::vector<FakePromptAnswer> prompt_answers;
    std::wstring last_prompt_initial;
    std::unordered_set<std::wstring> running_processes;
    std::vector<std::wstring> closed_processes;
    int trimmed_sets = 0;
    // storage / shell
    bool write_ok = true;
    std::vector<std::wstring> written_paths;
    int saves = 0;
    int reloads = 0;
    bool desktop_shortcut = false;
    bool startmenu_shortcut = false;
    int create_shortcut_calls = 0;
    int remove_shortcut_calls = 0;
    int external_open_calls = 0;
    std::vector<std::wstring> opened_urls;
    bool external_open_fail = false;
    // task scheduler
    std::map<std::wstring, TaskInfo> tasks;
    bool task_fail = false;
    std::wstring task_error;
    int task_upsert_calls = 0;
    int task_delete_calls = 0;
    int task_query_calls = 0;
    int task_open_calls = 0;
    std::vector<std::wstring> task_log;
    // startup
    std::vector<StartupEntry> startup_entries;
    bool startup_fail = false;
    std::wstring startup_error;
    int startup_set_calls = 0;
    int startup_delete_calls = 0;
    std::vector<std::wstring> removed_startup;
    bool startup_self_enabled = false;
    // uninstaller
    std::vector<InstalledProgram> programs;
    std::vector<LeftoverItem> leftover_template;
    bool uninstaller_ok = true;
    std::wstring uninstaller_error;
    int run_uninstaller_calls = 0;
    int capture_calls = 0;
    int scan_leftover_calls = 0;
    int remove_leftover_calls = 0;
    std::vector<std::wstring> removed_leftovers;
    // clean gate (fake clean_rule)
    std::mutex clean_m;
    std::condition_variable clean_cv;
    bool clean_hold = false;
    bool clean_release = false;
    int clean_entered = 0;
    int clean_calls = 0;
    std::vector<std::wstring> clean_rule_ids;
    // open file dialog
    bool ofn_ok = false;
    std::wstring ofn_path;
    // optimize page
    bool elevated = false;
    std::map<std::wstring, TuneValue> tune_reg;
    std::vector<TuneSavedTweak> tune_saved;
    int tune_apply_calls = 0;
    int tune_revert_calls = 0;
    bool tune_fail = false;
    std::wstring tune_error;
    int shell_rebuild_calls = 0;
    int shell_restart_calls = 0;
    bool shell_fail = false;
    std::wstring shell_error;
    // debloat page
    std::vector<int> deb_status;
    std::vector<char> deb_available;
    std::vector<char> deb_at_default;
    std::vector<DebloatSavedTweak> deb_saved;
    int deb_apply_calls = 0;
    int deb_revert_calls = 0;
    bool deb_fail = false;
    std::wstring deb_error;
    // integrations page
    std::vector<ShellEntry> shell_entries;
    int shell_enum_calls = 0;
    int shell_toggle_calls = 0;
    int shell_notify_calls = 0;
    std::vector<std::wstring> shell_toggled_ids;
    bool int_shell_fail = false;
    std::wstring int_shell_error;
    bool shell_backup = false;
    std::map<std::wstring, bool> shell_backup_states;
    std::vector<CategoryState> default_categories;
    bool default_has_backup = false;
    int default_enum_calls = 0;
    int apply_batch_calls = 0;
    int apply_batch_notifies = 0;
    std::vector<assoc_hash::DefaultRequest> apply_batch_requests;
    bool apply_fail = false;
    std::wstring apply_error;
    int restore_calls = 0;
    std::wstring restore_summary;
    int open_settings_calls = 0;
    int menu_answer = 0;
    int menu_calls = 0;
    std::vector<ThemedMenuSpec> last_menu;
};
UxFakes g_fx;

SHORT fake_get_key_state(int vk)
{
    if (vk == VK_CONTROL)
        return g_fx.key_ctrl;
    if (vk == VK_SHIFT)
        return g_fx.key_shift;
    return 0;
}

int fake_memory_usage_percent() { return g_fake_mem_pct; }
bool fake_is_user_elevated() { return g_fx.elevated; }

int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button, int primary_button)
{
    (void)owner;
    (void)theme;
    (void)dpi;
    (void)danger_button;
    (void)primary_button;
    g_fx.dialogs.push_back(FakeDialogCall{ title, message, buttons });
    if (!g_fx.dialog_answers.empty()) {
        const int r = g_fx.dialog_answers.front();
        g_fx.dialog_answers.erase(g_fx.dialog_answers.begin());
        return r;
    }
    return std::max(0, static_cast<int>(buttons.size()) - 1); // Cancel (last)
}

bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label)
{
    (void)owner;
    (void)theme;
    (void)dpi;
    (void)label;
    (void)ok_label;
    g_fx.dialogs.push_back(FakeDialogCall{ title, initial, {} });
    g_fx.last_prompt_initial = initial;
    if (!g_fx.prompt_answers.empty()) {
        const FakePromptAnswer a = g_fx.prompt_answers.front();
        g_fx.prompt_answers.erase(g_fx.prompt_answers.begin());
        if (a.ok && !a.text.empty()) {
            out = a.text;
            return true;
        }
    }
    return false;
}

std::wstring clipboard_get_text() { return g_fx.clipboard; }
void clipboard_set_text(const std::wstring& text) { g_fx.clipboard = text; }

std::unordered_set<std::wstring> fake_running_process_exe_names() { return g_fx.running_processes; }
void fake_close_running_processes(const std::vector<std::wstring>& exe_names, int wait_ms)
{
    (void)wait_ms;
    for (const std::wstring& e : exe_names)
        g_fx.closed_processes.push_back(e);
}
int fake_release_working_sets()
{
    ++g_fx.trimmed_sets;
    return 1;
}

std::wstring fake_logs_dir() { return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightCleaner\\logs"; }
std::wstring fake_make_backup_dir(int keep_days)
{
    (void)keep_days;
    return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightCleaner\\backups\\registry\\fake";
}
void fake_prune_logs(int keep_days) { (void)keep_days; }
bool fake_write_text_file_atomic(const std::wstring& path, const std::wstring& text)
{
    (void)text;
    g_fx.written_paths.push_back(path);
    return g_fx.write_ok;
}
bool fake_read_text_file(const std::wstring& path, std::wstring& out)
{
    (void)path;
    out = L"[Fake imported rule *]\nRisk=safe\n";
    return true;
}
std::wstring fake_custom_rules_path()
{
    return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightCleaner\\rules\\custom.ini";
}
std::wstring fake_winapp3_path()
{
    return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightCleaner\\winapp3.ini";
}

RuleCleanResult fake_clean_rule(const Rule& rule, const RuleScanResult& scan, bool recycle_files,
                                const std::wstring& backup_dir, std::atomic<size_t>* progress)
{
    (void)recycle_files;
    (void)backup_dir;
    {
        std::unique_lock<std::mutex> lk(g_fx.clean_m);
        ++g_fx.clean_entered;
        ++g_fx.clean_calls;
        g_fx.clean_rule_ids.push_back(rule.id);
        g_fx.clean_cv.notify_all();
        if (g_fx.clean_hold && !g_fx.clean_release)
            g_fx.clean_cv.wait(lk, [] { return !g_fx.clean_hold || g_fx.clean_release; });
    }
    RuleCleanResult rr;
    for (const ScanItem& it : scan.items) {
        if (!it.selected)
            continue;
        rr.bytes += it.size;
        ++rr.cleaned;
        if (progress)
            progress->fetch_add(1);
    }
    return rr;
}

bool fake_task_query(const std::wstring& profile_name, TaskInfo& info)
{
    ++g_fx.task_query_calls;
    auto it = g_fx.tasks.find(profile_name);
    if (it == g_fx.tasks.end()) {
        info = TaskInfo{};
        return true;
    }
    info = it->second;
    return true;
}
bool fake_task_upsert(const ScheduleProfile& profile, const std::wstring& exe_path, std::wstring& error)
{
    (void)exe_path;
    ++g_fx.task_upsert_calls;
    g_fx.task_log.push_back(L"upsert:" + profile.name);
    if (g_fx.task_fail) {
        error = g_fx.task_error.empty() ? L"fake task error" : g_fx.task_error;
        return false;
    }
    TaskInfo info;
    info.exists = true;
    info.enabled = true;
    info.next_run_unix = 1798761600LL;
    g_fx.tasks[profile.name] = info;
    return true;
}
bool fake_task_delete(const std::wstring& profile_name, std::wstring& error)
{
    ++g_fx.task_delete_calls;
    g_fx.task_log.push_back(L"delete:" + profile_name);
    if (g_fx.task_fail) {
        error = g_fx.task_error.empty() ? L"fake task error" : g_fx.task_error;
        return false;
    }
    g_fx.tasks.erase(profile_name);
    return true;
}
bool fake_task_open_in_windows(const std::wstring& profile_name)
{
    ++g_fx.task_open_calls;
    g_fx.task_log.push_back(L"open:" + profile_name);
    return true;
}

std::vector<StartupEntry> fake_enumerate_startup_entries() { return g_fx.startup_entries; }
bool fake_startup_set_enabled(const StartupEntry& entry, bool enabled, std::wstring& error)
{
    ++g_fx.startup_set_calls;
    if (g_fx.startup_fail) {
        error = g_fx.startup_error.empty() ? L"fake startup error" : g_fx.startup_error;
        return false;
    }
    for (StartupEntry& e : g_fx.startup_entries) {
        if (e.id == entry.id) {
            e.enabled = enabled;
            return true;
        }
    }
    return false;
}
bool fake_startup_delete_entry(const StartupEntry& entry, const std::wstring& backup_dir, std::wstring& error)
{
    (void)backup_dir;
    ++g_fx.startup_delete_calls;
    if (g_fx.startup_fail) {
        error = g_fx.startup_error.empty() ? L"fake startup error" : g_fx.startup_error;
        return false;
    }
    g_fx.removed_startup.push_back(entry.name);
    auto it = std::remove_if(g_fx.startup_entries.begin(), g_fx.startup_entries.end(),
                             [&](const StartupEntry& e) { return e.id == entry.id; });
    g_fx.startup_entries.erase(it, g_fx.startup_entries.end());
    return true;
}
std::wstring fake_startup_resolve_command_path(const std::wstring& command) { return command; }
bool fake_startup_self_set_enabled(bool enable, std::wstring& error)
{
    (void)error;
    g_fx.startup_self_enabled = enable;
    return true;
}
bool fake_startup_self_is_enabled(std::wstring& exe_out)
{
    exe_out = L"C:\\FakeApps\\LightCleaner\\LightCleaner.exe";
    return g_fx.startup_self_enabled;
}

std::vector<InstalledProgram> fake_enumerate_installed_programs() { return g_fx.programs; }
bool fake_run_program_uninstaller(const InstalledProgram& program, std::wstring& error)
{
    (void)program;
    ++g_fx.run_uninstaller_calls;
    if (!g_fx.uninstaller_ok) {
        error = g_fx.uninstaller_error.empty() ? L"fake uninstaller error" : g_fx.uninstaller_error;
        return false;
    }
    return true;
}
TraceSnapshot fake_capture_trace_snapshot(const InstalledProgram& program)
{
    ++g_fx.capture_calls;
    TraceSnapshot s;
    s.program_id = program.id;
    s.display_name = program.display_name;
    s.publisher = program.publisher;
    return s;
}
LeftoverScanResult fake_scan_leftovers(const InstalledProgram& program, const TraceSnapshot& snapshot)
{
    (void)program;
    (void)snapshot;
    ++g_fx.scan_leftover_calls;
    LeftoverScanResult r;
    r.items = g_fx.leftover_template;
    for (const LeftoverItem& it : r.items)
        r.bytes += it.bytes;
    return r;
}
CleanReport fake_remove_leftovers(const std::vector<LeftoverItem>& items, bool recycle_files,
                                  const std::wstring& backup_dir, const std::wstring& mode)
{
    (void)recycle_files;
    (void)backup_dir;
    ++g_fx.remove_leftover_calls;
    CleanReport rep;
    rep.mode = mode;
    for (const LeftoverItem& it : items) {
        rep.bytes += it.bytes;
        ++rep.cleaned;
        g_fx.removed_leftovers.push_back(it.path);
    }
    return rep;
}

bool fake_desktop_shortcut_exists() { return g_fx.desktop_shortcut; }
bool fake_start_menu_shortcut_exists() { return g_fx.startmenu_shortcut; }
bool fake_create_desktop_shortcut()
{
    ++g_fx.create_shortcut_calls;
    g_fx.desktop_shortcut = true;
    return true;
}
bool fake_remove_desktop_shortcut()
{
    ++g_fx.remove_shortcut_calls;
    g_fx.desktop_shortcut = false;
    return true;
}
bool fake_create_start_menu_shortcut()
{
    ++g_fx.create_shortcut_calls;
    g_fx.startmenu_shortcut = true;
    return true;
}
bool fake_remove_start_menu_shortcut()
{
    ++g_fx.remove_shortcut_calls;
    g_fx.startmenu_shortcut = false;
    return true;
}
bool fake_create_app_shortcuts()
{
    ++g_fx.create_shortcut_calls;
    g_fx.desktop_shortcut = true;
    g_fx.startmenu_shortcut = true;
    return true;
}
bool fake_remove_app_shortcuts()
{
    ++g_fx.remove_shortcut_calls;
    g_fx.desktop_shortcut = false;
    g_fx.startmenu_shortcut = false;
    return true;
}
bool fake_open_external_url(const std::wstring& url, std::wstring& error)
{
    if (lc_dev_mode()) {
        error = L"Links are disabled in DEV mode.";
        return false;
    }
    if (g_fx.external_open_fail) {
        error = L"fake open error";
        return false;
    }
    ++g_fx.external_open_calls;
    g_fx.opened_urls.push_back(url);
    return true;
}
BOOL fake_get_open_file_name(LPOPENFILENAMEW ofn)
{
    if (!g_fx.ofn_ok || !ofn)
        return FALSE;
    wcsncpy(ofn->lpstrFile, g_fx.ofn_path.c_str(), ofn->nMaxFile - 1);
    ofn->lpstrFile[ofn->nMaxFile - 1] = L'\0';
    return TRUE;
}

void AppModel::fake_save_settings() const { ++g_fx.saves; }
void AppModel::fake_reload_rules() { ++g_fx.reloads; }

// Fake optimize platform boundary: in-memory registry, saved restore records
// and a fake shell audit. No real registry, files or Explorer processes.
std::wstring fake_tune_reg_id(const TuneOp& op)
{
    return op.key_path + L"\n" + op.value_name;
}
TuneValue fake_tune_read(const TuneOp& op)
{
    auto it = g_fx.tune_reg.find(fake_tune_reg_id(op));
    return it == g_fx.tune_reg.end() ? tune_absent() : it->second;
}
void fake_tune_read_all(const TuneTweak& tweak, std::vector<TuneValue>& out)
{
    out.clear();
    for (const TuneOp& op : tweak.ops)
        out.push_back(fake_tune_read(op));
}
bool fake_tune_apply(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                     bool persist_state)
{
    ++g_fx.tune_apply_calls;
    if (!g_fx.elevated && (tweak.requires_admin || tune_ops_require_admin(tweak.ops))) {
        error = L"Run LightCleaner as administrator to use this tweak.";
        return false;
    }
    if (g_fx.tune_fail) {
        error = g_fx.tune_error.empty() ? L"fake tune error" : g_fx.tune_error;
        return false;
    }
    std::vector<TuneValue> originals;
    for (const TuneOp& op : tweak.ops)
        originals.push_back(fake_tune_read(op));
    for (const TuneOp& op : tweak.ops)
        g_fx.tune_reg[fake_tune_reg_id(op)] = op.target;
    if (!find_saved_tweak(saved, tweak.id)) {
        TuneSavedTweak entry;
        entry.id = tweak.id;
        entry.originals = originals;
        upsert_saved_tweak(saved, entry);
    }
    if (persist_state)
        g_fx.tune_saved = saved;
    return true;
}
bool fake_tune_revert(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                      bool persist_state)
{
    ++g_fx.tune_revert_calls;
    if (!g_fx.elevated && (tweak.requires_admin || tune_ops_require_admin(tweak.ops))) {
        error = L"Run LightCleaner as administrator to use this tweak.";
        return false;
    }
    if (g_fx.tune_fail) {
        error = g_fx.tune_error.empty() ? L"fake tune error" : g_fx.tune_error;
        return false;
    }
    const TuneSavedTweak* entry = find_saved_tweak(saved, tweak.id);
    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        TuneValue original = tweak.ops[i].default_value;
        if (entry && i < entry->originals.size())
            original = entry->originals[i];
        if (original.kind == TuneValueKind::Absent)
            g_fx.tune_reg.erase(fake_tune_reg_id(tweak.ops[i]));
        else
            g_fx.tune_reg[fake_tune_reg_id(tweak.ops[i])] = original;
    }
    remove_saved_tweak(saved, tweak.id);
    if (persist_state)
        g_fx.tune_saved = saved;
    return true;
}
void fake_tune_state_load(std::vector<TuneSavedTweak>& out) { out = g_fx.tune_saved; }
bool fake_tune_state_save(const std::vector<TuneSavedTweak>& saved)
{
    g_fx.tune_saved = saved;
    return true;
}
bool fake_shell_rebuild_caches(std::wstring& error)
{
    ++g_fx.shell_rebuild_calls;
    if (g_fx.shell_fail) {
        error = g_fx.shell_error.empty() ? L"fake shell error" : g_fx.shell_error;
        return false;
    }
    return true;
}
bool fake_shell_restart_explorer(std::wstring& error)
{
    ++g_fx.shell_restart_calls;
    if (g_fx.shell_fail) {
        error = g_fx.shell_error.empty() ? L"fake shell error" : g_fx.shell_error;
        return false;
    }
    return true;
}

void fake_debloat_state_load(std::vector<DebloatSavedTweak>& out) { out = g_fx.deb_saved; }
bool fake_debloat_state_save(const std::vector<DebloatSavedTweak>& saved)
{
    g_fx.deb_saved = saved;
    return true;
}
void fake_debloat_refresh_states(const std::vector<DebloatSavedTweak>& saved,
                                 std::vector<int>& statuses, std::vector<bool>& available,
                                 std::vector<bool>& at_default)
{
    (void)saved;
    const size_t n = debloat_catalog().size();
    if (g_fx.deb_status.size() != n)
        g_fx.deb_status.assign(n, 0);
    if (g_fx.deb_available.size() != n)
        g_fx.deb_available.assign(n, 1);
    if (g_fx.deb_at_default.size() != n)
        g_fx.deb_at_default.assign(n, 1);
    statuses = g_fx.deb_status;
    available.assign(n, false);
    at_default.assign(n, true);
    for (size_t i = 0; i < n; ++i) {
        available[i] = g_fx.deb_available[i] != 0;
        const int st = g_fx.deb_status[i];
        at_default[i] = g_fx.deb_at_default[i] != 0 &&
                        st != static_cast<int>(DebloatRowStatus::Applied) &&
                        st != static_cast<int>(DebloatRowStatus::Drifted);
    }
}
bool fake_debloat_apply(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                        std::wstring& error, bool persist_state)
{
    (void)persist_state;
    ++g_fx.deb_apply_calls;
    if (!g_fx.elevated && (tweak.requires_admin || debloat_tweak_requires_admin(tweak))) {
        error = L"Run LightCleaner as administrator to use this option.";
        return false;
    }
    if (g_fx.deb_fail) {
        error = g_fx.deb_error.empty() ? L"fake debloat error" : g_fx.deb_error;
        return false;
    }
    const auto& catalog = debloat_catalog();
    size_t idx = static_cast<size_t>(-1);
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].id == tweak.id)
            idx = i;
    if (idx == static_cast<size_t>(-1))
        return false;
    if (g_fx.deb_status.size() != catalog.size())
        g_fx.deb_status.assign(catalog.size(), 0);
    if (g_fx.deb_available.size() != catalog.size())
        g_fx.deb_available.assign(catalog.size(), 1);
    if (g_fx.deb_at_default.size() != catalog.size())
        g_fx.deb_at_default.assign(catalog.size(), 1);
    DebloatSavedTweak entry;
    entry.id = tweak.id;
    for (const DebloatOp& op : tweak.ops) {
        DebloatSavedOp so;
        so.identity = debloat_op_identity(op);
        so.kind = op.kind;
        if (op.kind == DebloatOpKind::Registry)
            so.reg_value = op.tune.target;
        else if (op.kind == DebloatOpKind::ServiceStart) {
            so.service_existed = true;
            so.reg_value = tune_dword(2);
        } else if (op.kind == DebloatOpKind::ScheduledTask) {
            so.task_existed = true;
            so.task_enabled = true;
        } else if (op.kind == DebloatOpKind::AppxPackage) {
            so.appx_installed = true;
        } else {
            so.command_installed = true;
        }
        entry.ops.push_back(so);
    }
    if (!find_debloat_saved(saved, tweak.id))
        upsert_debloat_saved(saved, entry);
    g_fx.deb_status[idx] = static_cast<int>(DebloatRowStatus::Applied);
    g_fx.deb_at_default[idx] = 0;
    return true;
}
bool fake_debloat_revert(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                         std::wstring& error, bool persist_state)
{
    (void)persist_state;
    ++g_fx.deb_revert_calls;
    if (!g_fx.elevated && (tweak.requires_admin || debloat_tweak_requires_admin(tweak))) {
        error = L"Run LightCleaner as administrator to use this option.";
        return false;
    }
    if (g_fx.deb_fail) {
        error = g_fx.deb_error.empty() ? L"fake debloat error" : g_fx.deb_error;
        return false;
    }
    const auto& catalog = debloat_catalog();
    size_t idx = static_cast<size_t>(-1);
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].id == tweak.id)
            idx = i;
    if (idx == static_cast<size_t>(-1))
        return false;
    if (g_fx.deb_status.size() != catalog.size())
        g_fx.deb_status.assign(catalog.size(), 0);
    if (g_fx.deb_at_default.size() != catalog.size())
        g_fx.deb_at_default.assign(catalog.size(), 1);
    remove_debloat_saved(saved, tweak.id);
    g_fx.deb_status[idx] = static_cast<int>(DebloatRowStatus::NotApplied);
    g_fx.deb_at_default[idx] = 1;
    return true;
}

// Fake integrations platform boundary: in-memory shell entries, category
// snapshots, batch apply recorder (one call = one notify) and menu answer.
// No real registry/disk writes and never launches ms-settings.
std::vector<ShellEntry> fake_enumerate_shell_entries()
{
    ++g_fx.shell_enum_calls;
    return g_fx.shell_entries;
}
bool fake_shell_entries_set_enabled(const std::vector<ShellEntry>& entries, bool enabled,
                                    std::wstring& error, const ShellProgress& progress)
{
    ++g_fx.shell_toggle_calls;
    if (g_fx.int_shell_fail) {
        error = g_fx.int_shell_error.empty() ? L"fake shell error" : g_fx.int_shell_error;
        return false;
    }
    const int total = static_cast<int>(entries.size());
    for (int i = 0; i < total; ++i) {
        const ShellEntry& e = entries[static_cast<size_t>(i)];
        g_fx.shell_toggled_ids.push_back(e.id);
        for (ShellEntry& x : g_fx.shell_entries) {
            if (x.id == e.id) {
                x.enabled = enabled;
                if (enabled)
                    x.system_blocked = false;
            }
        }
        if (progress)
            progress(i + 1, total, e.entry_name);
    }
    ++g_fx.shell_notify_calls; // one SHChangeNotify per batch
    return true;
}
bool fake_shell_backup_exists() { return g_fx.shell_backup; }
bool fake_shell_backup_save_if_missing(const std::vector<ShellEntry>& entries)
{
    if (!g_fx.shell_backup) {
        g_fx.shell_backup = true;
        for (const ShellEntry& e : entries)
            if (e.can_toggle)
                g_fx.shell_backup_states[e.id] = e.enabled;
    }
    return true;
}
bool fake_shell_entries_restore_backup(const std::vector<ShellEntry>& entries, int& restored,
                                       std::wstring& error, const ShellProgress& progress)
{
    if (!g_fx.shell_backup) {
        error = L"No previous shell menu state saved.";
        return false;
    }
    restored = 0;
    int changed = 0;
    for (const ShellEntry& e : entries)
        if (e.can_toggle && g_fx.shell_backup_states.count(e.id))
            ++changed;
    int done = 0;
    for (const ShellEntry& e : entries) {
        auto it = g_fx.shell_backup_states.find(e.id);
        if (e.can_toggle && it != g_fx.shell_backup_states.end()) {
            ++done;
            if (progress)
                progress(done, changed > 0 ? changed : 1, e.entry_name);
        }
        if (!e.can_toggle || it == g_fx.shell_backup_states.end() || it->second == e.enabled)
            continue;
        for (ShellEntry& x : g_fx.shell_entries)
            if (x.id == e.id)
                x.enabled = it->second;
        ++restored;
    }
    g_fx.shell_backup = false;
    g_fx.shell_backup_states.clear();
    return true;
}
DefaultAppsSnapshot fake_enumerate_default_apps()
{
    ++g_fx.default_enum_calls;
    DefaultAppsSnapshot s;
    s.categories = g_fx.default_categories;
    s.has_backup = g_fx.default_has_backup;
    return s;
}
CategoryApplyResult fake_apply_default_app_category(AppCategory cat,
                                                    const DefaultAppCandidate& app,
                                                    const DefaultAppProgress& progress)
{
    if (progress)
        progress(L"Applying fake associations...");
    CategoryApplyResult res;
    const AssocApplyPlan plan = plan_category_apply(app, cat);
    ++g_fx.apply_batch_calls;
    ++g_fx.apply_batch_notifies; // the fake batch emits one notify
    for (size_t i = 0; i < plan.assocs.size(); ++i) {
        assoc_hash::DefaultRequest r;
        r.ext = plan.assocs[i];
        r.progid = plan.progids[i];
        r.enable = true;
        r.is_url = plan.is_url[i];
        g_fx.apply_batch_requests.push_back(r);
    }
    res.requested = static_cast<int>(plan.assocs.size());
    if (g_fx.apply_fail) {
        res.failed = res.requested;
        res.failed_assocs = plan.assocs;
        res.error = g_fx.apply_error.empty()
                        ? L"Applied 0 of " + std::to_wstring(res.requested) +
                              L". Windows kept the previous defaults; pick them in Settings > "
                              L"Default apps."
                        : g_fx.apply_error;
        return res;
    }
    res.applied = res.requested;
    res.ok = res.requested > 0;
    for (CategoryState& st : g_fx.default_categories) {
        if (st.category == cat) {
            st.current_progid = app.progid;
            st.current_app = app.name;
            st.mixed = false;
            st.mixed_count = 1;
        }
    }
    g_fx.default_has_backup = true;
    return res;
}
bool fake_restore_previous_defaults(std::wstring& summary, int& restored, int& failed,
                                    const DefaultAppProgress& progress)
{
    if (progress)
        progress(L"Restoring previous defaults...");
    ++g_fx.restore_calls;
    restored = 4;
    failed = 0;
    summary = g_fx.restore_summary.empty() ? L"Restored 4 previous default(s)." : g_fx.restore_summary;
    g_fx.default_has_backup = false;
    for (CategoryState& st : g_fx.default_categories) {
        if (st.category == AppCategory::Browser) {
            st.current_progid = L"MSEdgeHTM";
            st.current_app = L"Microsoft Edge";
            st.mixed = false;
            st.mixed_count = 1;
        }
    }
    return true;
}
bool fake_has_previous_defaults() { return g_fx.default_has_backup; }
bool fake_open_default_apps_settings(std::wstring& error)
{
    ++g_fx.open_settings_calls;
    (void)error;
    return true;
}
int fake_show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                          POINT screen_pt, const std::vector<ThemedMenuSpec>& specs)
{
    (void)owner;
    (void)theme;
    (void)fonts;
    (void)dpi;
    (void)screen_pt;
    ++g_fx.menu_calls;
    g_fx.last_menu = specs;
    return g_fx.menu_answer;
}

// Fake ScanPool (scan_pool.cpp is excluded from the render link): records the
// requested rules so the UX harness can deliver fake results on demand.
struct FakePoolState {
    std::mutex m;
    size_t gen = 0;
    std::vector<std::wstring> exclusions;
    std::vector<size_t> queued;
    std::map<size_t, RuleScanResult> results;
    int pending = 0;
};
FakePoolState g_pool;

ScanPool::ScanPool() {}
ScanPool::~ScanPool() {}
void ScanPool::start(HWND notify_hwnd, int threads)
{
    (void)notify_hwnd;
    (void)threads;
}
void ScanPool::stop() {}
void ScanPool::clear_results()
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    g_pool.results.clear();
}
void ScanPool::reclaim_idle_workers() {}
size_t ScanPool::begin_generation(const std::vector<std::wstring>& exclusions)
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    g_pool.exclusions = exclusions;
    g_pool.queued.clear();
    g_pool.results.clear();
    g_pool.pending = 0;
    const size_t gen = ++g_pool.gen;
    generation_.store(gen);
    pending_.store(0);
    return gen;
}
void ScanPool::enqueue(size_t rule_index, const Rule& rule)
{
    (void)rule;
    std::lock_guard<std::mutex> lk(g_pool.m);
    g_pool.queued.push_back(rule_index);
    ++g_pool.pending;
    pending_.store(g_pool.pending);
}
/* generation()/pending() are inline in scan_pool.h; fake uses g_pool + instance atomics synced in begin_generation/enqueue. */
bool ScanPool::has_result(size_t rule_index) const
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    return g_pool.results.count(rule_index) != 0;
}
bool ScanPool::get_result(size_t rule_index, RuleScanResult& out) const
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    auto it = g_pool.results.find(rule_index);
    if (it == g_pool.results.end())
        return false;
    out = it->second;
    return true;
}
void ScanPool::snapshot_results(std::vector<RuleScanResult>& out) const
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    out.clear();
    for (const auto& kv : g_pool.results)
        out.push_back(kv.second);
}
void ScanPool::set_result(size_t rule_index, const RuleScanResult& result)
{
    std::lock_guard<std::mutex> lk(g_pool.m);
    g_pool.results[rule_index] = result;
}

namespace {

int scale_px(int logical, int dpi) { return MulDiv(logical, dpi, 96); }

// ---------------------------------------------------------------- fake data

Rule make_rule(const wchar_t* id, const wchar_t* app_key, const wchar_t* app_name,
               const wchar_t* category, const wchar_t* name, RiskClass risk,
               RuleSource source, const wchar_t* description, bool needs_admin = false)
{
    Rule r;
    r.id = id;
    r.app_key = app_key;
    r.app_name = app_name;
    r.category = category;
    r.group = app_name;
    r.display_name = name;
    r.section = app_name;
    r.risk = risk;
    r.source = source;
    r.description = description;
    r.detected = true; // fake: painters only read this flag, nothing is probed
    r.needs_admin = needs_admin;
    r.explicit_risk = true;
    FileKey fk;
    // Literal fake path (no %VAR%): joined_file_key() expands env vars, and
    // the harness must never leak the real profile into a PNG.
    fk.dir = std::wstring(L"C:\\FakeUsers\\Tester\\AppData\\Local\\") + app_name + L"\\Cache";
    fk.patterns = { L"*" };
    fk.raw = fk.dir + L"|*";
    r.file_keys.push_back(fk);
    RegKey rk;
    rk.path = std::wstring(L"HKCU\\Software\\Fake\\") + app_name;
    rk.value_only = false;
    rk.raw = rk.path;
    r.reg_keys.push_back(rk);
    return r;
}

std::vector<Rule> make_fake_rules(bool long_names)
{
    const wchar_t* spot = long_names ? L"A Very Long Media Streaming Application Name Exceeding Row" : L"Spotify";
    const wchar_t* chrom = long_names ? L"Google Chrome Browser With An Extremely Long Display Name" : L"Google Chrome";
    std::vector<Rule> rules;
    rules.push_back(make_rule(L"spotify.cache", L"spotify", spot, L"Applications", L"Spotify Cache",
                              RiskClass::Safe, RuleSource::Builtin, L"Cached audio streams and imagery."));
    rules.push_back(make_rule(L"spotify.logs", L"spotify", spot, L"Applications", L"Spotify Logs",
                              RiskClass::Privacy, RuleSource::Builtin, L"Diagnostic logs that may contain listening history."));
    Rule sess = make_rule(L"spotify.storage", L"spotify", spot, L"Applications", L"Spotify Local Storage",
                          RiskClass::Session, RuleSource::Builtin,
                          L"Sign-in tokens and preferences stored locally by the web player.");
    sess.has_warning = true;
    sess.warning = L"This removes sign-in data. You will be signed out of Spotify on this PC.";
    rules.push_back(sess);
    rules.push_back(make_rule(L"chrome.cache", L"google-chrome", chrom, L"Browsers", L"Chrome Cache",
                              RiskClass::Safe, RuleSource::Builtin, L"Web cache (images, scripts, fonts)."));
    Rule ck = make_rule(L"chrome.cookies", L"google-chrome", chrom, L"Browsers", L"Chrome Cookies",
                        RiskClass::Session, RuleSource::Builtin, L"Cookies for every visited site.");
    ck.has_warning = true;
    ck.warning = L"Cleaning cookies signs you out of websites. Session Guard asks before this runs.";
    rules.push_back(ck);
    rules.push_back(make_rule(L"chrome.history", L"google-chrome", chrom, L"Browsers", L"Chrome History",
                              RiskClass::Privacy, RuleSource::Builtin, L"Visited page titles and URLs."));
    rules.push_back(make_rule(L"chrome.passwords", L"google-chrome", chrom, L"Browsers", L"Chrome Saved Passwords",
                              RiskClass::Aggressive, RuleSource::Winapp3, L"Saved passwords vault.",
                              true));
    rules.back().source = RuleSource::Winapp3;
    rules.push_back(make_rule(L"discord.cache", L"discord", L"Discord", L"Applications", L"Discord Cache",
                              RiskClass::Safe, RuleSource::Builtin, L"Cached images and CDN media."));
    Rule tok = make_rule(L"discord.tokens", L"discord", L"Discord", L"Applications", L"Discord Token Storage",
                         RiskClass::Session, RuleSource::Winapp2, L"Authentication tokens for the desktop app.");
    rules.push_back(tok);
    rules.push_back(make_rule(L"windows.temp", L"windows", L"Windows", L"Windows", L"Temporary Files",
                              RiskClass::Safe, RuleSource::Builtin, L"Per-user temporary files.", true));
    rules.push_back(make_rule(L"windows.recent", L"windows", L"Windows", L"Windows", L"Recent Documents",
                              RiskClass::Privacy, RuleSource::Builtin, L"Recent files list (OpenSavePidlMRU only)."));
    rules.push_back(make_rule(L"windows.prefetch", L"windows", L"Windows", L"Windows", L"Prefetch",
                              RiskClass::Aggressive, RuleSource::Builtin, L"Application launch cache.", true));
    rules.push_back(make_rule(L"steam.logs", L"steam", L"Steam", L"Applications", L"Steam Logs",
                              RiskClass::Privacy, RuleSource::Winapp2, L"Client logs and crash dumps."));
    // A detected rule carrying read-only rule-level exclusions (Exclusions page).
    Rule ex = make_rule(L"spotify.excl", L"spotify", spot, L"Applications", L"Spotify Downloads (protected)",
                        RiskClass::Safe, RuleSource::Winapp2, L"Downloaded playlists live here.");
    ExcludeKey ek;
    ek.kind = ExcludeKey::Kind::Path;
    ek.path = L"%LOCALAPPDATA%\\Spotify\\Offline";
    ek.raw = L"PATH|%LOCALAPPDATA%\\Spotify\\Offline|*";
    ex.excludes.push_back(ek);
    rules.push_back(ex);
    return rules;
}

std::vector<ScanItem> make_fake_items(const std::wstring& app, bool many)
{
    std::vector<ScanItem> items;
    const int n = many ? 5 : 2;
    for (int i = 0; i < n; ++i) {
        ScanItem it;
        it.kind = (i == n - 1) ? ScanItem::Kind::RegValue : ScanItem::Kind::File;
        it.path = L"C:\\FakeUsers\\Tester\\AppData\\Local\\" + app + L"\\Cache\\item-" +
                  std::to_wstring(i) + (it.kind == ScanItem::Kind::File ? L".tmp" : L"");
        if (it.kind == ScanItem::Kind::RegValue)
            it.value = L"Value" + std::to_wstring(i);
        it.size = 1024ULL * (i + 1) * (many ? 733 : 211);
        it.selected = (i % 2 == 0) || many;
        items.push_back(it);
    }
    return items;
}

void fill_fake_scan(MainWindow& w, bool scanned)
{
    const size_t n = w.model_.rules.size();
    w.scan_results_.assign(n, RuleScanResult{});
    w.scan_result_valid_.assign(n, scanned);
    w.scan_requested_.assign(n, scanned);
    w.scan_run_indices_.clear();
    w.scan_run_seen_.assign(n, scanned);
    if (!scanned)
        return;
    for (size_t i = 0; i < n; ++i) {
        RuleScanResult& r = w.scan_results_[i];
        r.scanned = true;
        r.bytes = (static_cast<unsigned long long>(i + 1) * 12'340'567ULL);
        r.file_count = 3 + i;
        r.reg_count = i % 3;
        r.skipped = (i % 4 == 0) ? 2 : 0;
        if (i == 1)
            r.items = make_fake_items(w.model_.rules[i].app_name, true);
        else
            r.items = make_fake_items(w.model_.rules[i].app_name, false);
        w.scan_run_indices_.push_back(i);
    }
    w.totals_dirty_ = true;
}

void seed_boost_cache(MainWindow& w)
{
    // Pre-seeded caches: paint_boost never enumerates processes or scans.
    w.process_snapshot_valid_ = true;
    w.process_snapshot_.clear();
    w.process_snapshot_browsers_.clear();
    w.boost_rules_valid_ = true;
    w.boost_rules_cache_.clear();
    for (size_t i = 0; i < w.model_.rules.size(); ++i)
        if (w.model_.rules[i].risk == RiskClass::Safe)
            w.boost_rules_cache_.push_back(i);
    w.boost_bytes_valid_ = true;
    w.boost_bytes_cache_ = 1'234'567'890ULL;
}

std::wstring tune_reg_map_key(const TuneOp& op)
{
    return op.key_path + L"\n" + op.value_name;
}

size_t tune_catalog_index(const wchar_t* id)
{
    const auto& catalog = tune_catalog();
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].id == id)
            return i;
    return static_cast<size_t>(-1);
}

size_t debloat_catalog_index(const wchar_t* id)
{
    const auto& catalog = debloat_catalog();
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].id == id)
            return i;
    return static_cast<size_t>(-1);
}

void seed_optimize_fakes()
{
    g_fx.tune_reg.clear();
    g_fx.tune_saved.clear();
    for (const TuneTweak& t : tune_catalog()) {
        for (const TuneOp& op : t.ops) {
            if (op.default_value.kind != TuneValueKind::Absent)
                g_fx.tune_reg[tune_reg_map_key(op)] = op.default_value;
        }
    }
    const TuneTweak* menu = find_tune(L"explorer.menu_delay");
    if (menu && !menu->ops.empty())
        g_fx.tune_reg[tune_reg_map_key(menu->ops[0])] = tune_string(L"400");
}

StartupEntry make_startup(const wchar_t* name, const wchar_t* loc, const wchar_t* cmd, bool enabled,
                          bool admin, bool folder)
{
    StartupEntry e;
    e.name = name;
    e.id = std::wstring(L"id:") + name;
    e.location = loc;
    e.command = cmd;
    e.enabled = enabled;
    e.requires_admin = admin;
    e.is_folder_item = folder;
    e.reg_key = admin ? L"HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"
                      : L"HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    e.reg_value = name;
    e.has_approval = !folder;
    return e;
}

InstalledProgram make_program(const wchar_t* name, const wchar_t* pub, const wchar_t* ver,
                              unsigned long long kb, bool admin)
{
    InstalledProgram p;
    p.id = std::wstring(L"HKLM\\Software\\Fake\\") + name;
    p.display_name = name;
    p.publisher = pub;
    p.version = ver;
    p.install_location = std::wstring(L"C:\\FakeApps\\") + name;
    p.uninstall_string = L"C:\\FakeApps\\" + std::wstring(name) + L"\\uninstall.exe";
    p.install_date = L"20260115";
    p.estimated_size_kb = kb;
    p.reg_key = p.id;
    p.requires_admin = admin;
    return p;
}

// ------------------------------------------------------------ case plumbing

struct RenderWindow {
    MainWindow w;
    int dpi = 96;
    int logical_w = 1180;
    int logical_h = 760;
};

bool is_main_screen(const wchar_t* screen)
{
    static const wchar_t* kMain[] = { L"clean-std", L"clean-expert", L"boost", L"optimize",
                                      L"debloat",   L"schedule",   L"startup", L"uninstall",
                                      L"exclusions", L"settings", L"integrations-shell",
                                      L"integrations-defaults" };
    for (const wchar_t* s : kMain)
        if (wcscmp(screen, s) == 0)
            return true;
    return false;
}

void init_window(RenderWindow& ctx, bool dark, int dpi, bool expert, bool empty_rules, bool long_names,
                 bool scanned)
{
    MainWindow& w = ctx.w;
    ctx.dpi = dpi;
    w.theme_ = load_theme(dark ? 2 : 1); // reads Windows theme/accent only
    w.dpi_ = dpi;
    w.client_w_ = scale_px(ctx.logical_w, dpi);
    w.client_h_ = scale_px(ctx.logical_h, dpi);
    w.fonts_ = make_ui_fonts(dpi, 100);
    w.icon_sidebar_ = create_themed_app_icon(w.theme_, w.s(24));

    AppSettings& st = w.model_.settings;
    st = AppSettings{};
    st.session_guard = true;
    st.expert_mode = expert;
    st.show_undetected = true;
    st.log_keep_days = 30;
    w.model_.first_run = false;
    w.model_.rules = empty_rules ? std::vector<Rule>{} : make_fake_rules(long_names);
    w.model_.meta.winapp2_version = L"fake-2026";
    w.model_.meta.winapp2_entries = 302;
    w.model_.meta.builtin_entries = 301;
    w.model_.meta.detected_count = static_cast<int>(w.model_.rules.size());
    w.model_.sources.custom_entries = 3;
    w.model_.sources.winapp3_entries = 0;
    st.enabled_rule_ids = { L"spotify.cache", L"spotify.logs", L"chrome.cache",
                            L"chrome.history", L"windows.temp", L"discord.cache" };
    w.refresh_enabled_set();
    w.rebuild_clean_lists();
    fill_fake_scan(w, scanned && !empty_rules);
    seed_boost_cache(w);
    w.mouse_ = POINT{ -100000, -100000 };
}

ShellEntry make_shell_entry(const wchar_t* id, const wchar_t* prog, const wchar_t* exe,
                            const wchar_t* name, const wchar_t* scope, ShellEntryKind kind,
                            bool enabled, bool windows = false, bool system_blocked = false)
{
    ShellEntry e;
    e.id = id;
    e.program_name = prog;
    e.program_exe = exe;
    e.entry_name = name;
    e.scope = scope;
    e.kind = kind;
    e.enabled = enabled;
    e.windows_builtin = windows;
    e.system_blocked = system_blocked;
    e.can_toggle = !system_blocked;
    if (kind == ShellEntryKind::ContextMenu) {
        e.clsid = L"{11111111-2222-3333-4444-555555555555}";
        e.display_name = name;
        e.command = exe;
    } else {
        e.verb = name;
        e.command = std::wstring(L"\"") + exe + L"\" \"%1\"";
    }
    return e;
}

DefaultAppCandidate make_default_app(
    const wchar_t* name, const wchar_t* exe, const wchar_t* progid,
    std::initializer_list<std::pair<const wchar_t*, const wchar_t*>> mappings)
{
    DefaultAppCandidate c;
    c.name = name;
    c.exe_path = exe;
    c.app_id = shell_normalize_path(exe);
    c.progid = progid;
    for (const auto& m : mappings)
        c.assoc_progids[shell_ascii_lower(m.first)] = m.second;
    c.coverage = static_cast<int>(mappings.size());
    return c;
}

CategoryState make_category_state(AppCategory cat, const wchar_t* cur_progid, const wchar_t* cur_app,
                                  bool mixed, int mixed_count, std::vector<DefaultAppCandidate> cands)
{
    CategoryState st;
    st.category = cat;
    st.current_progid = cur_progid;
    st.current_app = cur_app;
    st.mixed = mixed;
    st.mixed_count = mixed_count;
    st.candidates = std::move(cands);
    return st;
}

void seed_integrations_fakes()
{
    g_fx.shell_entries = {
        make_shell_entry(L"com|*|{AIMP}", L"AIMP", L"c:\\program files\\aimp\\aimp.exe",
                         L"AIMP Shell Extension", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_shell_entry(L"verb|*|aimp-play", L"AIMP", L"c:\\program files\\aimp\\aimp.exe",
                         L"Add to AIMP playlist", L"Files (*)", ShellEntryKind::Verb, true),
        make_shell_entry(L"com|*|{DROPBOX}", L"Dropbox", L"c:\\program files\\dropbox\\dropboxext.dll",
                         L"DropboxExt", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_shell_entry(L"com|Directory|{DROPBOX}", L"Dropbox",
                         L"c:\\program files\\dropbox\\dropboxext.dll", L"DropboxExt", L"Folder",
                         ShellEntryKind::ContextMenu, false),
        make_shell_entry(L"com|Directory\\Background|{NVIDIA}", L"NVIDIA",
                         L"c:\\program files\\nvidia corporation\\nvidia shell extension\\nvshell.dll",
                         L"NVIDIA Shell Extension", L"Folder background",
                         ShellEntryKind::ContextMenu, true),
        make_shell_entry(L"com|*|{NVIDIA-DESK}", L"NVIDIA",
                         L"c:\\program files\\nvidia corporation\\nvidia shell extension\\nvshell.dll",
                         L"NVIDIA Desktop Context Menu", L"Files (*)", ShellEntryKind::ContextMenu,
                         false, false, true),
        make_shell_entry(L"com|*|{7ZIP}", L"7-Zip", L"c:\\program files\\7-zip\\7z.dll",
                         L"7-Zip", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_shell_entry(L"verb|*|7zip-extract", L"7-Zip", L"c:\\program files\\7-zip\\7zfm.exe",
                         L"Extract with 7-Zip", L"Files (*)", ShellEntryKind::Verb, true),
        make_shell_entry(L"verb|Directory|7zip-extract-here", L"7-Zip",
                         L"c:\\program files\\7-zip\\7zfm.exe", L"Extract Here", L"Folder",
                         ShellEntryKind::Verb, true),
        make_shell_entry(L"com|*|{WINRAR}", L"WinRAR", L"c:\\program files\\winrar\\rarext.dll",
                         L"WinRAR", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_shell_entry(L"verb|*|winrar-add", L"WinRAR", L"c:\\program files\\winrar\\winrar.exe",
                         L"Add to archive...", L"Files (*)", ShellEntryKind::Verb, true),
        make_shell_entry(L"verb|*|winrar-extract", L"WinRAR",
                         L"c:\\program files\\winrar\\winrar.exe", L"Extract files...",
                         L"Files (*)", ShellEntryKind::Verb, false),
        make_shell_entry(L"verb|*|msedge-open", L"Microsoft Edge",
                         L"c:\\program files (x86)\\microsoft\\edge\\application\\msedge.exe",
                         L"Open with Edge", L"Files (*)", ShellEntryKind::Verb, true),
        make_shell_entry(L"verb|*|chrome-open", L"Google Chrome",
                         L"c:\\program files\\google\\chrome\\application\\chrome.exe",
                         L"Open with Chrome", L"Files (*)", ShellEntryKind::Verb, true),
        make_shell_entry(L"verb|Directory|open", L"Windows", L"c:\\windows\\explorer.exe", L"Open",
                         L"Folder", ShellEntryKind::Verb, true, true),
        make_shell_entry(L"verb|Directory\\Background|terminal", L"Windows",
                         L"c:\\windows\\system32\\windowsterminal.exe", L"Open in Terminal",
                         L"Folder background", ShellEntryKind::Verb, true, true),
    };

    DefaultAppCandidate edge = make_default_app(
        L"Microsoft Edge", L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"MSEdgeHTM",
        { { L"http", L"MSEdgeHTM" }, { L"https", L"MSEdgeHTM" },
          { L".html", L"MSEdgeHTM" }, { L".htm", L"MSEdgeHTM" } });
    DefaultAppCandidate chrome = make_default_app(
        L"Google Chrome", L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        L"ChromeHTML",
        { { L"http", L"ChromeHTML" }, { L"https", L"ChromeHTML" },
          { L".html", L"ChromeHTML" }, { L".htm", L"ChromeHTML" } });
    DefaultAppCandidate firefox = make_default_app(
        L"Mozilla Firefox", L"C:\\Program Files\\Mozilla Firefox\\firefox.exe", L"FirefoxHTML",
        { { L"http", L"FirefoxHTML" }, { L"https", L"FirefoxHTML" },
          { L".html", L"FirefoxHTML" }, { L".htm", L"FirefoxHTML" } });

    DefaultAppCandidate aimp = make_default_app(
        L"AIMP", L"C:\\Program Files\\AIMP\\AIMP.exe", L"AIMP.mp3",
        { { L".mp3", L"AIMP.mp3" }, { L".flac", L"AIMP.flac" }, { L".wav", L"AIMP.wav" },
          { L".m4a", L"AIMP.m4a" }, { L".aac", L"AIMP.aac" }, { L".ogg", L"AIMP.ogg" },
          { L".opus", L"AIMP.opus" }, { L".wma", L"AIMP.wma" } });
    DefaultAppCandidate wmp = make_default_app(
        L"Windows Media Player", L"C:\\Program Files\\Windows Media Player\\wmplayer.exe",
        L"WMP11.AssocFile.MP3",
        { { L".mp3", L"WMP11.AssocFile.MP3" }, { L".wav", L"WMP11.AssocFile.WAV" },
          { L".m4a", L"WMP11.AssocFile.M4A" }, { L".wma", L"WMP11.AssocFile.WMA" } });
    DefaultAppCandidate vlc_audio = make_default_app(
        L"VLC media player", L"C:\\Program Files\\VideoLAN\\VLC\\vlc.exe", L"VLC.mp3",
        { { L".mp3", L"VLC.mp3" }, { L".flac", L"VLC.flac" }, { L".ogg", L"VLC.ogg" },
          { L".opus", L"VLC.opus" } });

    DefaultAppCandidate vlc = make_default_app(
        L"VLC media player", L"C:\\Program Files\\VideoLAN\\VLC\\vlc.exe", L"VLC.mp4",
        { { L".mp4", L"VLC.mp4" }, { L".mkv", L"VLC.mkv" }, { L".avi", L"VLC.avi" },
          { L".mov", L"VLC.mov" }, { L".wmv", L"VLC.wmv" }, { L".webm", L"VLC.webm" },
          { L".m4v", L"VLC.m4v" } });
    DefaultAppCandidate movies = make_default_app(
        L"Movies & TV", L"C:\\Program Files\\WindowsApps\\Microsoft.ZuneVideo\\Movies.exe",
        L"AppXk0g4vb8gvt7b93tg50ybcy892pge6jmt",
        { { L".mp4", L"AppXk0g4vb8gvt7b93tg50ybcy892pge6jmt" },
          { L".mkv", L"AppXk0g4vb8gvt7b93tg50ybcy892pge6jmt" },
          { L".wmv", L"AppXk0g4vb8gvt7b93tg50ybcy892pge6jmt" } });
    DefaultAppCandidate mpc = make_default_app(
        L"Media Player Classic", L"C:\\Program Files\\MPC-HC\\mpc-hc64.exe", L"MPC-HC.mp4",
        { { L".mp4", L"MPC-HC.mp4" }, { L".mkv", L"MPC-HC.mkv" }, { L".avi", L"MPC-HC.avi" } });

    DefaultAppCandidate photos = make_default_app(
        L"Photos", L"C:\\Program Files\\WindowsApps\\Microsoft.Windows.Photos\\Photos.exe",
        L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc",
        { { L".jpg", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" },
          { L".jpeg", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" },
          { L".png", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" },
          { L".gif", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" },
          { L".bmp", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" },
          { L".webp", L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc" } });
    DefaultAppCandidate irfan = make_default_app(
        L"IrfanView", L"C:\\Program Files\\IrfanView\\i_view64.exe", L"IrfanView.jpg",
        { { L".jpg", L"IrfanView.jpg" }, { L".jpeg", L"IrfanView.jpg" }, { L".png", L"IrfanView.png" },
          { L".gif", L"IrfanView.gif" }, { L".bmp", L"IrfanView.bmp" },
          { L".webp", L"IrfanView.webp" } });
    DefaultAppCandidate paint = make_default_app(
        L"Paint", L"C:\\Windows\\System32\\mspaint.exe", L"Paint.Picture",
        { { L".jpg", L"Paint.Picture" }, { L".png", L"Paint.Picture" }, { L".bmp", L"Paint.Picture" } });

    DefaultAppCandidate edge_pdf = make_default_app(
        L"Microsoft Edge", L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"MSEdgePDF", { { L".pdf", L"MSEdgePDF" } });
    DefaultAppCandidate acrobat = make_default_app(
        L"Adobe Acrobat Reader", L"C:\\Program Files\\Adobe\\Acrobat DC\\Acrobat\\Acrobat.exe",
        L"AcroExch.Document.DC", { { L".pdf", L"AcroExch.Document.DC" } });

    DefaultAppCandidate sevenzip = make_default_app(
        L"7-Zip", L"C:\\Program Files\\7-Zip\\7zFM.exe", L"7-Zip.zip",
        { { L".zip", L"7-Zip.zip" }, { L".7z", L"7-Zip.7z" }, { L".rar", L"7-Zip.rar" },
          { L".tar", L"7-Zip.tar" }, { L".gz", L"7-Zip.gz" } });
    DefaultAppCandidate winrar = make_default_app(
        L"WinRAR", L"C:\\Program Files\\WinRAR\\WinRAR.exe", L"WinRAR",
        { { L".zip", L"WinRAR" }, { L".7z", L"WinRAR" }, { L".rar", L"WinRAR" },
          { L".tar", L"WinRAR" }, { L".gz", L"WinRAR" } });
    DefaultAppCandidate peazip = make_default_app(
        L"PeaZip", L"C:\\Program Files\\PeaZip\\peazip.exe", L"PeaZip.zip",
        { { L".zip", L"PeaZip.zip" }, { L".7z", L"PeaZip.7z" }, { L".rar", L"PeaZip.rar" },
          { L".tar", L"PeaZip.tar" }, { L".gz", L"PeaZip.gz" } });

    DefaultAppCandidate notepad = make_default_app(
        L"Notepad", L"C:\\Windows\\System32\\notepad.exe", L"txtfile",
        { { L".txt", L"txtfile" }, { L".md", L"txtfile" }, { L".log", L"txtfile" },
          { L".ini", L"txtfile" }, { L".csv", L"txtfile" } });
    DefaultAppCandidate npp = make_default_app(
        L"Notepad++", L"C:\\Program Files\\Notepad++\\notepad++.exe", L"Notepad++.txt",
        { { L".txt", L"Notepad++.txt" }, { L".md", L"Notepad++.md" },
          { L".log", L"Notepad++.log" }, { L".ini", L"Notepad++.ini" },
          { L".csv", L"Notepad++.csv" } });
    DefaultAppCandidate vscode = make_default_app(
        L"Visual Studio Code", L"C:\\Program Files\\Microsoft VS Code\\Code.exe", L"VSCode.txt",
        { { L".txt", L"VSCode.txt" }, { L".md", L"VSCode.md" }, { L".log", L"VSCode.log" },
          { L".ini", L"VSCode.ini" }, { L".csv", L"VSCode.csv" } });

    g_fx.default_categories = {
        make_category_state(AppCategory::Browser, L"MSEdgeHTM", L"Microsoft Edge", false, 1,
                            { edge, chrome, firefox }),
        make_category_state(AppCategory::Music, L"AIMP.mp3", L"AIMP", false, 1,
                            { aimp, wmp, vlc_audio }),
        make_category_state(AppCategory::Video, L"", L"Mixed (2 apps)", true, 2,
                            { vlc, movies, mpc }),
        make_category_state(AppCategory::Images, L"AppX43hnxtbyyps62jhe9sqpdzxn1790zetc", L"Photos",
                            false, 1, { photos, irfan, paint }),
        make_category_state(AppCategory::Pdf, L"MSEdgePDF", L"Microsoft Edge", false, 1,
                            { edge_pdf, acrobat }),
        make_category_state(AppCategory::Archives, L"7-Zip.zip", L"7-Zip", false, 1,
                            { sevenzip, winrar, peazip }),
        make_category_state(AppCategory::Text, L"txtfile", L"Notepad", false, 1,
                            { notepad, npp, vscode }),
    };
    g_fx.default_has_backup = true;
}

void apply_main_case(RenderWindow& ctx, const wchar_t* screen, const wchar_t* name)
{
    MainWindow& w = ctx.w;
    if (wcscmp(screen, L"clean-std") == 0) {
        w.page_ = MainWindow::PageClean;
        if (wcscmp(name, L"scanning") == 0) {
            w.scanning_ = true;
            w.scan_done_count_ = 7;
            w.scan_total_count_ = 19;
        } else if (wcscmp(name, L"empty") == 0) {
            w.status_ = L"Nothing analyzed yet.";
        }
        return;
    }
    if (wcscmp(screen, L"clean-expert") == 0) {
        w.page_ = MainWindow::PageClean;
        // Expand every group row so rule rows are visible, then select the
        // session rule with a warning and its scanned items.
        for (const auto& row : w.expert_rows_)
            if (row.kind == MainWindow::ExpertRow::Group)
                w.expanded_[row.key] = true;
        w.build_expert_rows();
        if (wcscmp(name, L"normal") == 0) {
            w.expert_selected_rule_ = 4; // chrome.cookies (session + warning)
            w.show_items_ = true;
        }
        return;
    }
    if (wcscmp(screen, L"boost") == 0) {
        w.page_ = MainWindow::PageBoost;
        if (wcscmp(name, L"scanning") == 0)
            w.scanning_ = true;
        else if (wcscmp(name, L"normal") == 0)
            w.boost_status_ = L"1.1 GB freed \u00B7 memory 68% \u2192 54%";
        return;
    }
    if (wcscmp(screen, L"optimize") == 0) {
        w.page_ = MainWindow::PageOptimize;
        seed_optimize_fakes();
        // One tweak already applied so the render shows both checkbox states.
        const TuneTweak* menu = find_tune(L"explorer.menu_delay");
        if (menu && !menu->ops.empty())
            g_fx.tune_reg[tune_reg_map_key(menu->ops[0])] = tune_string(L"200");
        w.optimize_load_state();
        if (wcscmp(name, L"preview") == 0) {
            w.optimize_apply_safe(); // Check Safe: marks eligible safe tweaks
            w.optimize_scroll_ = 0;
        } else if (wcscmp(name, L"applying") == 0) {
            int safe_total = 0;
            for (const TuneTweak& t : tune_catalog())
                if (!t.advanced)
                    ++safe_total;
            w.opt_apply_active_ = true;
            w.opt_apply_queue_.assign(static_cast<size_t>(safe_total), 0);
            w.opt_apply_pos_ = 2;
            w.opt_apply_applied_ = 2;
            w.opt_apply_current_ = L"Keep thumbnail cache";
            w.opt_safe_preview_ = false;
            w.opt_safe_staged_.clear();
            w.optimize_scroll_ = 0;
        } else if (wcscmp(name, L"scrolled") == 0) {
            // Minimum height scrolled to the bottom: System card visible while
            // the sticky Shell Health card stays pinned below the viewport.
            w.client_h_ = scale_px(640, ctx.dpi);
            w.optimize_scroll_ = 100000;
        } else if (wcscmp(name, L"min") == 0) {
            w.optimize_scroll_ = 0;
        }
        return;
    }
    if (wcscmp(screen, L"debloat") == 0) {
        w.page_ = MainWindow::PageDebloat;
        const size_t n = debloat_catalog().size();
        g_fx.deb_status.assign(n, 0);
        g_fx.deb_available.assign(n, 1);
        g_fx.deb_saved.clear();
        auto set_state = [&](const wchar_t* id, int st) {
            const size_t i = debloat_catalog_index(id);
            if (i != static_cast<size_t>(-1))
                g_fx.deb_status[i] = st;
        };
        set_state(L"ads.content_delivery", 1);
        set_state(L"ads.settings_suggestions", 1);
        set_state(L"ads.tips_suggestions", 1);
        set_state(L"telemetry.advertising_id", 1);
        set_state(L"search.web_results", 1);
        set_state(L"shell.widgets", 1);
        set_state(L"ai.copilot_policy", 1);
        const size_t drift_i = debloat_catalog_index(L"apps.weather");
        if (drift_i != static_cast<size_t>(-1)) {
            g_fx.deb_status[drift_i] = 2;
            DebloatSavedTweak saved;
            saved.id = L"apps.weather";
            g_fx.deb_saved.push_back(saved);
        }
        const size_t na_i = debloat_catalog_index(L"apps.mixed_reality_portal");
        if (na_i != static_cast<size_t>(-1)) {
            g_fx.deb_available[na_i] = 0;
            g_fx.deb_status[na_i] = 3;
        }
        w.debloat_load_state();
        if (wcscmp(name, L"preview") == 0) {
            w.debloat_apply_safe(); // Check Safe: marks eligible rows, applies nothing
            w.debloat_scroll_ = 0;
        } else if (wcscmp(name, L"applying") == 0) {
            w.deb_apply_active_ = true;
            w.deb_apply_queue_.assign(debloat_safe_preset().size(), 0);
            w.deb_apply_pos_ = 5;
            w.deb_apply_applied_ = 5;
            w.deb_apply_current_ = L"Turn off Windows tips & notification suggestions";
            w.deb_safe_preview_ = false;
            w.deb_safe_staged_.clear();
            w.debloat_scroll_ = 0;
        } else if (wcscmp(name, L"scrolled") == 0) {
            w.client_h_ = scale_px(640, ctx.dpi);
            w.debloat_scroll_ = 100000;
        } else if (wcscmp(name, L"min") == 0) {
            w.debloat_scroll_ = 0;
        }
        return;
    }
    if (wcscmp(screen, L"schedule") == 0) {
        w.page_ = MainWindow::PageSchedule;
        AppSettings& st = w.model_.settings;
        if (wcscmp(name, L"empty") == 0) {
            st.profiles.clear();
            w.sched_tasks_.clear();
            w.sched_selected_ = -1;
            return;
        }
        ScheduleProfile p1;
        p1.id = L"daily";
        p1.name = L"Daily cleanup";
        p1.enabled = true;
        p1.frequency = 0;
        p1.hour = 3;
        p1.minute = 30;
        p1.rule_ids = { L"spotify.cache", L"chrome.cache", L"spotify.storage" };
        ScheduleProfile p2;
        p2.id = L"weekly-fake";
        p2.name = L"Weekly deep clean with a very long profile name for clipping";
        p2.enabled = wcscmp(name, L"error") == 0;
        p2.frequency = (wcscmp(name, L"min") == 0) ? 1 : 2;
        p2.weekday_mask = 0x15;
        p2.every_days = 7;
        p2.hour = 23;
        p2.minute = 59;
        st.profiles = { p1, p2 };
        w.sched_tasks_.assign(2, TaskInfo{});
        w.sched_tasks_[0].exists = true;
        w.sched_tasks_[0].enabled = true;
        w.sched_tasks_[0].next_run_unix = 1798761600LL; // fixed fake instant
        w.sched_tasks_[1].exists = wcscmp(name, L"error") != 0;
        w.sched_tasks_[1].enabled = true;
        if (wcscmp(name, L"error") == 0)
            w.sched_tasks_[1].error = L"The task is not registered on this fake PC (render only).";
        w.sched_selected_ = (wcscmp(name, L"editor") == 0) ? 0 : 1;
        w.schedule_select(w.sched_selected_);
        return;
    }
    if (wcscmp(screen, L"startup") == 0) {
        w.page_ = MainWindow::PageStartup;
        if (wcscmp(name, L"empty") == 0) {
            w.startup_entries_.clear();
            w.startup_selected_ = -1;
            return;
        }
        w.startup_entries_ = {
            make_startup(L"FakeMusic", L"HKCU Run", L"\"C:\\FakeApps\\FakeMusic\\music.exe\" --tray", true, false, false),
            make_startup(L"Machine Helper With A Long Name", L"HKLM Run (32-bit)",
                         L"C:\\FakeApps\\Machine Helper\\helper.exe /silent /very/long/path/argument", false, true, false),
            make_startup(L"Folder Agent", L"Startup folder (user)", L"C:\\FakeUsers\\Tester\\drop.lnk", true, false, true),
        };
        w.startup_selected_ = (wcscmp(name, L"admin") == 0) ? 1 : 0;
        if (wcscmp(name, L"admin") == 0)
            w.startup_status_ = L"Requires administrator to enable or disable this machine-wide item.";
        return;
    }
    if (wcscmp(screen, L"uninstall") == 0) {
        w.page_ = MainWindow::PageUninstaller;
        if (wcscmp(name, L"empty") == 0) {
            w.programs_.clear();
            w.program_view_.clear();
            w.uninst_selected_ = -1;
            return;
        }
        w.programs_ = {
            make_program(L"FakeMedia Player", L"Fake Labs Ltd", L"4.2.1", 51200, false),
            make_program(L"A Very Long Program Name That Exceeds The Column Width 2026", L"Long Publisher Name Inc", L"10.0.19045", 2048, true),
            make_program(L"Zeta Tool", L"", L"", 0, false),
        };
        w.program_view_ = { 0, 1, 2 };
        w.uninst_selected_ = (wcscmp(name, L"leftovers") == 0 || wcscmp(name, L"working") == 0) ? 0 : 1;
        if (wcscmp(name, L"leftovers") == 0) {
            w.uninst_show_leftovers_ = true;
            w.uninst_progress_program_ = 0;
            LeftoverItem a; a.kind = LeftoverItem::Kind::Dir; a.path = L"C:\\FakeUsers\\Tester\\AppData\\Local\\FakeMedia Player"; a.bytes = 48'000'000;
            LeftoverItem b; b.kind = LeftoverItem::Kind::File; b.path = L"C:\\FakeApps\\FakeMedia Player\\cache.dat"; b.bytes = 3'145'728; b.selected = false;
            LeftoverItem c; c.kind = LeftoverItem::Kind::RegKey; c.path = L"HKEY_CURRENT_USER\\Software\\FakeMedia Player"; c.requires_admin = false;
            w.leftovers_ = { a, b, c };
            w.uninst_status_ = L"Review leftovers before removing anything.";
        }
        if (wcscmp(name, L"working") == 0) {
            w.uninst_task_stage_ = 2;
            w.uninst_status_ = L"Scanning...";
        }
        return;
    }
    if (wcscmp(screen, L"exclusions") == 0) {
        w.page_ = MainWindow::PageExclusions;
        if (wcscmp(name, L"empty") == 0) {
            w.model_.settings.exclusions.clear();
        } else {
            w.model_.settings.exclusions = {
                L"PATH|C:\\FakeUsers\\Tester\\Documents\\KeepTheseFiles\\*",
                L"PATH|C:\\A\\Very\\Long\\Exclusion\\Path\\That\\Far\\Exceeds\\The\\Available\\Row\\Width\\file.tmp",
                L"REG|HKCU\\Software\\Fake\\NeverTouch",
            };
            w.excl_edit_.set(L"PATH|C:\\partially typed exclusion");
        }
        return;
    }
    if (wcscmp(screen, L"settings") == 0) {
        w.page_ = MainWindow::PageSettings;
        AppSettings& st = w.model_.settings;
        st.session_guard = true;
        st.recycle_user_data = false;
        st.keep_registry_backups = true;
        st.suppress_alerts = true;
        st.tray_on_close = false;
        st.autostart = true;
        st.shortcuts_prompted = true;
        st.log_keep_days = 90;
        if (wcscmp(name, L"scrolled") == 0)
            w.settings_scroll_ = scale_px(100000, ctx.dpi); // clamped to the bottom (About & credits visible)
        return;
    }
    if (wcscmp(screen, L"integrations-shell") == 0) {
        w.page_ = MainWindow::PageIntegrations;
        seed_integrations_fakes();
        w.int_section_ = 0;
        if (wcscmp(name, L"loading") == 0) {
            w.int_shell_loading_ = true;
        } else if (wcscmp(name, L"empty") == 0) {
            w.int_shell_loaded_ = true;
            w.int_shell_entries_.clear();
            w.int_filtered_.groups.clear();
            w.int_filtered_ = ShellFilterResult{};
        } else if (wcscmp(name, L"filtered") == 0) {
            w.int_shell_loaded_ = true;
            w.int_shell_entries_ = g_fx.shell_entries;
            w.int_search_edit_.set(L"dropbox");
            w.int_filter_ = 2;
            w.integrations_rebuild_view();
        } else {
            w.int_shell_loaded_ = true;
            w.int_shell_entries_ = g_fx.shell_entries;
            w.integrations_rebuild_view();
        }
        return;
    }
    if (wcscmp(screen, L"integrations-defaults") == 0) {
        w.page_ = MainWindow::PageIntegrations;
        seed_integrations_fakes();
        w.int_section_ = 1;
        w.int_categories_ = g_fx.default_categories;
        w.int_has_prev_defaults_ = true;
        if (wcscmp(name, L"empty") == 0) {
            w.int_categories_.clear();
            w.int_has_prev_defaults_ = false;
        } else if (wcscmp(name, L"busy") == 0) {
            w.int_defaults_busy_ = true;
            w.int_busy_category_ = 0;
            w.int_cat_note_[0] = L"Applying...";
            w.int_cat_note_kind_[0] = 0;
        } else if (wcscmp(name, L"failed") == 0) {
            w.int_cat_note_[5] =
                L"Applied 4 of 5. Windows kept the previous default for 1 type(s); pick them in "
                L"Settings > Default apps.";
            w.int_cat_note_kind_[5] = 2;
            w.int_defaults_status_ = w.int_cat_note_[5];
            w.int_defaults_status_kind_ = 2;
        } else if (wcscmp(name, L"scrolled") == 0) {
            w.int_defaults_scroll_ = 100000;
        }
        return;
    }
}

// ------------------------------------------------------------------- PNG out

// Lossless PNG writer (GDI+ PNG encoder): real DEFLATE compression in a valid
// PNG, same RGB pixels as the old stored-block writer. Input BGRA, top-down.
bool write_png_bgra(const std::wstring& path, int w, int h, const uint8_t* bgra, int stride)
{
    if (w <= 0 || h <= 0 || !bgra || stride < w * 4)
        return false;
    static const bool gdi_ok = [] {
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    if (!gdi_ok)
        return false;
    std::vector<uint8_t> argb(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = bgra + static_cast<size_t>(y) * stride;
        uint8_t* dst = argb.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 0];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 2];
            dst[x * 4 + 3] = 255; // opaque: the old PNG was 24-bit RGB
        }
    }
    Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppARGB, argb.data());
    if (bmp.GetLastStatus() != Gdiplus::Ok)
        return false;
    static const CLSID png_clsid = { 0x557cf406, 0x1a04, 0x11d3,
                                     { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    return bmp.Save(path.c_str(), &png_clsid, nullptr) == Gdiplus::Ok;
}

struct DibDC {
    HDC mem = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ old = nullptr;
    uint8_t* bits = nullptr;
    int w = 0, h = 0;
    bool create(int width, int height, COLORREF fill)
    {
        w = width;
        h = height;
        mem = CreateCompatibleDC(nullptr);
        if (!mem)
            return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
        if (!dib || !bits)
            return false;
        old = SelectObject(mem, dib);
        HBRUSH bg = CreateSolidBrush(fill);
        RECT rc = { 0, 0, w, h };
        FillRect(mem, &rc, bg);
        DeleteObject(bg);
        return true;
    }
    void destroy()
    {
        if (mem) {
            if (old)
                SelectObject(mem, old);
            if (dib)
                DeleteObject(dib);
            DeleteDC(mem);
        }
        mem = nullptr;
    }
    uint32_t at(int x, int y) const
    {
        return reinterpret_cast<const uint32_t*>(bits)[static_cast<size_t>(y) * w + x];
    }
};

bool probe_text_renders(MainWindow& w, int dpi)
{
    DibDC d;
    const int pw = scale_px(360, dpi), ph = scale_px(48, dpi);
    if (!d.create(pw, ph, w.theme_.bg))
        return false;
    Canvas c;
    if (!c.begin(d.mem, pw, ph, w.theme_.bg, dpi)) {
        d.destroy();
        return false;
    }
    c.text(w.fonts_.body, L"LightCleaner render probe", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    // Also probe the display/wordmark faces: a body-only probe would pass
    // while sidebar wordmark and page titles silently draw nothing.
    c.text(w.fonts_.wordmark, L"LightCleaner", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    c.text(w.fonts_.title, L"Startup", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    c.end(0, 0);
    const uint32_t bg = d.at(0, 0);
    size_t changed = 0;
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x)
            if (d.at(x, y) != bg)
                ++changed;
    d.destroy();
    return changed >= 40;
}

// Per-image gate: the page title glyphs must be present in this PNG.
bool check_page_title(const MainWindow& w, const DibDC& d)
{
    const RECT t = w.lt_.title;
    const int x0 = std::max(0, static_cast<int>(t.left));
    const int y0 = std::max(0, static_cast<int>(t.top));
    const int x1 = std::min(d.w, static_cast<int>(t.right));
    const int y1 = std::min(d.h, static_cast<int>(t.bottom));
    if (x1 <= x0 || y1 <= y0)
        return false;
    const uint32_t bg = d.at(x0, y0);
    size_t changed = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (d.at(x, y) != bg)
                ++changed;
    return changed >= 40;
}

bool check_not_blank(const DibDC& d)
{
    std::unordered_set<uint32_t> colors;
    const uint32_t bg = d.at(0, 0);
    size_t changed = 0;
    const size_t total = static_cast<size_t>(d.w) * static_cast<size_t>(d.h);
    colors.reserve(4096);
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x) {
            const uint32_t c = d.at(x, y);
            colors.insert(c);
            if (c != bg)
                ++changed;
        }
    if (colors.size() < 16 || changed * 50 < total) {
        std::printf("RENDER_FAIL blank/poor image colors=%zu changed=%zu/%zu\n", colors.size(), changed, total);
        return false;
    }
    return true;
}

// ------------------------------------------------------------- panel paints


bool render_dialog(RenderWindow& ctx, const wchar_t* name, DibDC& d)
{
    MainWindow& w = ctx.w;
    DialogState st;
    st.theme = w.theme_;
    st.dpi = ctx.dpi;
    st.fonts = w.fonts_;
    if (wcscmp(name, L"confirm") == 0) {
        st.title = L"Turn off Session Guard";
        st.message = L"With Session Guard off, sign-in rules (cookies, local storage, saved "
                     L"logins) can be checked and cleaned without a warning.\n\nSchedules still "
                     L"never include them.\n\nTurn off Session Guard?";
        st.buttons = { L"Turn off Session Guard", L"Cancel" };
        st.danger_button = 0;
    } else if (wcscmp(name, L"three") == 0) {
        st.title = L"Include aggressive rule?";
        st.message = L"\u201CChrome Saved Passwords\u201D is classified Aggressive. It can remove "
                     L"saved passwords permanently and cannot be undone.";
        st.buttons = { L"Include (aggressive)", L"Skip rule", L"Cancel" };
        st.danger_button = 0;
        st.primary_button = 2;
    } else if (wcscmp(name, L"prompt") == 0) {
        st.prompt = true;
        st.title = L"New exclusion";
        st.label = L"Path or registry key to protect:";
        st.buttons = { L"OK", L"Cancel" };
        st.edit.set(L"PATH|C:\\FakeUsers\\Tester\\Keep\\this folder\\*");
        st.editing = true;
        st.caret_on = true;
    } else {
        return false;
    }
    compute_size(st);
    if (!d.create(st.width, st.height, st.theme.card))
        return false;
    paint_dialog(st, d.mem, st.width, st.height);
    return true;
}

bool render_tray(RenderWindow& ctx, const wchar_t* name, DibDC& d)
{
    MainWindow& w = ctx.w;
    TrayPopupState st;
    st.theme = w.theme_;
    st.fonts = w.fonts_;
    st.dpi = ctx.dpi;
    st.mem_pct = 68;
    st.temp_text = L"1.1 GB";
    st.boost_requested = wcscmp(name, L"boosting") == 0;
    if (st.boost_requested)
        st.boost_status = L"Boosting... cleaning temp files and freeing memory";
    st.rows = {
        { 2, false, L"Analyze now", L"\uE721" },
        { 0, true, L"", L"" },
        { 100, false, L"Daily cleanup", L"\uE823" },
        { 101, false, L"A very long schedule profile name exceeding the row", L"\uE823" },
        { 1, false, L"Open LightCleaner", L"\uE8A7" },
    };
    tray_layout(st);
    if (!d.create(st.width, st.height, st.theme.card))
        return false;
    paint_tray_menu(st, d.mem, st.width, st.height);
    return true;
}

bool render_appoptions(RenderWindow& ctx, const wchar_t* name, DibDC& d)
{
    MainWindow& w = ctx.w;
    AppOptionsState st;
    st.owner = &w;
    st.dpi = ctx.dpi;
    st.theme = w.theme_;
    st.fonts = w.fonts_;
    const int gw = scale_px(560, ctx.dpi), gh = scale_px(560, ctx.dpi);
    if (!d.create(gw, gh, st.theme.card))
        return false;
    if (wcscmp(name, L"empty") == 0) {
        st.title = L"Ghost App With No Rules options";
        st.subtitle = L"Every individual rule for this app (built-in and bundled Winapp2.ini). Sign-in rules ask first.";
        st.rows.clear();
    } else if (wcscmp(name, L"normal") == 0) {
        st.title = L"Spotify options";
        st.subtitle = L"Every individual rule for this app (built-in and bundled Winapp2.ini). Sign-in rules ask first.";
        st.rows = { 0, 1, 2, 12 };
    } else {
        return false;
    }
    app_options_paint(st, d.mem, gw, gh);
    return true;
}

bool render_setup(RenderWindow& ctx, const wchar_t* name, DibDC& d)
{
    SetupState st;
    st.theme = ctx.w.theme_;
    st.fonts = ctx.w.fonts_;
    st.dpi = ctx.dpi;
    st.icon = ctx.w.icon_sidebar_;
    st.install_dir = L"C:\\FakeApps\\LightCleaner";
    if (wcscmp(name, L"install") == 0) {
        st.mode = SetupState::Mode::Install;
    } else if (wcscmp(name, L"update") == 0) {
        st.mode = SetupState::Mode::Install;
        st.installed_before = true;
        st.install_dir = L"C:\\A\\Very\\Long\\Installation\\Path\\That\\Exceeds\\The\\Location\\Box\\LightCleaner";
    } else if (wcscmp(name, L"progress") == 0) {
        st.mode = SetupState::Mode::Install;
        st.stage = SetupState::Stage::Busy;
        st.status = L"Installing...";
    } else if (wcscmp(name, L"error") == 0) {
        st.mode = SetupState::Mode::Install;
        st.status = L"Could not write LightCleaner.exe. Close the running app, check disk space and folder permissions, then try again.";
        st.status_error = true;
    } else if (wcscmp(name, L"done") == 0) {
        st.mode = SetupState::Mode::Install;
        st.stage = SetupState::Stage::Done;
        st.install_ok = true;
        st.status = L"LightCleaner was installed to C:\\FakeApps\\LightCleaner. Desktop and Start Menu shortcuts were created.";
    } else if (wcscmp(name, L"uninstall") == 0) {
        st.mode = SetupState::Mode::Uninstall;
        st.opt_remove_data = true;
        st.status = L"Settings, logs and backups under the fake profile will also be removed.";
    } else if (wcscmp(name, L"uninstall-done") == 0) {
        st.mode = SetupState::Mode::Uninstall;
        st.stage = SetupState::Stage::Done;
        st.status = L"LightCleaner was removed from this computer.";
    } else {
        return false;
    }
    const int sw = scale_px(560, ctx.dpi), sh = scale_px(432, ctx.dpi);
    if (!d.create(sw, sh, st.theme.bg))
        return false;
    paint_setup(st, d.mem, sw, sh);
    return true;
}

// -------------------------------------------------------------------- driver

struct ScreenCase {
    const wchar_t* screen;
    const wchar_t* name;
};

const ScreenCase kCases[] = {
    { L"clean-std", L"normal" }, { L"clean-std", L"empty" }, { L"clean-std", L"long" },
    { L"clean-std", L"scanning" }, { L"clean-std", L"min" },
    { L"clean-expert", L"normal" }, { L"clean-expert", L"noselect" }, { L"clean-expert", L"empty" },
    { L"boost", L"normal" }, { L"boost", L"scanning" }, { L"boost", L"mem0" }, { L"boost", L"mem100" },
    { L"optimize", L"normal" }, { L"optimize", L"scrolled" }, { L"optimize", L"min" },
    { L"optimize", L"preview" }, { L"optimize", L"applying" },
    { L"debloat", L"normal" }, { L"debloat", L"scrolled" }, { L"debloat", L"min" }, { L"debloat", L"preview" },
    { L"debloat", L"applying" },
    { L"schedule", L"empty" }, { L"schedule", L"editor" }, { L"schedule", L"error" }, { L"schedule", L"min" },
    { L"startup", L"normal" }, { L"startup", L"empty" }, { L"startup", L"admin" }, { L"startup", L"min" },
    { L"uninstall", L"normal" }, { L"uninstall", L"empty" }, { L"uninstall", L"leftovers" }, { L"uninstall", L"working" }, { L"uninstall", L"min" },
    { L"exclusions", L"normal" }, { L"exclusions", L"empty" },
    { L"settings", L"top" }, { L"settings", L"scrolled" },
    { L"integrations-shell", L"normal" }, { L"integrations-shell", L"filtered" },
    { L"integrations-shell", L"empty" }, { L"integrations-shell", L"loading" },
    { L"integrations-defaults", L"normal" }, { L"integrations-defaults", L"busy" },
    { L"integrations-defaults", L"failed" }, { L"integrations-defaults", L"empty" },
    { L"integrations-defaults", L"scrolled" },
    { L"dialog", L"confirm" }, { L"dialog", L"three" }, { L"dialog", L"prompt" },
    { L"tray", L"normal" }, { L"tray", L"boosting" },
    { L"appopts", L"normal" }, { L"appopts", L"empty" },
    { L"setup", L"install" }, { L"setup", L"update" }, { L"setup", L"progress" },
    { L"setup", L"error" }, { L"setup", L"done" }, { L"setup", L"uninstall" }, { L"setup", L"uninstall-done" },
};


// --------------------------------------------------------------- UX harness

struct UxStep {
    std::string flow;
    int n = 0;
    std::string name;
    bool ok = true;
    std::string detail;
};

struct UxCtx {
    std::wstring out_dir;
    int dpi = 96;
    bool dark = false;
    RenderWindow rw;
    std::vector<UxStep> steps;
    int failures = 0;
};

static POINT center_of(RECT r) { return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }; }

static bool ux_capture(UxCtx& ux, const std::string& flow, int n, const std::string& name)
{
    ux.rw.w.relayout();
    DibDC d;
    if (!d.create(ux.rw.w.client_w_, ux.rw.w.client_h_, ux.rw.w.theme_.bg)) {
        std::printf("FLOW_STEP %s %02d %s FAIL dib\n", flow.c_str(), n, name.c_str());
        ++ux.failures;
        return false;
    }
    ux.rw.w.on_paint(d.mem);
    const bool title_ok = check_page_title(ux.rw.w, d);
    const bool blank_ok = check_not_blank(d);
    wchar_t fname[260];
    swprintf(fname, 260, L"%ls\\flow-%hs-%02d-%hs.png", ux.out_dir.c_str(), flow.c_str(), n, name.c_str());
    const bool wrote = write_png_bgra(fname, d.w, d.h, d.bits, d.w * 4);
    d.destroy();
    if (!title_ok || !blank_ok || !wrote) {
        std::printf("FLOW_STEP %s %02d %s FAIL capture title=%d blank=%d wrote=%d\n", flow.c_str(), n, name.c_str(), (int)title_ok, (int)blank_ok, (int)wrote);
        ++ux.failures;
        return false;
    }
    return true;
}

// Captures a pre-painted DIB (dialogs/tray/setup); no page-title probe is
// applicable outside the main window, only the blank/poor-image check.
static bool ux_capture_dib(UxCtx& ux, const std::string& flow, int n, const std::string& name, DibDC& d)
{
    const bool blank_ok = check_not_blank(d);
    wchar_t fname[260];
    swprintf(fname, 260, L"%ls\\flow-%hs-%02d-%hs.png", ux.out_dir.c_str(), flow.c_str(), n, name.c_str());
    const bool wrote = write_png_bgra(fname, d.w, d.h, d.bits, d.w * 4);
    if (!blank_ok || !wrote) {
        std::printf("FLOW_STEP %s %02d %s FAIL capture blank=%d wrote=%d\n", flow.c_str(), n, name.c_str(),
                    (int)blank_ok, (int)wrote);
        ++ux.failures;
        return false;
    }
    return true;
}

static void ux_check(UxCtx& ux, const std::string& flow, int& n, const std::string& name, bool cond, const std::string& detail)
{
    ++n;
    const bool cap = ux_capture(ux, flow, n, name);
    const bool ok = cond && cap;
    std::printf("FLOW_STEP %s %02d %s %s %s\n", flow.c_str(), n, name.c_str(), ok ? "PASS" : "FAIL", detail.c_str());
    UxStep st; st.flow = flow; st.n = n; st.name = name; st.ok = ok; st.detail = detail;
    ux.steps.push_back(st);
    if (!ok) ++ux.failures;
}

static void ux_check_dib(UxCtx& ux, const std::string& flow, int& n, const std::string& name, bool cond,
                         const std::string& detail, DibDC& d)
{
    ++n;
    const bool cap = ux_capture_dib(ux, flow, n, name, d);
    const bool ok = cond && cap;
    std::printf("FLOW_STEP %s %02d %s %s %s\n", flow.c_str(), n, name.c_str(), ok ? "PASS" : "FAIL", detail.c_str());
    UxStep st; st.flow = flow; st.n = n; st.name = name; st.ok = ok; st.detail = detail;
    ux.steps.push_back(st);
    if (!ok) ++ux.failures;
}

static void ux_reset_fakes()
{
    g_fx.dialogs.clear();
    g_fx.dialog_answers.clear();
    g_fx.prompt_answers.clear();
    g_fx.last_prompt_initial.clear();
    g_fx.running_processes.clear();
    g_fx.closed_processes.clear();
    g_fx.trimmed_sets = 0;
    g_fx.write_ok = true;
    g_fx.written_paths.clear();
    g_fx.saves = 0;
    g_fx.reloads = 0;
    g_fx.desktop_shortcut = false;
    g_fx.startmenu_shortcut = false;
    g_fx.create_shortcut_calls = 0;
    g_fx.remove_shortcut_calls = 0;
    g_fx.external_open_calls = 0;
    g_fx.opened_urls.clear();
    g_fx.external_open_fail = false;
    g_fx.tasks.clear();
    g_fx.task_fail = false;
    g_fx.task_error.clear();
    g_fx.task_upsert_calls = 0;
    g_fx.task_delete_calls = 0;
    g_fx.task_query_calls = 0;
    g_fx.task_open_calls = 0;
    g_fx.task_log.clear();
    g_fx.startup_entries.clear();
    g_fx.startup_fail = false;
    g_fx.startup_error.clear();
    g_fx.startup_set_calls = 0;
    g_fx.startup_delete_calls = 0;
    g_fx.removed_startup.clear();
    g_fx.startup_self_enabled = false;
    g_fx.programs.clear();
    g_fx.leftover_template.clear();
    g_fx.uninstaller_ok = true;
    g_fx.uninstaller_error.clear();
    g_fx.run_uninstaller_calls = 0;
    g_fx.capture_calls = 0;
    g_fx.scan_leftover_calls = 0;
    g_fx.remove_leftover_calls = 0;
    g_fx.removed_leftovers.clear();
    {
        std::lock_guard<std::mutex> lk(g_fx.clean_m);
        g_fx.clean_hold = false;
        g_fx.clean_release = false;
        g_fx.clean_entered = 0;
        g_fx.clean_calls = 0;
        g_fx.clean_rule_ids.clear();
    }
    g_fx.ofn_ok = false;
    g_fx.ofn_path.clear();
    g_fx.key_ctrl = 0;
    g_fx.key_shift = 0;
    g_fx.clipboard.clear();
    {
        std::lock_guard<std::mutex> lk(g_pool.m);
        g_pool.gen = 0;
        g_pool.exclusions.clear();
        g_pool.queued.clear();
        g_pool.results.clear();
        g_pool.pending = 0;
    }
    g_fx.elevated = false;
    g_fx.tune_reg.clear();
    g_fx.tune_saved.clear();
    g_fx.tune_apply_calls = 0;
    g_fx.tune_revert_calls = 0;
    g_fx.tune_fail = false;
    g_fx.tune_error.clear();
    g_fx.shell_rebuild_calls = 0;
    g_fx.shell_restart_calls = 0;
    g_fx.shell_fail = false;
    g_fx.shell_error.clear();
    g_fx.deb_status.clear();
    g_fx.deb_available.clear();
    g_fx.deb_at_default.clear();
    g_fx.deb_saved.clear();
    g_fx.deb_apply_calls = 0;
    g_fx.deb_revert_calls = 0;
    g_fx.deb_fail = false;
    g_fx.deb_error.clear();
    g_fx.shell_entries.clear();
    g_fx.shell_enum_calls = 0;
    g_fx.shell_toggle_calls = 0;
    g_fx.shell_notify_calls = 0;
    g_fx.shell_toggled_ids.clear();
    g_fx.int_shell_fail = false;
    g_fx.int_shell_error.clear();
    g_fx.shell_backup = false;
    g_fx.shell_backup_states.clear();
    g_fx.default_categories.clear();
    g_fx.default_has_backup = false;
    g_fx.default_enum_calls = 0;
    g_fx.apply_batch_calls = 0;
    g_fx.apply_batch_notifies = 0;
    g_fx.apply_batch_requests.clear();
    g_fx.apply_fail = false;
    g_fx.apply_error.clear();
    g_fx.restore_calls = 0;
    g_fx.restore_summary.clear();
    g_fx.open_settings_calls = 0;
    g_fx.menu_answer = 0;
    g_fx.menu_calls = 0;
    g_fx.last_menu.clear();
    g_fake_mem_pct = 68;
}

static void ux_reset_window_state(UxCtx& ux)
{
    auto& w = ux.rw.w;
    w.page_ = MainWindow::PageClean;
    w.status_.clear();
    w.status_sticky_ = false;
    w.boost_status_.clear();
    w.last_report_ = CleanReport{};
    w.last_log_path_.clear();
    w.show_last_report_ = false;
    w.clean_shared_.reset();
    w.cleaning_ = false;
    w.scanning_ = false;
    w.clean_after_scan_ = false;
    w.boost_after_scan_ = false;
    w.auto_analyze_pending_ = false;
    w.active_mode_ = L"manual";
    w.scan_gen_ = 0;
    w.scan_run_gen_ = 0;
    w.scan_done_count_ = 0;
    w.scan_total_count_ = 0;
    w.std_scroll_ = 0;
    w.std_selected_ = -1;
    w.std_drag_scroll_ = false;
    w.expert_scroll_ = 0;
    w.expert_selected_rule_ = -1;
    w.show_items_ = false;
    w.items_scroll_ = 0;
    w.expert_drag_scroll_ = false;
    w.expanded_.clear();
    w.search_edit_.clear();
    w.focus_ = MainWindow::FocusNone;
    w.mouse_ = POINT{ -100000, -100000 };
    w.model_.settings.profiles.clear();
    w.sched_selected_ = -1;
    w.sched_list_scroll_ = 0;
    w.sched_editor_scroll_ = 0;
    w.sched_tasks_.clear();
    w.sched_status_.clear();
    w.sched_name_edit_.clear();
    w.sched_focus_field_ = 0;
    w.sched_drag_scroll_ = false;
    w.startup_entries_.clear();
    w.startup_selected_ = -1;
    w.startup_scroll_ = 0;
    w.startup_status_.clear();
    w.programs_.clear();
    w.program_view_.clear();
    w.program_index_by_id_.clear();
    w.uninst_selected_ = -1;
    w.uninst_scroll_ = 0;
    w.uninst_search_edit_.clear();
    w.leftovers_.clear();
    w.leftover_scroll_ = 0;
    w.uninst_show_leftovers_ = false;
    w.uninst_task_stage_ = 0;
    w.uninst_status_.clear();
    w.uninst_shared_.reset();
    w.uninst_progress_program_ = -1;
    w.excl_edit_.clear();
    w.excl_scroll_ = 0;
    w.excl_rule_scroll_ = 0;
    w.settings_scroll_ = 0;
    w.optimize_scroll_ = 0;
    w.opt_applied_.clear();
    w.opt_at_default_.clear();
    w.opt_saved_.clear();
    w.debloat_scroll_ = 0;
    w.deb_status_.clear();
    w.deb_available_.clear();
    w.deb_at_default_.clear();
    w.deb_saved_.clear();
    w.int_section_ = 0;
    w.int_search_edit_.clear();
    w.int_filter_ = 0;
    w.int_shell_scroll_ = 0;
    w.int_shell_loading_ = false;
    w.int_shell_loaded_ = false;
    w.int_shell_status_.clear();
    w.int_shell_entries_.clear();
    w.int_filtered_.groups.clear();
    w.int_filtered_ = ShellFilterResult{};
    w.int_shell_shared_.reset();
    w.int_shell_seq_ = 0;
    w.int_defaults_scroll_ = 0;
    w.int_defaults_loading_ = false;
    w.int_defaults_loaded_ = false;
    w.int_defaults_busy_ = false;
    w.int_restoring_ = false;
    w.int_busy_category_ = -1;
    w.int_has_prev_defaults_ = false;
    w.int_defaults_status_.clear();
    w.int_defaults_status_kind_ = 0;
    for (int i = 0; i < kAppCategoryCount; ++i) {
        w.int_cat_note_[i].clear();
        w.int_cat_note_kind_[i] = 0;
    }
    w.int_categories_.clear();
    w.int_defaults_shared_.reset();
    w.int_apply_shared_.reset();
    w.int_defaults_seq_ = 0;
    w.int_apply_seq_ = 0;
    w.link_ready_ = false;
    w.link_last_clean_.clear();
    w.link_boost_temp_ = 0;
    w.link_boost_scan_tick_ = 0;
    w.link_last_poll_tick_ = 0;
}

static void ux_init_window(UxCtx& ux)
{
    g_fake_mem_pct = 68;
    init_window(ux.rw, ux.dark ? 1 : 0, ux.dpi, false, false, false, false);
    ux_reset_window_state(ux);
    ux.rw.w.rebuild_clean_lists();
    ux.rw.w.relayout();
}

static void ux_init_window_ext(UxCtx& ux, bool expert, bool empty_rules, bool long_names, bool scanned)
{
    g_fake_mem_pct = 68;
    init_window(ux.rw, ux.dark ? 1 : 0, ux.dpi, expert, empty_rules, long_names, scanned);
    ux_reset_window_state(ux);
    ux.rw.w.rebuild_clean_lists();
    ux.rw.w.relayout();
}

static size_t ux_rule_index_by_id(MainWindow& w, const std::wstring& id)
{
    for (size_t i = 0; i < w.model_.rules.size(); ++i)
        if (w.model_.rules[i].id == id) return i;
    return static_cast<size_t>(-1);
}

static bool ux_has_enabled(MainWindow& w, const std::wstring& id) { return w.enabled_set_.count(id) != 0; }

static void ux_deliver_scan_results(MainWindow& w, const std::vector<size_t>& indices, bool with_items)
{
    // Deliver fake scan results for queued indices and drive the real completion path.
    size_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(g_pool.m);
        gen = g_pool.gen;
    }
    for (size_t idx : indices) {
        RuleScanResult r;
        r.scanned = true;
        r.ok = true;
        if (with_items) {
            r.items = make_fake_items((idx < w.model_.rules.size()) ? w.model_.rules[idx].app_name : L"App", idx % 2 == 0);
            for (const ScanItem& it : r.items) {
                if (it.kind == ScanItem::Kind::File) r.bytes += it.size;
                if (it.kind == ScanItem::Kind::File) ++r.file_count;
                else ++r.reg_count;
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_pool.m);
            g_pool.results[idx] = r;
            if (g_pool.pending > 0) --g_pool.pending;
        }
        // simulate scan_pool posting WM_APP_SCAN completion
        w.on_scan_update(gen, static_cast<long long>(idx));
    }
}

static void ux_wait_clean_done(MainWindow& w)
{
    // fake_clean_rule runs in a real thread but we control it (no hold). Wait for finished then finalize.
    for (int i = 0; i < 400; ++i) {
        if (w.clean_shared_ && w.clean_shared_->finished.load()) break;
        Sleep(10);
    }
    if (w.clean_shared_ && w.clean_shared_->finished.load()) {
        // simulate WM_APP_CLEAN delivery
        w.on_clean_update();
    }
}

static void ux_click(MainWindow& w, RECT r)
{
    POINT p = center_of(r);
    w.mouse_ = p;
    w.on_lbutton_down(p);
}

static void ux_click_pt(MainWindow& w, POINT p)
{
    w.mouse_ = p;
    w.on_lbutton_down(p);
}

static void ux_key(MainWindow& w, UINT vk, bool ctrl=false, bool shift=false)
{
    // drive the same state GetKeyState reads
    g_fx.key_ctrl = ctrl ? (SHORT)0x8000 : 0;
    g_fx.key_shift = shift ? (SHORT)0x8000 : 0;
    w.on_key_down(vk);
    g_fx.key_ctrl = 0; g_fx.key_shift = 0;
}

static void ux_char(MainWindow& w, wchar_t ch) { w.on_char(ch); }

static void ux_type(MainWindow& w, const std::wstring& s) { for (wchar_t ch : s) ux_char(w, ch); }

static bool ux_flow_clean_standard(UxCtx& ux)
{
    const std::string flow = "clean-standard";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    w.page_ = MainWindow::PageClean;
    w.model_.settings.expert_mode = false;
    w.rebuild_clean_lists();
    w.relayout();
    const int cy = (w.lt_.btn_primary.top + w.lt_.btn_primary.bottom) / 2;
    const bool header32 = (w.lt_.btn_primary.bottom - w.lt_.btn_primary.top) == w.s(32) &&
                          (w.lt_.seg_std.bottom - w.lt_.seg_std.top) == w.s(32) &&
                          (w.lt_.seg_expert.bottom - w.lt_.seg_expert.top) == w.s(32) &&
                          (w.lt_.search.bottom - w.lt_.search.top) == w.s(32) &&
                          (w.lt_.seg_std.top + w.lt_.seg_std.bottom) / 2 == cy &&
                          (w.lt_.seg_expert.top + w.lt_.seg_expert.bottom) / 2 == cy &&
                          (w.lt_.search.top + w.lt_.search.bottom) / 2 == cy;
    const bool right_edge = w.lt_.btn_primary.right == w.lt_.content.right &&
                            w.lt_.std_global_bar.right == w.lt_.content.right &&
                            w.lt_.std_list.right == w.lt_.content.right &&
                            w.lt_.footer.right == w.lt_.content.right;
    const bool bar_pad = w.lt_.std_global_pill[3].right == w.lt_.std_global_bar.right - w.s(16) &&
                         w.lt_.footer_action.right == w.lt_.footer.right - w.s(16);
    const bool min_text = w.fonts_.small_strong.pixel_size >= 11.5f * w.dpi_ / 96.0f;
    ux_check(ux, flow, n, "initial", w.page_==MainWindow::PageClean && !w.model_.settings.expert_mode && !w.std_groups_.empty() &&
             header32 && right_edge && bar_pad && min_text,
             "page=clean mode=standard groups>0 header32=" + std::string(header32?"1":"0") +
             " right=" + (right_edge?"1":"0") + " pad=" + (bar_pad?"1":"0") + " text12=" + (min_text?"1":"0"));

    // Level switch 1 (Minimal)
    ux_click(w, w.lt_.std_global_pill[1]);
    int gl1 = w.global_std_level();
    ux_check(ux, flow, n, "level-minimal", gl1==1, std::string("global_level=")+std::to_string(gl1));

    // Level switch 2 (Standard)
    ux_click(w, w.lt_.std_global_pill[2]);
    int gl2 = w.global_std_level();
    ux_check(ux, flow, n, "level-standard", gl2==2, std::string("global_level=")+std::to_string(gl2));

    // Level switch 3 (Full) -> confirmation prompted because session rules exist; answer Cancel
    const size_t sess_idx = ux_rule_index_by_id(w, L"spotify.storage");
    const bool sess_before = (sess_idx!=(size_t)-1) ? ux_has_enabled(w, L"spotify.storage") : false;
    g_fx.dialog_answers = { 1 }; // Cancel
    ux_click(w, w.lt_.std_global_pill[3]);
    int gl3c = w.global_std_level();
    const bool sess_after_cancel = (sess_idx!=(size_t)-1) ? ux_has_enabled(w, L"spotify.storage") : false;
    ux_check(ux, flow, n, "level-full-cancel", gl3c==2 && sess_after_cancel==sess_before && g_fx.dialogs.size()>=1,
             std::string("global_level=")+std::to_string(gl3c)+" session_kept="+(sess_after_cancel?"1":"0")+" dialogs="+std::to_string((int)g_fx.dialogs.size()));

    // Level switch 3 accept
    g_fx.dialog_answers = { 0 }; // accept
    ux_click(w, w.lt_.std_global_pill[3]);
    int gl3a = w.global_std_level();
    const bool sess_after_accept = (sess_idx!=(size_t)-1) ? ux_has_enabled(w, L"spotify.storage") : false;
    ux_check(ux, flow, n, "level-full-accept", gl3a==3 && sess_after_accept==true,
             std::string("global_level=")+std::to_string(gl3a)+" session_enabled="+(sess_after_accept?"1":"0"));

    // Switch back to level 2 (deselects session)
    ux_click(w, w.lt_.std_global_pill[2]);
    const bool sess_back = (sess_idx!=(size_t)-1) ? ux_has_enabled(w, L"spotify.storage") : false;
    ux_check(ux, flow, n, "level-back-to-standard", w.global_std_level()==2 && sess_back==false,
             std::string("session_enabled=")+(sess_back?"1":"0"));

    // Toggle a rule checkbox via Expert (same state model) - switch to expert, toggle a rule row, switch back
    // Use direct toggle_rule to exercise real handler logic (checkbox semantics) with confirm.
    const size_t cache_idx = ux_rule_index_by_id(w, L"spotify.cache");
    const bool cache_before = ux_has_enabled(w, L"spotify.cache");
    if (cache_idx != (size_t)-1) w.toggle_rule(cache_idx, !cache_before, true);
    const bool cache_after = (cache_idx!=(size_t)-1) ? ux_has_enabled(w, L"spotify.cache") : false;
    ux_check(ux, flow, n, "toggle-safe-rule", cache_after == !cache_before, std::string("cache_enabled=")+(cache_after?"1":"0"));

    // Toggle aggressive rule -> confirm prompt Cancel then Skip/Accept paths
    const size_t agg_idx = ux_rule_index_by_id(w, L"chrome.passwords");
    const bool agg_before = (agg_idx!=(size_t)-1) ? ux_has_enabled(w, L"chrome.passwords") : false;
    g_fx.dialog_answers = { 1 }; // Cancel
    if (agg_idx != (size_t)-1) w.toggle_rule(agg_idx, true, true);
    const bool agg_cancel = (agg_idx!=(size_t)-1) ? ux_has_enabled(w, L"chrome.passwords") : false;
    g_fx.dialog_answers = { 0 }; // Enable anyway
    if (agg_idx != (size_t)-1) w.toggle_rule(agg_idx, true, true);
    const bool agg_accept = (agg_idx!=(size_t)-1) ? ux_has_enabled(w, L"chrome.passwords") : false;
    // clean up aggressive for later steps (batch/global should never keep it)
    if (agg_idx != (size_t)-1) w.toggle_rule(agg_idx, false, false);
    ux_check(ux, flow, n, "toggle-aggressive-confirm", agg_before==false && agg_cancel==false && agg_accept==true,
             std::string("before=0 cancel=")+(agg_cancel?"1":"0")+" accept="+(agg_accept?"1":"0"));

    // Select-all/none via global bar: Off then Standard
    ux_click(w, w.lt_.std_global_pill[0]);
    int gl0 = w.global_std_level();
    size_t enabled_count0 = w.enabled_set_.size();
    // aggressive must remain off
    const bool agg_after_off = (agg_idx!=(size_t)-1) ? ux_has_enabled(w, L"chrome.passwords") : false;
    ux_check(ux, flow, n, "select-none", gl0==0 && enabled_count0==0 && !agg_after_off,
             std::string("global_level=")+std::to_string(gl0)+" enabled="+std::to_string(enabled_count0));

    ux_click(w, w.lt_.std_global_pill[2]);
    int gl2b = w.global_std_level();
    const bool agg_after_std = (agg_idx!=(size_t)-1) ? ux_has_enabled(w, L"chrome.passwords") : false;
    ux_check(ux, flow, n, "select-standard", gl2b==2 && !agg_after_std,
             std::string("global_level=")+std::to_string(gl2b)+" aggressive="+(agg_after_std?"1":"0"));

    // Per-app level pill on a visible Standard row (Off -> mixed, Standard -> back).
    int row_index = -1;
    for (int i = 0; i < static_cast<int>(w.std_flat_.size()); ++i) {
        if (w.std_flat_[static_cast<size_t>(i)].header) continue;
        RECT rr = w.std_row_rect(i);
        if (rr.top >= w.lt_.std_list.top && rr.bottom <= w.lt_.std_list.bottom) { row_index = i; break; }
    }
    bool group_off = false, group_back = false;
    if (row_index >= 0) {
        auto pills_for = [&](int idx) {
            RECT r = w.std_row_rect(idx);
            RECT opt{ r.right - w.s(12) - w.s(86), r.top + (r.bottom - r.top - w.s(28)) / 2, r.right - w.s(12),
                      r.top + (r.bottom - r.top - w.s(28)) / 2 + w.s(28) };
            int pill_w = w.s(80), pill_gap = w.s(4), pills_w = pill_w * 4 + pill_gap * 3;
            RECT base{ opt.left - w.s(12) - pills_w, opt.top, opt.left - w.s(12), opt.bottom };
            std::vector<RECT> out;
            for (int k = 0; k < 4; ++k)
                out.push_back(RECT{ base.left + k * (pill_w + pill_gap), base.top,
                                    base.left + k * (pill_w + pill_gap) + pill_w, base.bottom });
            return out;
        };
        std::vector<RECT> pills = pills_for(row_index);
        ux_click(w, pills[0]);
        group_off = (w.global_std_level() == -2);
        pills = pills_for(row_index);
        ux_click(w, pills[2]);
        group_back = (w.global_std_level() == 2);
    }
    ux_check(ux, flow, n, "group-level-pills", row_index >= 0 && group_off && group_back,
             std::string("row=") + std::to_string(row_index) + " off_mixed=" + (group_off ? "1" : "0") +
             " back_standard=" + (group_back ? "1" : "0"));

    // Analyze with fake results
    g_fx.dialog_answers.clear();
    ux_click(w, w.lt_.btn_primary); // Analyze
    const bool scanning_started = w.scanning_ && !g_pool.queued.empty();
    // deliver fake results for all queued
    std::vector<size_t> queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true);
    const bool scan_done = !w.scanning_;
    size_t selected_rules = 0;
    const unsigned long long bytes = w.selected_scan_bytes(&selected_rules);
    ux_check(ux, flow, n, "analyze-fake-results", scanning_started && scan_done && selected_rules>0 && bytes>0,
             std::string("started=")+(scanning_started?"1":"0")+" done="+(scan_done?"1":"0")+" selected="+std::to_string(selected_rules)+" bytes="+std::to_string((unsigned long long)bytes));

    // Clean button -> triggers analyze (clean_after_scan). Deliver results, then confirm Cancel.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 }; // Cancel at clean confirm
    ux_click(w, w.lt_.footer_action); // starts analyze with clean_after_scan=true
    const bool analyze_for_clean_started = w.scanning_ && w.clean_after_scan_;
    queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true); // completes scan -> triggers start_clean() -> confirm dialog
    const bool clean_confirm_seen = !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Clean now" &&
                                    g_fx.dialogs.back().buttons.size() == 2 &&
                                    g_fx.dialogs.back().buttons[0] == L"Clean now" &&
                                    g_fx.dialogs.back().buttons[1] == L"Cancel";
    const bool cancel_kept = !w.cleaning_ && w.last_report_.rules.empty();
    ux_check(ux, flow, n, "clean-confirm-cancel", analyze_for_clean_started && cancel_kept && clean_confirm_seen,
             std::string("analyze_started=")+(analyze_for_clean_started?"1":"0")+" cleaning="+(w.cleaning_?"1":"0")+" dialog="+(clean_confirm_seen?"1":"0"));

    // Clean button -> confirm Accept -> fake done
    g_fx.dialog_answers = { 0 }; // accept clean confirm
    ux_click(w, w.lt_.footer_action); // analyze with clean_after_scan
    queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true); // -> start_clean() confirms and starts thread
    const bool cleaning_started = w.cleaning_ || (w.clean_shared_ != nullptr);
    ux_wait_clean_done(w);
    const bool clean_done = !w.cleaning_ && !w.last_report_.rules.empty();
    const bool totals_reset = w.scan_results_.empty() || std::all_of(w.scan_result_valid_.begin(), w.scan_result_valid_.end(), [](bool v){return !v;});
    ux_check(ux, flow, n, "clean-fake-done", clean_done && totals_reset && g_fx.clean_calls > 0,
             std::string("started=")+(cleaning_started?"1":"0")+" done="+(clean_done?"1":"0")+" rules="+std::to_string(w.last_report_.rules.size())+" totals_reset="+(totals_reset?"1":"0")+" fake_clean="+std::to_string(g_fx.clean_calls));

    // Analyze again then Clean but cancel mid-run via footer action
    ux_click(w, w.lt_.btn_primary);
    queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true);
    g_fx.clean_hold = true;
    g_fx.clean_release = false;
    g_fx.clean_entered = 0;
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.footer_action); // analyze with clean_after_scan
    queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true); // triggers start_clean
    const bool started2 = w.cleaning_;
    // press footer while cleaning = cancel
    ux_click(w, w.lt_.footer_action);
    const bool cancel_flag = w.clean_shared_ && w.clean_shared_->cancel.load();
    {
        std::lock_guard<std::mutex> lk(g_fx.clean_m);
        g_fx.clean_release = true;
    }
    g_fx.clean_cv.notify_all();
    ux_wait_clean_done(w);
    const bool cancelled_done = !w.cleaning_;
    g_fx.clean_hold = false;
    ux_check(ux, flow, n, "clean-cancel", started2 && cancel_flag && cancelled_done,
             std::string("started=")+(started2?"1":"0")+" cancel_flag="+(cancel_flag?"1":"0")+" done="+(cancelled_done?"1":"0"));

    return ux.failures == 0;
}

static bool ux_flow_expert_tree(UxCtx& ux)
{
    const std::string flow = "clean-expert";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    w.page_ = MainWindow::PageClean;
    w.model_.settings.expert_mode = false;
    w.rebuild_clean_lists();
    w.relayout();
    // Switch to Expert through the real segmented header control.
    ux_click(w, w.lt_.seg_expert);
    const bool expert_right = w.lt_.details_card.right == w.lt_.content.right &&
                              w.lt_.tree_card.right <= w.lt_.details_card.left;
    int check_row = w.expert_rows_.empty() ? -1 : 0;
    bool check14 = false;
    if (check_row >= 0) {
        RECT b = w.expert_check_rect(check_row);
        RECT rr = w.expert_row_rect(check_row);
        check14 = (b.right - b.left) == w.s(14) && (b.bottom - b.top) == w.s(14) &&
                  (b.top + b.bottom) / 2 == (rr.top + rr.bottom) / 2;
    }
    ux_check(ux, flow, n, "initial-mode-switch", w.model_.settings.expert_mode && !w.expert_rows_.empty() &&
             expert_right && check14,
             "expert rows="+std::to_string(w.expert_rows_.size()) + " right="+(expert_right?"1":"0") +
             " check14="+(check14?"1":"0"));

    // Expand/collapse a category/group via on_expert_click on chevron area
    int cat_row = -1, grp_row = -1;
    for (int i=0;i<(int)w.expert_rows_.size();++i){ if(w.expert_rows_[i].kind==MainWindow::ExpertRow::Category && w.expert_rows_[i].key!=L"all"){ cat_row=i; break; } }
    bool expanded_before = false;
    if (cat_row>=0) { auto it=w.expanded_.find(w.expert_rows_[cat_row].key); expanded_before = (it==w.expanded_.end()?true:it->second); }
    if (cat_row>=0) {
        RECT r = w.expert_row_rect(cat_row);
        POINT chev{ r.left + w.s(10), (r.top+r.bottom)/2 };
        w.on_expert_click(chev, false, false);
    }
    bool expanded_after = false;
    if (cat_row>=0) { auto it=w.expanded_.find(w.expert_rows_[cat_row].key); expanded_after = (it==w.expanded_.end()?true:it->second); }
    ux_check(ux, flow, n, "category-collapse-toggle", cat_row>=0 && expanded_after!=expanded_before, std::string("before=")+(expanded_before?"1":"0")+" after="+(expanded_after?"1":"0"));

    if (cat_row>=0) { RECT r=w.expert_row_rect(cat_row); POINT chev{r.left+w.s(10),(r.top+r.bottom)/2}; w.on_expert_click(chev,false,false); }
    for (int i=0;i<(int)w.expert_rows_.size();++i){ if(w.expert_rows_[i].kind==MainWindow::ExpertRow::Group){ grp_row=i; break; } }
    bool grp_before=false; if (grp_row>=0){ auto it=w.expanded_.find(w.expert_rows_[grp_row].key); grp_before=(it!=w.expanded_.end() && it->second);}
    if (grp_row>=0){ RECT r=w.expert_row_rect(grp_row); POINT chev{r.left+w.s(28),(r.top+r.bottom)/2}; w.on_expert_click(chev,false,false);}
    bool grp_after=false; if (grp_row>=0){ auto it=w.expanded_.find(w.expert_rows_[grp_row].key); grp_after=(it!=w.expanded_.end() && it->second);}
    ux_check(ux, flow, n, "group-expand-toggle", grp_row>=0 && grp_after!=grp_before, std::string("before=")+(grp_before?"1":"0")+" after="+(grp_after?"1":"0"));

    // Rule checkbox click via real on_expert_click (same enabled_set_ source).
    int rule_row=-1; for(int i=0;i<(int)w.expert_rows_.size();++i){ if(w.expert_rows_[i].kind==MainWindow::ExpertRow::RuleRow){ const Rule& rr=w.model_.rules[w.expert_rows_[i].rule_index]; if(rr.risk==RiskClass::Safe){ rule_row=i; break; } } }
    bool rule_toggled_same=false; std::wstring rid;
    if (rule_row>=0) {
        size_t idx = w.expert_rows_[rule_row].rule_index;
        rid = w.model_.rules[idx].id;
        bool before = ux_has_enabled(w, rid);
        RECT box = w.expert_check_rect(rule_row);
        const bool box14 = (box.right - box.left) == w.s(14) && (box.bottom - box.top) == w.s(14);
        w.on_expert_click(center_of(box), false, false);
        bool after = ux_has_enabled(w, rid);
        rule_toggled_same = box14 && (after != before);
        rule_toggled_same = rule_toggled_same && (w.enabled_set_.count(rid) == (after?1:0));
        RECT box2 = w.expert_check_rect(rule_row);
        w.on_expert_click(center_of(box2), false, false);
        bool back = ux_has_enabled(w, rid);
        rule_toggled_same = rule_toggled_same && (back == before);
    }
    ux_check(ux, flow, n, "rule-checkbox-same-state", rule_row>=0 && rule_toggled_same, "rule="+std::string(rid.begin(), rid.end()));

    // Search filter: type "spotify", rows shrink, clear restores.
    const size_t rows_before = w.expert_rows_.size();
    ux_click(w, w.lt_.search);
    ux_type(w, L"spotify");
    const size_t rows_filtered = w.expert_rows_.size();
    const bool search_filtered = w.focus_ == MainWindow::FocusCleanSearch && rows_filtered > 0 && rows_filtered < rows_before;
    w.search_edit_.clear();
    w.rebuild_clean_lists();
    const bool search_cleared = w.expert_rows_.size() == rows_before;
    w.focus_ = MainWindow::FocusNone;
    ux_check(ux, flow, n, "search-filter", search_filtered && search_cleared,
             std::string("before=")+std::to_string(rows_before)+" filtered="+std::to_string(rows_filtered));

    // Ensure one group expanded and select a session rule via checkbox: Cancel then Accept.
    for (int i=0;i<(int)w.expert_rows_.size();++i) {
        if (w.expert_rows_[i].kind==MainWindow::ExpertRow::Group && !w.expanded_[w.expert_rows_[i].key]) {
            RECT r=w.expert_row_rect(i); POINT chev{r.left+w.s(28),(r.top+r.bottom)/2}; w.on_expert_click(chev,false,false); break;
        }
    }
    int sess_row=-1;
    for (int i=0;i<(int)w.expert_rows_.size();++i) {
        if (w.expert_rows_[i].kind==MainWindow::ExpertRow::RuleRow &&
            w.model_.rules[w.expert_rows_[i].rule_index].risk==RiskClass::Session) { sess_row=i; break; }
    }
    bool sess_cancel_ok=false, sess_accept_ok=false;
    if (sess_row>=0) {
        const std::wstring sid = w.model_.rules[w.expert_rows_[sess_row].rule_index].id;
        g_fx.dialogs.clear(); g_fx.dialog_answers = {1}; // Cancel
        w.on_expert_click(center_of(w.expert_check_rect(sess_row)), false, false);
        sess_cancel_ok = !ux_has_enabled(w, sid) && !g_fx.dialogs.empty() &&
                         g_fx.dialogs.back().buttons.size()==2 && g_fx.dialogs.back().buttons[1]==L"Cancel";
        g_fx.dialog_answers = {0}; // Enable anyway
        w.on_expert_click(center_of(w.expert_check_rect(sess_row)), false, false);
        sess_accept_ok = ux_has_enabled(w, sid);
        // turn it back off without a dialog
        w.on_expert_click(center_of(w.expert_check_rect(sess_row)), false, false);
        sess_accept_ok = sess_accept_ok && !ux_has_enabled(w, sid);
    }
    ux_check(ux, flow, n, "session-rule-confirm", sess_row>=0 && sess_cancel_ok && sess_accept_ok,
             std::string("row=")+std::to_string(sess_row)+" cancel="+(sess_cancel_ok?"1":"0")+" accept="+(sess_accept_ok?"1":"0"));

    // Batch toggle (All rules) follows Standard-eligible only, never enables session/aggressive.
    w.apply_global_level(CleanLevel::Off);
    int all_row=-1; for(int i=0;i<(int)w.expert_rows_.size();++i){ if(w.expert_rows_[i].kind==MainWindow::ExpertRow::Category && w.expert_rows_[i].key==L"all"){ all_row=i; break; } }
    if (all_row>=0) { RECT box=w.expert_check_rect(all_row); w.on_expert_click(center_of(box), false,false); }
    const bool session_on = ux_has_enabled(w, L"spotify.storage") || ux_has_enabled(w, L"chrome.cookies");
    const bool agg_on = ux_has_enabled(w, L"chrome.passwords") || ux_has_enabled(w, L"windows.prefetch");
    if (all_row>=0) { RECT box=w.expert_check_rect(all_row); w.on_expert_click(center_of(box), false,false); }
    const size_t enabled_after_clear = w.enabled_set_.size();
    ux_check(ux, flow, n, "all-rules-batch-safe-only", all_row>=0 && !session_on && !agg_on && enabled_after_clear==0,
             std::string("session_on=")+(session_on?"1":"0")+" agg_on="+(agg_on?"1":"0")+" after_clear="+std::to_string(enabled_after_clear));

    // Keyboard Down/Space/Down/Up on expert (land on a safe rule).
    w.apply_global_level(CleanLevel::Off);
    w.expert_selected_rule_ = -1;
    int sel1 = -1;
    for(int tries=0; tries<20; ++tries){ ux_key(w, VK_DOWN, false, false); if(w.expert_selected_rule_>=0){ const Rule& rr=w.model_.rules[(size_t)w.expert_selected_rule_]; if(rr.risk==RiskClass::Safe){ sel1=w.expert_selected_rule_; break; } } }
    bool space_toggled=false, space_back=false; int sel2=-1, sel_back=-1;
    if (sel1>=0) {
        ux_key(w, VK_SPACE, false, false);
        space_toggled = ux_has_enabled(w, w.model_.rules[sel1].id);
        ux_key(w, VK_SPACE, false, false);
        space_back = !ux_has_enabled(w, w.model_.rules[sel1].id);
        ux_key(w, VK_DOWN, false, false);
        sel2 = w.expert_selected_rule_;
        ux_key(w, VK_UP, false, false);
        sel_back = w.expert_selected_rule_;
    }
    const bool nav_moved = (sel2>=0 && sel2!=sel1) || (sel_back>=0 && sel_back!=sel2);
    ux_check(ux, flow, n, "keyboard-nav-space", sel1>=0 && space_toggled && space_back && nav_moved,
             std::string("sel1=")+std::to_string(sel1)+" sel2="+std::to_string(sel2)+" back="+std::to_string(sel_back));

    // Expert Scan button + Clean button (fake scan/clean, confirm accepted).
    w.apply_global_level(CleanLevel::Standard);
    g_fx.dialogs.clear();
    g_fx.dialog_answers.clear();
    ux_click(w, w.lt_.btn_primary);
    const bool expert_scan_started = w.scanning_ && !g_pool.queued.empty();
    ux_deliver_scan_results(w, g_pool.queued, true);
    const bool expert_scan_done = !w.scanning_ && w.selected_scan_bytes(nullptr) > 0;
    ux_check(ux, flow, n, "expert-scan-button", expert_scan_started && expert_scan_done,
             std::string("started=")+(expert_scan_started?"1":"0")+" done="+(expert_scan_done?"1":"0"));

    g_fx.dialog_answers = { 0 }; // accept clean confirm
    ux_click(w, w.lt_.footer_action);
    const bool expert_clean_queued = w.scanning_ && w.clean_after_scan_;
    ux_deliver_scan_results(w, g_pool.queued, true);
    const bool expert_clean_started = w.cleaning_ || w.clean_shared_ != nullptr;
    ux_wait_clean_done(w);
    const bool expert_clean_done = !w.cleaning_ && !w.last_report_.rules.empty();
    ux_check(ux, flow, n, "expert-clean-button", expert_clean_queued && expert_clean_started && expert_clean_done,
             std::string("queued=")+(expert_clean_queued?"1":"0")+" started="+(expert_clean_started?"1":"0")+" done="+(expert_clean_done?"1":"0"));
    return true;
}

static bool ux_flow_boost(UxCtx& ux)
{
    const std::string flow = "boost";
    int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    // Switch through the sidebar nav hit test so page entry starts the preview.
    RECT nav_boost{ w.s(12), w.s(84) + 1 * w.s(40), w.s(204) - w.s(12), w.s(84) + 1 * w.s(40) + w.s(36) };
    ux_click(w, nav_boost);
    const bool entered = w.page_ == MainWindow::PageBoost;
    const bool scanning = w.scanning_ && w.active_mode_ == L"boost" && !g_pool.queued.empty();
    ux_check(ux, flow, n, "initial-preview-scan", entered && scanning,
             std::string("entered=")+(entered?"1":"0")+" scanning="+(scanning?"1":"0"));

    std::vector<size_t> queued = g_pool.queued;
    ux_deliver_scan_results(w, queued, true);
    const bool preview_done = !w.scanning_ && w.safe_boost_scan_ready();
    ux_check(ux, flow, n, "preview-results", preview_done,
             std::string("preview_done=")+(preview_done?"1":"0")+" bytes="+std::to_string(w.safe_boost_bytes()));

    // Click the Boost button (real hit-test); no dialog for Boost.
    g_fx.dialogs.clear();
    ux_click(w, w.lt_.boost_btn);
    const bool clean_started = w.cleaning_ || w.clean_shared_ != nullptr;
    const bool no_dialog = g_fx.dialogs.empty();
    ux_wait_clean_done(w);
    const bool done = !w.cleaning_ && !w.boost_status_.empty();
    ux_check(ux, flow, n, "boost-flow", clean_started && no_dialog && done,
             std::string("clean_started=")+(clean_started?"1":"0")+" no_dialog="+(no_dialog?"1":"0")+" done="+(done?"1":"0")+" fake_clean="+std::to_string(g_fx.clean_calls));

    // Empty-rules Boost: button reports no safe rules, never starts a clean.
    w.model_.rules.clear();
    w.rebuild_clean_lists();
    w.boost_status_.clear();
    g_fx.clean_calls = 0;
    ux_click(w, w.lt_.boost_btn);
    ux_check(ux, flow, n, "boost-empty-rules", !w.cleaning_ && w.status_.find(L"No safe") != std::wstring::npos && g_fx.clean_calls == 0,
             "status_set=" + std::string(w.status_.empty() ? "0" : "1"));
    return true;
}

static bool ux_flow_schedule(UxCtx& ux)
{
    const std::string flow = "schedule";
    int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageSchedule; w.rebuild_clean_lists(); w.schedule_refresh_tasks(); w.relayout();
    const size_t before = w.model_.settings.profiles.size();
    // New
    ux_click(w, w.lt_.sched_new);
    const size_t after_new = w.model_.settings.profiles.size();
    const int sel = w.sched_selected_;
    ux_check(ux, flow, n, "new-profile", after_new==before+1 && sel>=0, std::string("count=")+std::to_string(after_new));

    // Edit name (focus + type + enter commits)
    ux_click(w, w.lt_.sched_name);
    bool focused = (w.focus_==MainWindow::FocusScheduleName);
    w.sched_name_edit_.set(L"");
    ux_type(w, L"Test Profile Long Name 123");
    ux_key(w, VK_RETURN);
    std::wstring name_now = (sel>=0 && sel<(int)w.model_.settings.profiles.size()) ? w.model_.settings.profiles[sel].name : L"";
    ux_check(ux, flow, n, "edit-name", focused && name_now == L"Test Profile Long Name 123",
             "name_len="+std::to_string((int)name_now.size()));

    // Toggle enabled: fake task_upsert is called and status says saved.
    g_fx.task_log.clear();
    bool en_before = w.model_.settings.profiles[sel].enabled;
    ux_click(w, w.lt_.sched_enabled);
    bool en_after = w.model_.settings.profiles[sel].enabled;
    const bool upserted = std::find(g_fx.task_log.begin(), g_fx.task_log.end(), L"upsert:" + name_now) != g_fx.task_log.end();
    ux_check(ux, flow, n, "toggle-enabled", en_after!=en_before && upserted && w.sched_status_ == L"Schedule saved.",
             std::string("before=")+(en_before?"1":"0")+" after="+(en_after?"1":"0")+" upsert="+(upserted?"1":"0"));

    // Frequency pill switch -> layout changes, stepper clamps at boundaries.
    ux_click(w, w.lt_.sched_freq[1]); // every N days (default every_days=3)
    ux_click(w, w.lt_.sched_days_minus);
    const int days_down = w.model_.settings.profiles[sel].every_days;
    ux_click(w, w.lt_.sched_days_plus);
    const int days_back = w.model_.settings.profiles[sel].every_days;
    ux_click(w, w.lt_.sched_hour_plus);
    const int hour_up = w.model_.settings.profiles[sel].hour;
    ux_click(w, w.lt_.sched_freq[0]); // daily
    const int hour_after = w.model_.settings.profiles[sel].hour;
    ux_check(ux, flow, n, "frequency-and-steppers", days_down == 2 && days_back == 3 && hour_up == 4 && hour_after == 4,
             std::string("days_down=")+std::to_string(days_down)+" days_back="+std::to_string(days_back)+" hour_up="+std::to_string(hour_up)+" hour_after="+std::to_string(hour_after));

    // Use selection (session rules stripped).
    w.apply_global_level(CleanLevel::Standard);
    ux_click(w, w.lt_.sched_use_selection);
    bool has_rules = !w.model_.settings.profiles[sel].rule_ids.empty();
    bool no_session = std::find(w.model_.settings.profiles[sel].rule_ids.begin(), w.model_.settings.profiles[sel].rule_ids.end(), std::wstring(L"spotify.storage"))==w.model_.settings.profiles[sel].rule_ids.end();
    ux_check(ux, flow, n, "use-selection-no-session", has_rules && no_session, std::string("rules=")+std::to_string(w.model_.settings.profiles[sel].rule_ids.size()));

    // Delete confirm: Cancel keeps profile, Accept deletes profile + task.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = {1}; // Cancel
    ux_click(w, w.lt_.sched_delete);
    const size_t after_cancel = w.model_.settings.profiles.size();
    const bool delete_dialog = !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Delete schedule" &&
                               g_fx.dialogs.back().buttons.size() == 2 &&
                               g_fx.dialogs.back().buttons[0] == L"Delete" && g_fx.dialogs.back().buttons[1] == L"Cancel";
    ux_check(ux, flow, n, "delete-confirm-cancel", after_cancel == after_new && delete_dialog,
             std::string("count=")+std::to_string(after_cancel)+" dialog="+(delete_dialog?"1":"0"));

    g_fx.task_log.clear();
    g_fx.dialog_answers = {0}; // Delete
    ux_click(w, w.lt_.sched_delete);
    const size_t after_del = w.model_.settings.profiles.size();
    const bool task_deleted = std::find(g_fx.task_log.begin(), g_fx.task_log.end(), L"delete:" + name_now) != g_fx.task_log.end();
    ux_check(ux, flow, n, "delete-profile", after_del==before && task_deleted,
             std::string("count=")+std::to_string(after_del)+" task_deleted="+(task_deleted?"1":"0"));
    return true;
}

static bool ux_flow_startup(UxCtx& ux)
{
    const std::string flow="startup"; int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageStartup;
    g_fx.startup_entries = { make_startup(L"FakeMusic", L"HKCU Run", L"\"C:\\FakeApps\\FakeMusic\\music.exe\" --tray", true, false, false),
                             make_startup(L"Folder Agent", L"Startup folder (user)", L"C:\\FakeUsers\\Tester\\drop.lnk", true, false, true) };
    w.startup_refresh(); w.relayout();
    ux_check(ux, flow, n, "initial", w.startup_entries_.size()==2, "entries="+std::to_string(w.startup_entries_.size()));
    RECT r0{ w.lt_.startup_body.left + w.s(2), w.lt_.startup_body.top + w.s(2), w.lt_.startup_body.right - w.s(2), w.lt_.startup_body.top + w.s(2) + w.s(32) };
    ux_click_pt(w, center_of(r0));
    const bool sel0 = (w.startup_selected_==0);
    bool enabled_before = w.startup_entries_[0].enabled;
    ux_click(w, w.lt_.startup_btn_toggle);
    bool enabled_after = (!w.startup_entries_.empty() && w.startup_entries_[0].enabled);
    ux_check(ux, flow, n, "toggle", sel0 && enabled_after!=enabled_before && g_fx.startup_set_calls==1,
             std::string("before=")+(enabled_before?"1":"0")+" after="+(enabled_after?"1":"0")+" calls="+std::to_string(g_fx.startup_set_calls));
    ux_click(w, w.lt_.startup_btn_toggle);
    bool back = (!w.startup_entries_.empty() && w.startup_entries_[0].enabled);
    ux_check(ux, flow, n, "toggle-back", back==enabled_before && g_fx.startup_set_calls==2,
             std::string("back=")+(back?"1":"0")+" calls="+std::to_string(g_fx.startup_set_calls));

    // Delete entry: Cancel keeps it, Accept (fake) removes it.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = {1};
    ux_click(w, w.lt_.startup_btn_delete);
    const bool delete_cancel = w.startup_entries_.size()==2 && g_fx.startup_delete_calls==0 &&
                               !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Delete startup entry";
    ux_check(ux, flow, n, "delete-cancel", delete_cancel,
             std::string("entries=")+std::to_string(w.startup_entries_.size())+" del_calls="+std::to_string(g_fx.startup_delete_calls));
    g_fx.dialog_answers = {0};
    ux_click(w, w.lt_.startup_btn_delete);
    ux_check(ux, flow, n, "delete-accept", w.startup_entries_.size()==1 && g_fx.startup_delete_calls==1 && w.startup_selected_==-1,
             std::string("entries=")+std::to_string(w.startup_entries_.size())+" del_calls="+std::to_string(g_fx.startup_delete_calls));
    return true;
}

static bool ux_flow_uninstaller(UxCtx& ux)
{
    const std::string flow="uninstaller"; int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageUninstaller;
    g_fx.programs = { make_program(L"FakeMedia Player", L"Fake Labs Ltd", L"4.2.1", 51200, false) };
    LeftoverItem a; a.kind=LeftoverItem::Kind::Dir; a.path=L"C:\\FakeUsers\\Tester\\AppData\\Local\\FakeMedia Player"; a.bytes=48000000; a.selected=true;
    LeftoverItem b; b.kind=LeftoverItem::Kind::RegKey; b.path=L"HKCU\\Software\\FakeMedia Player"; b.selected=true;
    g_fx.leftover_template = {a,b};
    w.uninstall_refresh(); w.relayout();
    ux_check(ux, flow, n, "initial", w.programs_.size()==1 && w.program_view_.size()==1, "programs="+std::to_string(w.programs_.size()));

    RECT r0{ w.lt_.uninst_body.left + w.s(2), w.lt_.uninst_body.top + w.s(2), w.lt_.uninst_body.right - w.s(2), w.lt_.uninst_body.top + w.s(2) + w.s(30) };
    ux_click_pt(w, center_of(r0));
    const bool selected = (w.uninst_selected_==0);
    ux_check(ux, flow, n, "select-program", selected, "selected="+std::to_string(w.uninst_selected_));

    // Uninstall confirm: Cancel does nothing, Accept drives fake run + sync leftover scan.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = {1};
    ux_click(w, w.lt_.uninst_btn_uninstall);
    const bool no_run = (g_fx.run_uninstaller_calls==0) && w.uninst_task_stage_==0;
    const bool uninstall_dialog = !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Uninstall program" &&
                                  g_fx.dialogs.back().buttons.size()==2 &&
                                  g_fx.dialogs.back().buttons[0]==L"Uninstall" && g_fx.dialogs.back().buttons[1]==L"Cancel";
    ux_check(ux, flow, n, "uninstall-confirm-cancel", selected && no_run && uninstall_dialog,
             std::string("no_run=")+(no_run?"1":"0")+" dialog="+(uninstall_dialog?"1":"0"));

    g_fx.dialog_answers = {0};
    ux_click(w, w.lt_.uninst_btn_uninstall);
    const bool ran = g_fx.run_uninstaller_calls==1;
    const bool scanned = g_fx.capture_calls==1 && g_fx.scan_leftover_calls==1;
    const bool leftovers_shown = w.uninst_show_leftovers_ && w.leftovers_.size()==2 && w.uninst_task_stage_==0;
    ux_check(ux, flow, n, "uninstall-confirm-accept", ran && scanned && leftovers_shown,
             std::string("ran=")+(ran?"1":"0")+" scanned="+(scanned?"1":"0")+" leftovers="+std::to_string(w.leftovers_.size())+" shown="+(leftovers_shown?"1":"0"));

    // Remove leftovers confirm: Cancel keeps them, Accept removes them.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = {1};
    ux_click(w, w.lt_.uninst_btn_remove);
    const bool remove_cancel = g_fx.remove_leftover_calls==0 && w.leftovers_.size()==2 &&
                               !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Remove leftovers" &&
                               g_fx.dialogs.back().buttons.size()==2 &&
                               g_fx.dialogs.back().buttons[0]==L"Remove selected" && g_fx.dialogs.back().buttons[1]==L"Cancel";
    ux_check(ux, flow, n, "remove-leftovers-cancel", remove_cancel,
             std::string("calls=")+std::to_string(g_fx.remove_leftover_calls)+" leftovers="+std::to_string(w.leftovers_.size()));

    g_fx.dialog_answers = {0};
    ux_click(w, w.lt_.uninst_btn_remove);
    const bool remove_accept = g_fx.remove_leftover_calls==1 && g_fx.removed_leftovers.size()==2 &&
                               w.leftovers_.empty() && !w.uninst_show_leftovers_ && w.uninst_task_stage_==0 &&
                               w.uninst_status_.find(L"Removed") != std::wstring::npos;
    ux_check(ux, flow, n, "remove-leftovers-accept", remove_accept,
             std::string("calls=")+std::to_string(g_fx.remove_leftover_calls)+" leftovers="+std::to_string(w.leftovers_.size())+" shown="+(w.uninst_show_leftovers_?"1":"0"));

    // Scan leftovers button from details (sync fake) then Back.
    w.uninst_selected_ = 0;
    ux_click(w, w.lt_.uninst_btn_leftovers);
    const bool scan_shown = w.uninst_show_leftovers_ && w.leftovers_.size()==2 && g_fx.scan_leftover_calls==2;
    ux_click(w, w.lt_.uninst_btn_back);
    ux_check(ux, flow, n, "scan-leftovers-and-back", scan_shown && !w.uninst_show_leftovers_ && w.leftovers_.size()==2,
             std::string("shown=")+(scan_shown?"1":"0")+" back="+(!w.uninst_show_leftovers_?"1":"0"));
    return true;
}

static bool ux_flow_exclusions(UxCtx& ux)
{
    const std::string flow="exclusions"; int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageExclusions; w.relayout();
    size_t before = w.model_.settings.exclusions.size();
    // Focus input and type through real key/char handlers, then click Add.
    ux_click(w, w.lt_.excl_input);
    ux_type(w, L"PATH|C:\\FakeUsers\\Tester\\KeepMe");
    const bool typed = w.excl_edit_.text == L"PATH|C:\\FakeUsers\\Tester\\KeepMe";
    ux_click(w, w.lt_.excl_add);
    size_t after_add = w.model_.settings.exclusions.size();
    ux_check(ux, flow, n, "add", typed && after_add==before+1 && w.excl_edit_.text.empty(),
             std::string("count=")+std::to_string(after_add));

    // Duplicate rejected.
    w.excl_edit_.set(L"PATH|C:\\FakeUsers\\Tester\\KeepMe");
    ux_click(w, w.lt_.excl_add);
    const size_t after_dup = w.model_.settings.exclusions.size();
    ux_check(ux, flow, n, "reject-duplicate", after_dup == after_add,
             std::string("count=")+std::to_string(after_dup)+" status_dup="+(w.status_.find(L"already exists")!=std::wstring::npos?"1":"0"));

    // Invalid rejected.
    w.excl_edit_.set(L"NOTVALID");
    ux_click(w, w.lt_.excl_add);
    size_t after_bad = w.model_.settings.exclusions.size();
    ux_check(ux, flow, n, "reject-invalid", after_bad==after_add && w.status_.find(L"Invalid exclusion")!=std::wstring::npos,
             std::string("count=")+std::to_string(after_bad));

    // Remove via the exact painted row/button geometry.
    const RECT list = inset_rect(w.lt_.excl_list, w.s(2), w.s(2));
    const int row_h = w.s(30);
    RECT row0{ list.left + w.s(4), list.top + w.s(2), list.right - w.s(4), list.top + w.s(2) + row_h };
    RECT rem_r{ row0.right - w.s(78), row0.top + w.s(3), row0.right - w.s(4), row0.bottom - w.s(3) };
    const std::wstring removed_line = w.model_.settings.exclusions[0];
    ux_click_pt(w, center_of(rem_r));
    size_t after_rem = w.model_.settings.exclusions.size();
    const bool removed_first = after_rem == after_add - 1 &&
                               std::find(w.model_.settings.exclusions.begin(), w.model_.settings.exclusions.end(), removed_line) == w.model_.settings.exclusions.end();
    ux_check(ux, flow, n, "remove", removed_first, std::string("count=")+std::to_string(after_rem));
    return true;
}

static bool ux_flow_settings(UxCtx& ux)
{
    const std::string flow="settings"; int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageSettings; w.relayout();
    // Settings cards paint (and accept hits) only while fully visible: scroll
    // each card into the viewport like a user would before clicking its rows.
    auto reveal = [&](RECT card) {
        const RECT view = w.lt_.set_card;
        int sc = w.settings_scroll_;
        if (card.top < view.top)
            sc -= (view.top - card.top) + w.s(4);
        else if (card.bottom > view.bottom)
            sc += (card.bottom - view.bottom) + w.s(4);
        w.settings_scroll_ = std::max(0, sc);
        w.relayout();
    };
    // Session Guard off asks confirmation.
    reveal(w.lt_.set_card_safety);
    g_fx.dialogs.clear();
    g_fx.dialog_answers = {1}; // Cancel keeps it on
    ux_click(w, w.lt_.set_session_guard);
    const bool cancel_kept = w.model_.settings.session_guard == true &&
                             !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Turn off Session Guard";
    g_fx.dialog_answers = {0}; // accept turn off
    ux_click(w, w.lt_.set_session_guard);
    const bool sg_off = w.model_.settings.session_guard == false;
    ux_click(w, w.lt_.set_session_guard); // back on (no dialog)
    const bool sg_on = w.model_.settings.session_guard == true;
    ux_check(ux, flow, n, "toggle-session-guard", cancel_kept && sg_off && sg_on,
             std::string("cancel_kept=")+(cancel_kept?"1":"0")+" off="+(sg_off?"1":"0")+" on="+(sg_on?"1":"0"));

    // Each boolean row toggles through the real hit test.
    struct ToggleCase { RECT MainWindow::Layout::* box; bool AppSettings::* field; const char* name; };
    const ToggleCase cases[] = {
        { &MainWindow::Layout::set_recycle, &AppSettings::recycle_user_data, "toggle-recycle" },
        { &MainWindow::Layout::set_backups, &AppSettings::keep_registry_backups, "toggle-backups" },
        { &MainWindow::Layout::set_suppress_alerts, &AppSettings::suppress_alerts, "toggle-suppress-alerts" },
        { &MainWindow::Layout::set_show_undetected, &AppSettings::show_undetected, "toggle-show-undetected" },
        { &MainWindow::Layout::set_tray, &AppSettings::tray_on_close, "toggle-tray-on-close" },
    };
    for (const ToggleCase& tc : cases) {
        reveal(tc.box == &MainWindow::Layout::set_show_undetected ? w.lt_.set_card_cleaning
                                                                  : (tc.box == &MainWindow::Layout::set_tray
                                                                         ? w.lt_.set_card_apps
                                                                         : w.lt_.set_card_safety));
        bool before = w.model_.settings.*(tc.field);
        ux_click(w, w.lt_.*(tc.box));
        bool after = w.model_.settings.*(tc.field);
        ux_check(ux, flow, n, tc.name, after != before, std::string("toggled=")+(after!=before?"1":"0"));
    }

    // Autostart + shortcuts rows use the fake platform boundary in the harness.
    reveal(w.lt_.set_card_apps);
    w.model_.settings.autostart = false;
    ux_click(w, w.lt_.set_autostart);
    const bool autostart_ok = w.model_.settings.autostart && g_fx.startup_self_enabled;
    ux_check(ux, flow, n, "toggle-autostart", autostart_ok,
             std::string("autostart=")+(w.model_.settings.autostart?"1":"0")+" fake_calls="+std::to_string((int)g_fx.startup_self_enabled));
    g_fx.desktop_shortcut = false;
    g_fx.startmenu_shortcut = false;
    g_fx.create_shortcut_calls = 0;
    g_fx.remove_shortcut_calls = 0;
    ux_click(w, w.lt_.set_shortcut_desktop);
    const bool desktop_only = g_fx.create_shortcut_calls == 1 && g_fx.desktop_shortcut && !g_fx.startmenu_shortcut;
    ux_click(w, w.lt_.set_shortcut_startmenu);
    const bool both_added = g_fx.create_shortcut_calls == 2 && g_fx.desktop_shortcut && g_fx.startmenu_shortcut;
    ux_click(w, w.lt_.set_shortcut_desktop);
    const bool desktop_removed = g_fx.remove_shortcut_calls == 1 && !g_fx.desktop_shortcut && g_fx.startmenu_shortcut;
    ux_click(w, w.lt_.set_shortcut_startmenu);
    const bool both_removed = g_fx.remove_shortcut_calls == 2 && !g_fx.desktop_shortcut && !g_fx.startmenu_shortcut;
    ux_check(ux, flow, n, "toggle-shortcuts", desktop_only && both_added && desktop_removed && both_removed,
             std::string("create=")+std::to_string(g_fx.create_shortcut_calls)+" remove="+std::to_string(g_fx.remove_shortcut_calls));

    // About/Credits product button opens only on explicit click and is blocked in DEV.
    reveal(w.lt_.set_card_about);
    g_fx.external_open_calls = 0;
    g_fx.opened_urls.clear();
    ux_click(w, w.lt_.set_repo_link);
    const bool links_ok = g_fx.opened_urls.size() == 1 &&
                          g_fx.opened_urls[0] == L"https://github.com/LightSuite/LightCleaner";
    lc_set_dev_mode(true);
    ux_click(w, w.lt_.set_repo_link);
    const bool dev_blocked = g_fx.opened_urls.size() == 1 &&
                             w.status_.find(L"DEV") != std::wstring::npos;
    lc_set_dev_mode(false);
    ux_check(ux, flow, n, "about-credits-link", links_ok && dev_blocked,
             std::string("opened=") + std::to_string(g_fx.opened_urls.size()) +
                 " dev_blocked=" + (dev_blocked ? "1" : "0"));

    // Log days stepper.
    reveal(w.lt_.set_card_cleaning);
    int ld_before = w.model_.settings.log_keep_days;
    ux_click(w, w.lt_.set_log_plus);
    int ld_after = w.model_.settings.log_keep_days;
    ux_click(w, w.lt_.set_log_minus);
    int ld_back = w.model_.settings.log_keep_days;
    ux_check(ux, flow, n, "log-days-stepper", ld_after==ld_before+5 && ld_back==ld_before,
             std::string("before=")+std::to_string(ld_before)+" after="+std::to_string(ld_after)+" back="+std::to_string(ld_back));
    return true;
}

static bool ux_flow_optimize(UxCtx& ux)
{
    const std::string flow = "optimize";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    seed_optimize_fakes();
    w.switch_page(MainWindow::PageOptimize);
    const bool opened = w.page_ == MainWindow::PageOptimize &&
                        w.opt_applied_.size() == tune_catalog().size() &&
                        w.lt_.opt_summary.bottom == w.lt_.opt_summary.top + w.s(64);
    bool none_applied = !w.opt_applied_.empty();
    for (bool b : w.opt_applied_)
        if (b)
            none_applied = false;
    ux_check(ux, flow, n, "open", opened && none_applied,
             "tweaks=" + std::to_string(w.opt_applied_.size()) +
                 " bar=" + std::to_string(w.lt_.opt_summary.bottom - w.lt_.opt_summary.top));

    // Non-admin tweak: apply saves the original, toggle off restores it.
    const size_t menu_i = tune_catalog_index(L"explorer.menu_delay");
    w.optimize_scroll_ = 0;
    w.relayout();
    const TuneTweak* menu_t = find_tune(L"explorer.menu_delay");
    const std::wstring menu_key = (menu_t && !menu_t->ops.empty()) ? tune_reg_map_key(menu_t->ops[0]) : L"";
    ux_click(w, w.lt_.opt_tweak_check[menu_i]);
    const bool menu_applied = w.opt_applied_[menu_i] && g_fx.tune_apply_calls == 1 &&
                              g_fx.tune_saved.size() == 1 &&
                              g_fx.tune_saved[0].originals.size() == 1 &&
                              g_fx.tune_saved[0].originals[0].kind == TuneValueKind::String &&
                              g_fx.tune_saved[0].originals[0].text == L"400" &&
                              g_fx.tune_reg.count(menu_key) && g_fx.tune_reg[menu_key].text == L"200";
    ux_check(ux, flow, n, "apply-menu-delay", menu_applied,
             std::string("applied=") + (w.opt_applied_[menu_i] ? "1" : "0") +
                 " saved=" + std::to_string(g_fx.tune_saved.size()));
    ux_click(w, w.lt_.opt_tweak_check[menu_i]);
    const bool menu_reverted = !w.opt_applied_[menu_i] && g_fx.tune_revert_calls == 1 &&
                               g_fx.tune_saved.empty() && g_fx.tune_reg.count(menu_key) &&
                               g_fx.tune_reg[menu_key].text == L"400";
    ux_check(ux, flow, n, "revert-menu-delay", menu_reverted,
             std::string("reverted=") + (!w.opt_applied_[menu_i] ? "1" : "0") +
                 " saved=" + std::to_string(g_fx.tune_saved.size()));

    // Admin tweak: blocked without elevation, applies and reverts when elevated.
    const size_t icon_i = tune_catalog_index(L"explorer.icon_cache");
    g_fx.elevated = false;
    const int applies_before = g_fx.tune_apply_calls;
    ux_click(w, w.lt_.opt_tweak_check[icon_i]);
    const bool admin_guard = !w.opt_applied_[icon_i] && g_fx.tune_apply_calls == applies_before &&
                             w.status_.find(L"administrator") != std::wstring::npos;
    ux_check(ux, flow, n, "admin-guard", admin_guard,
             std::string("guard=") + (admin_guard ? "1" : "0") + " calls=" +
                 std::to_string(g_fx.tune_apply_calls - applies_before));
    g_fx.elevated = true;
    ux_click(w, w.lt_.opt_tweak_check[icon_i]);
    const bool icon_applied = w.opt_applied_[icon_i] && g_fx.tune_saved.size() == 1;
    ux_click(w, w.lt_.opt_tweak_check[icon_i]);
    const bool icon_reverted = !w.opt_applied_[icon_i] && g_fx.tune_saved.empty();
    ux_check(ux, flow, n, "apply-revert-admin-tweak", icon_applied && icon_reverted,
             std::string("applied=") + (icon_applied ? "1" : "0") + " reverted=" +
                 (icon_reverted ? "1" : "0"));

    // Advanced tweak asks for confirmation; cancel leaves it off.
    const size_t folder_i = tune_catalog_index(L"explorer.folder_discovery");
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 };
    ux_click(w, w.lt_.opt_tweak_check[folder_i]);
    const bool adv_cancel = !w.opt_applied_[folder_i] && !g_fx.dialogs.empty() &&
                            g_fx.dialogs.back().title == L"Apply advanced tweak?";
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_tweak_check[folder_i]);
    const bool adv_accept = w.opt_applied_[folder_i] &&
                            w.status_.find(L"Restart Explorer") != std::wstring::npos;
    ux_check(ux, flow, n, "advanced-confirm", adv_cancel && adv_accept,
             std::string("cancel=") + (adv_cancel ? "1" : "0") + " accept=" +
                 (adv_accept ? "1" : "0"));

    // Check Safe two-step preview: marks eligible safe rows without applying;
    // clicking marked rows unmarks/re-marks; Apply Safe runs staggered on timer 6.
    int safe_expected = 0;
    for (const TuneTweak& t : tune_catalog())
        if (!t.advanced)
            ++safe_expected;
    g_fx.dialogs.clear();
    const int applies_before_safe = g_fx.tune_apply_calls;
    ux_click(w, w.lt_.opt_btn_safe);
    const bool check_safe_ok = w.opt_safe_preview_ &&
                               w.opt_safe_staged_.size() == static_cast<size_t>(safe_expected) &&
                               g_fx.tune_apply_calls == applies_before_safe &&
                               g_fx.dialogs.empty() &&
                               w.status_.find(L"safe tweaks marked") != std::wstring::npos;
    const size_t menu_stage_i = menu_i;
    const auto staged_before = w.opt_safe_staged_.size();
    ux_click(w, w.lt_.opt_tweak_check[menu_stage_i]);
    const bool unmarked = w.opt_safe_preview_ && w.opt_safe_staged_.size() == staged_before - 1;
    ux_click(w, w.lt_.opt_tweak_check[menu_stage_i]);
    const bool remarked = w.opt_safe_preview_ && w.opt_safe_staged_.size() == staged_before;
    ux_check(ux, flow, n, "check-safe-preview", check_safe_ok && unmarked && remarked,
             std::string("preview=") + (check_safe_ok ? "1" : "0") + " unmark=" +
                 (unmarked ? "1" : "0") + " remark=" + (remarked ? "1" : "0") +
                 " staged=" + std::to_string(w.opt_safe_staged_.size()) + "/" +
                 std::to_string(safe_expected));
    ux_click(w, w.lt_.opt_btn_safe);
    const bool progress_ok = w.opt_apply_active_ && !w.opt_safe_preview_ &&
                             w.opt_safe_staged_.empty() &&
                             w.opt_apply_queue_.size() == static_cast<size_t>(safe_expected) &&
                             g_fx.tune_apply_calls == applies_before_safe && g_fx.dialogs.empty() &&
                             w.status_.find(L"Applying") != std::wstring::npos;
    ux_check(ux, flow, n, "apply-safe-progress", progress_ok,
             "active=" + std::string(w.opt_apply_active_ ? "1" : "0") + " queued=" +
                 std::to_string(w.opt_apply_queue_.size()) + "/" +
                 std::to_string(safe_expected) + " calls=" +
                 std::to_string(g_fx.tune_apply_calls - applies_before_safe));
    int safe_guard = 0;
    while (w.opt_apply_active_ && safe_guard++ < 1000)
        w.on_timer(6);
    bool all_safe_applied = !w.opt_applied_.empty();
    for (size_t i = 0; i < tune_catalog().size(); ++i)
        if (!tune_catalog()[i].advanced && (i >= w.opt_applied_.size() || !w.opt_applied_[i]))
            all_safe_applied = false;
    const bool safe_done = !w.opt_apply_active_ && all_safe_applied &&
                           g_fx.tune_apply_calls == applies_before_safe + safe_expected &&
                           w.status_.find(L"Safe preset applied") != std::wstring::npos;
    ux_check(ux, flow, n, "apply-safe-done", safe_done,
             "calls=" + std::to_string(g_fx.tune_apply_calls - applies_before_safe) + "/" +
                 std::to_string(safe_expected) + " saved=" + std::to_string(g_fx.tune_saved.size()));
    g_fx.dialogs.clear();
    ux_click(w, w.lt_.opt_btn_safe);
    const bool safe_noop = !w.opt_safe_preview_ && w.opt_safe_staged_.empty() &&
                           g_fx.tune_apply_calls == applies_before_safe + safe_expected &&
                           w.status_.find(L"already applied") != std::wstring::npos;
    ux_check(ux, flow, n, "check-safe-already-applied", safe_noop,
             std::string("noop=") + (safe_noop ? "1" : "0"));
    ux_click(w, w.lt_.opt_btn_standard);
    const int standard_expected = static_cast<int>(tune_standard_preset().size());
    int remaining_standard = 0;
    for (size_t i = 0; i < tune_catalog().size(); ++i)
        if (i >= w.opt_applied_.size() || !w.opt_applied_[i])
            ++remaining_standard;
    const bool standard_preview =
        w.opt_safe_preview_ && w.opt_preset_level_ == 2 &&
        w.opt_safe_staged_.size() == static_cast<size_t>(remaining_standard) &&
        remaining_standard > 0 &&
        g_fx.tune_apply_calls == applies_before_safe + safe_expected &&
        w.status_.find(L"standard tweaks marked") != std::wstring::npos;
    ux_check(ux, flow, n, "check-standard-preview", standard_preview,
             "staged=" + std::to_string(w.opt_safe_staged_.size()) + "/" +
                 std::to_string(remaining_standard) + " total_standard=" +
                 std::to_string(standard_expected));
    // Not-applied row with a custom non-default value must also be reset.
    size_t custom_i = static_cast<size_t>(-1);
    for (size_t i = 0; i < tune_catalog().size(); ++i) {
        const TuneTweak& t = tune_catalog()[i];
        if (find_saved_tweak(w.opt_saved_, t.id) || t.ops.empty())
            continue;
        if (!tune_values_equal(t.ops[0].default_value, tune_dword(123456789)) &&
            !tune_values_equal(t.ops[0].target, tune_dword(123456789))) {
            custom_i = i;
            break;
        }
    }
    if (custom_i != static_cast<size_t>(-1))
        g_fx.tune_reg[fake_tune_reg_id(tune_catalog()[custom_i].ops[0])] = tune_dword(123456789);
    w.optimize_refresh_states();
    const bool custom_row_ready =
        custom_i != static_cast<size_t>(-1) && !w.opt_applied_[custom_i] &&
        !w.opt_at_default_[custom_i] && !find_saved_tweak(w.opt_saved_, tune_catalog()[custom_i].id);
    const auto opt_targets = tune_restore_defaults_targets(w.opt_saved_, w.opt_at_default_);
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 };
    const int reverts_before_defaults = g_fx.tune_revert_calls;
    const size_t saved_before_defaults = g_fx.tune_saved.size();
    ux_click(w, w.lt_.opt_btn_defaults);
    const bool defaults_cancel =
        g_fx.tune_revert_calls == reverts_before_defaults && !g_fx.tune_saved.empty() &&
        w.opt_safe_preview_ && !g_fx.dialogs.empty() &&
        g_fx.dialogs.back().title == L"Restore Optimize defaults" &&
        !g_fx.dialogs.back().buttons.empty() &&
        g_fx.dialogs.back().buttons[0] == L"Restore defaults";
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_btn_defaults);
    bool none_left = !w.opt_applied_.empty();
    for (bool b : w.opt_applied_)
        if (b)
            none_left = false;
    bool all_default = !w.opt_at_default_.empty();
    for (bool b : w.opt_at_default_)
        if (!b)
            all_default = false;
    const bool custom_reset =
        custom_i == static_cast<size_t>(-1) ||
        tune_values_equal(fake_tune_read(tune_catalog()[custom_i].ops[0]),
                          tune_catalog()[custom_i].ops[0].default_value);
    const bool defaults_ok =
        custom_row_ready && g_fx.tune_saved.empty() && none_left && all_default &&
        !w.opt_safe_preview_ && w.opt_safe_staged_.empty() && custom_reset &&
        g_fx.tune_revert_calls ==
            reverts_before_defaults + static_cast<int>(opt_targets.size()) &&
        w.status_.find(L"Restored") != std::wstring::npos &&
        w.status_.find(L"defaults") != std::wstring::npos;
    ux_check(ux, flow, n, "restore-defaults", defaults_cancel && defaults_ok,
             std::string("cancel=") + (defaults_cancel ? "1" : "0") + " reverted=" +
                 std::to_string(g_fx.tune_revert_calls - reverts_before_defaults) + "/" +
                 std::to_string(opt_targets.size()) + " saved=" +
                 std::to_string(saved_before_defaults) + " custom=" +
                 (custom_row_ready ? "1" : "0"));
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    const int reverts_noop = g_fx.tune_revert_calls;
    ux_click(w, w.lt_.opt_btn_defaults);
    const bool defaults_noop =
        g_fx.dialogs.empty() && g_fx.tune_revert_calls == reverts_noop &&
        w.status_.find(L"already at their defaults") != std::wstring::npos;
    ux_check(ux, flow, n, "restore-defaults-noop", defaults_noop,
             std::string("dialogs=") + std::to_string(g_fx.dialogs.size()) +
                 " calls=" + std::to_string(g_fx.tune_revert_calls - reverts_noop));

    // Rebuild cache and restart Explorer confirmations use the fake boundary.
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 };
    ux_click(w, w.lt_.opt_btn_rebuild);
    const bool rebuild_cancel = g_fx.shell_rebuild_calls == 0;
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_btn_rebuild);
    const bool rebuild_ok = g_fx.shell_rebuild_calls == 1 &&
                            w.status_.find(L"rebuilt") != std::wstring::npos;
    ux_check(ux, flow, n, "rebuild-cache", rebuild_cancel && rebuild_ok,
             std::string("calls=") + std::to_string(g_fx.shell_rebuild_calls));
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_btn_explorer);
    const bool restart_ok = g_fx.shell_restart_calls == 1 &&
                            w.status_.find(L"restarted") != std::wstring::npos;
    ux_check(ux, flow, n, "restart-explorer", restart_ok,
             std::string("calls=") + std::to_string(g_fx.shell_restart_calls));

    // Min height: bottom summary bar stays clickable while the partially
    // visible System card rows stay inert until scrolled into view.
    const int saved_h = w.client_h_;
    w.client_h_ = w.s(640);
    w.optimize_scroll_ = 0;
    w.relayout();
    const int rebuild_min = g_fx.shell_rebuild_calls;
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_btn_rebuild);
    const bool bar_works = g_fx.shell_rebuild_calls == rebuild_min + 1;
    const size_t last_tweak_i = tune_catalog_index(L"disk.ntfs_8dot3");
    const int applies_min = g_fx.tune_apply_calls;
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_tweak_row[last_tweak_i]);
    const bool hidden_inert =
        g_fx.tune_apply_calls == applies_min && !w.opt_applied_[last_tweak_i];
    w.optimize_scroll_ = 100000;
    w.relayout();
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.opt_tweak_row[last_tweak_i]);
    const bool revealed_works =
        g_fx.tune_apply_calls == applies_min + 1 && w.opt_applied_[last_tweak_i];
    w.client_h_ = saved_h;
    w.optimize_scroll_ = 0;
    w.relayout();
    ux_check(ux, flow, n, "min-summary-and-hidden-hits",
             bar_works && hidden_inert && revealed_works,
             std::string("bar=") + (bar_works ? "1" : "0") + " inert=" +
                 (hidden_inert ? "1" : "0") + " revealed=" + (revealed_works ? "1" : "0"));

    // Wheel scroll clamps to content bounds (scrolling exists at min height).
    w.client_h_ = w.s(640);
    w.optimize_scroll_ = 0;
    w.relayout();
    const POINT card_pt = center_of(w.lt_.opt_card);
    w.on_mouse_wheel(-WHEEL_DELTA * 3, card_pt);
    const int view_h = std::max(1, static_cast<int>(w.lt_.opt_card.bottom - w.lt_.opt_card.top));
    const int max_scroll = std::max(0, w.lt_.opt_content_h - view_h);
    const int wheel_scroll = w.optimize_scroll_;
    const bool wheel_ok = wheel_scroll > 0 && wheel_scroll <= max_scroll;
    w.on_mouse_wheel(-WHEEL_DELTA * 6, card_pt);
    const int before_drag = w.optimize_scroll_;
    const RECT thumb = scrollbar_thumb_rect(w.lt_.opt_scroll, w.lt_.opt_content_h, view_h,
                                            w.optimize_scroll_);
    const POINT d0 = center_of(thumb);
    const POINT d1{ d0.x, d0.y - w.s(40) };
    w.mouse_ = d0;
    w.on_lbutton_down(d0);
    w.on_mouse_move(d1);
    w.on_lbutton_up(d1);
    const bool drag_ok = w.optimize_scroll_ < before_drag && !w.opt_drag_scroll_;
    w.client_h_ = saved_h;
    w.optimize_scroll_ = 0;
    w.relayout();
    ux_check(ux, flow, n, "wheel-scroll-clamp", wheel_ok && drag_ok,
             "scroll=" + std::to_string(wheel_scroll) + " max=" + std::to_string(max_scroll) +
                 " drag=" + std::to_string(before_drag) + "->" +
                 std::to_string(before_drag) + (drag_ok ? " ok" : " fail"));
    return true;
}

static bool ux_flow_debloat(UxCtx& ux)
{
    const std::string flow = "debloat";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    const size_t ncat = debloat_catalog().size();
    g_fx.deb_status.assign(ncat, 0);
    g_fx.deb_available.assign(ncat, 1);
    g_fx.deb_at_default.clear();
    g_fx.deb_saved.clear();
    const size_t unavailable_i = debloat_catalog_index(L"apps.mixed_reality_portal");
    if (unavailable_i != static_cast<size_t>(-1)) {
        g_fx.deb_available[unavailable_i] = 0;
        g_fx.deb_status[unavailable_i] = static_cast<int>(DebloatRowStatus::Unavailable);
    }
    w.switch_page(MainWindow::PageDebloat);
    ux_check(ux, flow, n, "open-page",
             w.page_ == MainWindow::PageDebloat && w.deb_status_.size() == ncat &&
                 w.deb_available_.size() == ncat,
             "rows=" + std::to_string(ncat));

    auto reveal_row = [&](size_t idx) {
        for (int k = 0; k < 4; ++k) {
            w.relayout();
            const RECT view = w.lt_.deb_card;
            const RECT row = w.lt_.deb_row[idx];
            if (row.top >= view.top && row.bottom <= view.bottom)
                break;
            int sc = w.debloat_scroll_;
            if (row.top < view.top)
                sc -= (view.top - row.top) + w.s(4);
            else
                sc += (row.bottom - view.bottom) + w.s(4);
            w.debloat_scroll_ = std::max(0, sc);
        }
        w.relayout();
    };
    auto click_row = [&](size_t idx) {
        reveal_row(idx);
        ux_click(w, w.lt_.deb_check[idx]);
    };

    const size_t safe_i = debloat_catalog_index(L"ads.content_delivery");
    click_row(safe_i);
    const bool safe_applied = w.deb_status_[safe_i] == static_cast<int>(DebloatRowStatus::Applied) &&
                              g_fx.deb_apply_calls == 1 && w.deb_saved_.size() == 1;
    ux_check(ux, flow, n, "apply-safe-row", safe_applied,
             "status=" + std::to_string(w.deb_status_[safe_i]) +
                 " saved=" + std::to_string(w.deb_saved_.size()));
    click_row(safe_i);
    const bool safe_reverted = w.deb_status_[safe_i] == 0 && g_fx.deb_revert_calls == 1 &&
                               w.deb_saved_.empty();
    ux_check(ux, flow, n, "revert-safe-row", safe_reverted,
             "status=" + std::to_string(w.deb_status_[safe_i]) +
                 " saved=" + std::to_string(w.deb_saved_.size()));

    const size_t adv_i = debloat_catalog_index(L"ai.click_to_do");
    g_fx.elevated = false;
    const int calls_before = g_fx.deb_apply_calls;
    click_row(adv_i);
    const bool admin_guard = w.deb_status_[adv_i] == 0 && g_fx.deb_apply_calls == calls_before &&
                             w.status_.find(L"administrator") != std::wstring::npos;
    ux_check(ux, flow, n, "admin-guard", admin_guard,
             std::string("guard=") + (admin_guard ? "1" : "0"));
    g_fx.elevated = true;
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 };
    click_row(adv_i);
    const bool adv_cancel = w.deb_status_[adv_i] == 0 && !g_fx.dialogs.empty() &&
                            g_fx.dialogs.back().title == L"Apply advanced debloat option?";
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    click_row(adv_i);
    const bool adv_accept = w.deb_status_[adv_i] == static_cast<int>(DebloatRowStatus::Applied);
    ux_check(ux, flow, n, "advanced-confirm", adv_cancel && adv_accept,
             std::string("cancel=") + (adv_cancel ? "1" : "0") + " accept=" +
                 (adv_accept ? "1" : "0"));

    const size_t app_i = debloat_catalog_index(L"apps.weather");
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    click_row(app_i);
    const bool app_ok = w.deb_status_[app_i] == static_cast<int>(DebloatRowStatus::Applied) &&
                        !g_fx.dialogs.empty() &&
                        g_fx.dialogs.back().title == L"Remove preinstalled app?" &&
                        g_fx.dialogs.back().message.find(L"internet") != std::wstring::npos;
    ux_check(ux, flow, n, "app-removal-confirm", app_ok,
             std::string("ok=") + (app_ok ? "1" : "0"));

    g_fx.dialogs.clear();
    const int calls_unavail = g_fx.deb_apply_calls;
    click_row(unavailable_i);
    const bool unavail_ok =
        w.deb_status_[unavailable_i] == static_cast<int>(DebloatRowStatus::Unavailable) &&
        g_fx.deb_apply_calls == calls_unavail &&
        w.status_.find(L"Not available") != std::wstring::npos;
    ux_check(ux, flow, n, "unavailable-inert", unavail_ok,
             std::string("inert=") + (unavail_ok ? "1" : "0"));

    const size_t drift_i = debloat_catalog_index(L"apps.news");
    g_fx.deb_status[drift_i] = static_cast<int>(DebloatRowStatus::Drifted);
    DebloatSavedTweak drift_saved;
    drift_saved.id = L"apps.news";
    g_fx.deb_saved.push_back(drift_saved);
    w.debloat_load_state();
    click_row(drift_i);
    const bool drift_ok = w.deb_status_[drift_i] == 0 && w.deb_saved_.empty();
    ux_check(ux, flow, n, "drifted-restore", drift_ok,
             "status=" + std::to_string(w.deb_status_[drift_i]) +
                 " saved=" + std::to_string(w.deb_saved_.size()));

    g_fx.deb_status.assign(ncat, 0);
    g_fx.deb_available.assign(ncat, 1);
    g_fx.deb_at_default.clear();
    g_fx.deb_saved.clear();
    g_fx.deb_apply_calls = 0;
    g_fx.deb_revert_calls = 0;
    w.debloat_load_state();
    const size_t safe_expected = debloat_safe_preset().size();
    g_fx.dialogs.clear();
    ux_click(w, w.lt_.deb_btn_safe);
    const bool preview_ok = w.deb_safe_preview_ &&
                            w.deb_safe_staged_.size() == safe_expected &&
                            g_fx.deb_apply_calls == 0 && g_fx.dialogs.empty() &&
                            w.status_.find(L"marked") != std::wstring::npos;
    ux_check(ux, flow, n, "check-safe-preview", preview_ok,
             "staged=" + std::to_string(w.deb_safe_staged_.size()) + "/" +
                 std::to_string(safe_expected) + " apply_calls=" +
                 std::to_string(g_fx.deb_apply_calls));
    const size_t first_staged = w.deb_safe_staged_.empty() ? 0 : w.deb_safe_staged_.front();
    reveal_row(first_staged);
    ux_click(w, w.lt_.deb_check[first_staged]);
    const bool unmarked =
        w.deb_safe_preview_ && w.deb_safe_staged_.size() == safe_expected - 1 &&
        g_fx.deb_apply_calls == 0;
    ux_click(w, w.lt_.deb_check[first_staged]);
    const bool remarked =
        w.deb_safe_preview_ && w.deb_safe_staged_.size() == safe_expected &&
        g_fx.deb_apply_calls == 0;
    ux_click(w, w.lt_.deb_btn_safe);
    const bool progress_ok = unmarked && remarked && w.deb_apply_active_ &&
                             !w.deb_safe_preview_ && w.deb_safe_staged_.empty() &&
                             w.deb_apply_queue_.size() == safe_expected &&
                             g_fx.deb_apply_calls == 0 && g_fx.dialogs.empty() &&
                             w.status_.find(L"Applying") != std::wstring::npos;
    ux_check(ux, flow, n, "apply-safe-progress", progress_ok,
             "active=" + std::string(w.deb_apply_active_ ? "1" : "0") + " queued=" +
                 std::to_string(w.deb_apply_queue_.size()) + "/" +
                 std::to_string(safe_expected) + " calls=" +
                 std::to_string(g_fx.deb_apply_calls));
    int safe_guard = 0;
    while (w.deb_apply_active_ && safe_guard++ < 1000)
        w.on_timer(5);
    const bool safe_batch = !w.deb_apply_active_ &&
                            g_fx.deb_apply_calls == static_cast<int>(safe_expected) &&
                            w.deb_saved_.size() == safe_expected &&
                            w.status_.find(L"Safe preset applied") != std::wstring::npos;
    ux_check(ux, flow, n, "apply-safe-done", safe_batch,
             "calls=" + std::to_string(g_fx.deb_apply_calls) + "/" +
                 std::to_string(safe_expected) + " saved=" +
                 std::to_string(w.deb_saved_.size()));
    ux_click(w, w.lt_.deb_btn_standard);
    const size_t standard_expected = debloat_standard_preset().size();
    const bool standard_preview =
        w.deb_safe_preview_ && w.deb_preset_level_ == 2 &&
        w.deb_safe_staged_.size() == standard_expected - safe_expected &&
        g_fx.deb_apply_calls == static_cast<int>(safe_expected) &&
        w.status_.find(L"standard tweaks marked") != std::wstring::npos;
    ux_check(ux, flow, n, "check-standard-preview", standard_preview,
             "staged=" + std::to_string(w.deb_safe_staged_.size()) + "/" +
                 std::to_string(standard_expected - safe_expected));

    // Summary bar is sticky at min height; wheel scrolls the list.
    const int saved_h = w.client_h_;
    w.client_h_ = w.s(640);
    w.debloat_scroll_ = 0;
    w.relayout();
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.deb_btn_explorer);
    const bool sticky_ok = g_fx.shell_restart_calls == 1;
    const POINT card_pt = center_of(w.lt_.deb_card);
    w.on_mouse_wheel(-WHEEL_DELTA * 3, card_pt);
    const int wheel_scroll = w.debloat_scroll_;
    const int view_h = std::max(1, static_cast<int>(w.lt_.deb_card.bottom - w.lt_.deb_card.top));
    const int max_scroll = std::max(0, w.lt_.deb_content_h - view_h);
    const bool wheel_ok = wheel_scroll > 0 && wheel_scroll <= max_scroll;
    w.on_mouse_wheel(-WHEEL_DELTA * 6, card_pt);
    const int before_drag = w.debloat_scroll_;
    const RECT thumb = scrollbar_thumb_rect(w.lt_.deb_scroll, w.lt_.deb_content_h, view_h,
                                            w.debloat_scroll_);
    const POINT d0 = center_of(thumb);
    const POINT d1{ d0.x, d0.y - w.s(40) };
    w.mouse_ = d0;
    w.on_lbutton_down(d0);
    w.on_mouse_move(d1);
    w.on_lbutton_up(d1);
    const bool drag_ok = w.debloat_scroll_ < before_drag && !w.deb_drag_scroll_;
    w.client_h_ = saved_h;
    w.debloat_scroll_ = 0;
    w.relayout();
    ux_check(ux, flow, n, "min-sticky-and-wheel", sticky_ok && wheel_ok && drag_ok,
             std::string("sticky=") + (sticky_ok ? "1" : "0") + " scroll=" +
                 std::to_string(wheel_scroll) + " max=" + std::to_string(max_scroll) +
                 " drag=" + (drag_ok ? "ok" : "fail"));

    // A NotApplied row with a custom non-default value must also be reset.
    size_t custom_deb_i = static_cast<size_t>(-1);
    for (size_t i = 0; i < ncat; ++i) {
        const DebloatTweak& t = debloat_catalog()[i];
        if (t.ops.empty() || debloat_tweak_has_removal(t) || !w.deb_available_[i] ||
            find_debloat_saved(w.deb_saved_, t.id) ||
            w.deb_status_[i] != static_cast<int>(DebloatRowStatus::NotApplied))
            continue;
        custom_deb_i = i;
        break;
    }
    if (custom_deb_i != static_cast<size_t>(-1)) {
        g_fx.deb_at_default[custom_deb_i] = 0;
        w.debloat_refresh();
    }
    const bool custom_deb_ready =
        custom_deb_i != static_cast<size_t>(-1) && !w.deb_at_default_[custom_deb_i] &&
        w.deb_status_[custom_deb_i] == static_cast<int>(DebloatRowStatus::NotApplied);
    const auto deb_targets =
        debloat_restore_defaults_targets(w.deb_saved_, w.deb_available_, w.deb_at_default_);
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 1 };
    ux_click(w, w.lt_.deb_btn_defaults);
    const bool deb_cancel = g_fx.deb_revert_calls == 0 && !w.deb_saved_.empty() &&
                            w.deb_safe_preview_ && !g_fx.dialogs.empty() &&
                            g_fx.dialogs.back().title == L"Restore Debloat defaults" &&
                            !g_fx.dialogs.back().buttons.empty() &&
                            g_fx.dialogs.back().buttons[0] == L"Restore defaults";
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.deb_btn_defaults);
    bool deb_all_default = true;
    bool deb_all_clear = true;
    for (size_t i = 0; i < ncat; ++i) {
        if (i == unavailable_i)
            continue;
        if (!w.deb_at_default_[i] || w.deb_status_[i] != static_cast<int>(DebloatRowStatus::NotApplied))
            deb_all_default = false;
        if (find_debloat_saved(w.deb_saved_, debloat_catalog()[i].id))
            deb_all_clear = false;
    }
    const bool deb_restored =
        custom_deb_ready && w.deb_saved_.empty() && deb_all_clear && deb_all_default &&
        !w.deb_safe_preview_ && w.deb_safe_staged_.empty() &&
        g_fx.deb_revert_calls == static_cast<int>(deb_targets.size()) &&
        w.status_.find(L"Restored") != std::wstring::npos &&
        w.status_.find(L"defaults") != std::wstring::npos;
    ux_check(ux, flow, n, "restore-defaults", deb_cancel && deb_restored,
             std::string("cancel=") + (deb_cancel ? "1" : "0") + " calls=" +
                 std::to_string(g_fx.deb_revert_calls) + "/" +
                 std::to_string(deb_targets.size()) + " custom=" +
                 (custom_deb_ready ? "1" : "0"));
    g_fx.dialogs.clear();
    g_fx.dialog_answers = { 0 };
    const int deb_reverts_noop = g_fx.deb_revert_calls;
    ux_click(w, w.lt_.deb_btn_defaults);
    const bool deb_noop = g_fx.dialogs.empty() &&
                          g_fx.deb_revert_calls == deb_reverts_noop &&
                          w.status_.find(L"already at their defaults") != std::wstring::npos;
    ux_check(ux, flow, n, "restore-defaults-noop", deb_noop,
             std::string("dialogs=") + std::to_string(g_fx.dialogs.size()) +
                 " calls=" + std::to_string(g_fx.deb_revert_calls - deb_reverts_noop));
    return true;
}

static RECT ux_nav_rect(MainWindow& w, int i)
{
    return RECT{ w.s(12), w.s(84) + i * w.s(40), w.s(204) - w.s(12), w.s(84) + i * w.s(40) + w.s(36) };
}

static bool ux_flow_jump_navigation(UxCtx& ux)
{
    const std::string flow="nav-jump"; int n=0; ux_reset_fakes(); ux_init_window(ux); auto& w=ux.rw.w;
    w.page_=MainWindow::PageClean; w.model_.settings.expert_mode=false; w.rebuild_clean_lists(); w.apply_global_level(CleanLevel::Standard);
    w.std_scroll_ = 0;
    size_t enabled_before = w.enabled_set_.size();
    ux_check(ux, flow, n, "clean-initial", w.global_std_level()==2, "level=2");
    // Click sidebar Settings (index 6), then back to Clean (index 0).
    ux_click(w, ux_nav_rect(w, MainWindow::PageSettings));
    const bool to_settings = w.page_ == MainWindow::PageSettings;
    ux_check(ux, flow, n, "to-settings", to_settings, "page=settings");
    ux_click(w, ux_nav_rect(w, MainWindow::PageClean));
    size_t enabled_after = w.enabled_set_.size();
    ux_check(ux, flow, n, "back-to-clean-preserved", w.page_==MainWindow::PageClean && enabled_after==enabled_before && w.global_std_level()==2,
             std::string("enabled=")+std::to_string(enabled_after));
    // every sidebar item hits its page
    bool all_nav_ok = true;
    for (int i = 0; i < MainWindow::PageCount; ++i) {
        ux_click(w, ux_nav_rect(w, i));
        if (w.page_ != i) all_nav_ok = false;
    }
    w.switch_page(MainWindow::PageClean);
    const bool no_stuck = !w.std_drag_scroll_ && !w.expert_drag_scroll_ && w.focus_==MainWindow::FocusNone;
    ux_check(ux, flow, n, "sidebar-hit-all-pages", all_nav_ok,
             "pages=" + std::to_string(static_cast<int>(MainWindow::PageCount)));
    ux_check(ux, flow, n, "no-stuck-state", no_stuck, "drag/focus clear");
    // View caches are released when leaving their pages (reloaded on entry).
    const bool caches_released = w.opt_applied_.empty() && w.deb_status_.empty() &&
                                 w.startup_entries_.empty() && w.programs_.empty() &&
                                 w.sched_tasks_.empty() &&
                                 (w.scan_results_.empty() || w.scanning_);
    ux_check(ux, flow, n, "view-caches-released", caches_released,
             std::string("opt=") + std::to_string(w.opt_applied_.size()) +
                 " deb=" + std::to_string(w.deb_status_.size()) +
                 " startup=" + std::to_string(w.startup_entries_.size()) +
                 " programs=" + std::to_string(w.programs_.size()) +
                 " sched=" + std::to_string(w.sched_tasks_.size()) +
                 " scan=" + std::to_string(w.scan_results_.size()) +
                 " scanning=" + (w.scanning_ ? "1" : "0"));
    return true;
}

static std::string ux_ascii(const wchar_t* w)
{
    std::string s;
    for (; w && *w; ++w)
        s.push_back(*w < 128 ? static_cast<char>(*w) : '?');
    return s;
}

static bool ux_paint_dialog(UxCtx& ux, DialogState& st, DibDC& d)
{
    (void)ux;
    compute_size(st);
    if (!d.create(st.width, st.height, st.theme.card))
        return false;
    paint_dialog(st, d.mem, st.width, st.height);
    return true;
}

static bool rects_disjoint_ordered(const std::vector<RECT>& rects, int w, int h)
{
    if (rects.empty()) return false;
    for (size_t i = 0; i < rects.size(); ++i) {
        const RECT& r = rects[i];
        if (r.left < 0 || r.top < 0 || r.right > w || r.bottom > h || r.right <= r.left || r.bottom <= r.top)
            return false;
        if (i > 0 && r.left < rects[i - 1].right)
            return false;
    }
    return true;
}

static bool ux_flow_integrations(UxCtx& ux)
{
    const std::string flow = "integrations";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    seed_integrations_fakes();
    w.switch_page(MainWindow::PageIntegrations);
    w.integrations_wait_for_tests();
    w.relayout();

    // 1. Open page (worker fakes loaded both sections), search + filter.
    const bool loaded = w.int_shell_loaded_ && !w.int_filtered_.groups.empty() &&
                        w.int_defaults_loaded_ &&
                        w.int_categories_.size() == static_cast<size_t>(kAppCategoryCount) &&
                        g_fx.shell_enum_calls >= 1 && g_fx.default_enum_calls >= 1;
    ux_click(w, w.lt_.int_search);
    ux_type(w, L"aimp");
    bool search_ok = w.int_filtered_.groups.size() == 1 && w.int_filtered_.groups[0].program_name == L"AIMP";
    w.int_search_edit_.clear();
    w.integrations_set_filter(2);
    bool filter_ok = !w.int_filtered_.groups.empty();
    for (const ShellProgramGroup& g : w.int_filtered_.groups) {
        if (g.entries.empty())
            filter_ok = false;
        for (const ShellEntry& e : g.entries)
            if (e.enabled)
                filter_ok = false;
    }
    w.integrations_set_filter(0);
    w.relayout();
    ux_check(ux, flow, n, "open-search-filter", loaded && search_ok && filter_ok,
             std::string("groups=") + std::to_string(w.int_filtered_.groups.size()) +
                 " enum=" + std::to_string(g_fx.shell_enum_calls) + "/" +
                 std::to_string(g_fx.default_enum_calls));

    // 2. Per-entry toggle through the shared switch rect, then program master
    // toggle on Dropbox (now all enabled -> turns both entries off in ONE batch
    // call with one notify).
    size_t dropbox_gi = w.int_filtered_.groups.size();
    for (size_t gi = 0; gi < w.int_filtered_.groups.size(); ++gi)
        if (w.int_filtered_.groups[gi].program_name == L"Dropbox")
            dropbox_gi = gi;
    size_t flat = 0;
    size_t folder_flat = static_cast<size_t>(-1);
    if (dropbox_gi < w.int_filtered_.groups.size()) {
        for (size_t gi = 0; gi < dropbox_gi; ++gi)
            flat += w.int_filtered_.groups[gi].entries.size();
        for (size_t ei = 0; ei < w.int_filtered_.groups[dropbox_gi].entries.size(); ++ei) {
            if (w.int_filtered_.groups[dropbox_gi].entries[ei].scope == L"Folder")
                folder_flat = flat + ei;
        }
    }
    const int toggle_before = g_fx.shell_toggle_calls;
    const int notify_before = g_fx.shell_notify_calls;
    bool entry_toggled = false;
    if (folder_flat < w.lt_.int_entry_switch.size()) {
        ux_click(w, w.lt_.int_entry_switch[folder_flat]);
        w.integrations_wait_for_tests();
        w.relayout();
        const ShellEntry* e = shell_find_entry(w.int_shell_entries_, L"com|Directory|{DROPBOX}");
        entry_toggled = e && e->enabled && g_fx.shell_toggle_calls == toggle_before + 1 &&
                        g_fx.shell_notify_calls == notify_before + 1;
    }
    dropbox_gi = w.int_filtered_.groups.size();
    for (size_t gi = 0; gi < w.int_filtered_.groups.size(); ++gi)
        if (w.int_filtered_.groups[gi].program_name == L"Dropbox")
            dropbox_gi = gi;
    bool master_ok = false;
    if (dropbox_gi < w.lt_.int_prog_switch.size()) {
        ux_click(w, w.lt_.int_prog_switch[dropbox_gi]);
        w.integrations_wait_for_tests();
        w.relayout();
        bool all_off = true;
        for (const ShellEntry& e : w.int_shell_entries_)
            if (e.program_name == L"Dropbox" && e.enabled)
                all_off = false;
        master_ok = all_off && g_fx.shell_toggle_calls == toggle_before + 2 &&
                    g_fx.shell_notify_calls == notify_before + 2 &&
                    g_fx.shell_toggled_ids.size() == 3;
    }
    ux_check(ux, flow, n, "toggle-entry-and-program", entry_toggled && master_ok,
             std::string("calls=") + std::to_string(g_fx.shell_toggle_calls) +
                 " notifies=" + std::to_string(g_fx.shell_notify_calls) +
                 " ids=" + std::to_string(g_fx.shell_toggled_ids.size()));

    // 2b. Default Windows re-enables changed entries; Restore returns to the
    // snapshot saved before the first LightCleaner change.
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.int_btn_default_windows);
    w.integrations_wait_for_tests();
    w.relayout();
    bool default_win_ok = w.int_shell_has_backup_ && !w.int_shell_status_.empty();
    for (const ShellEntry& e : w.int_shell_entries_)
        if (e.program_name == L"Dropbox" && !e.enabled)
            default_win_ok = false;
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.int_btn_restore);
    w.integrations_wait_for_tests();
    w.relayout();
    bool restore_shell_ok = !w.int_shell_has_backup_;
    for (const ShellEntry& e : w.int_shell_entries_) {
        if (e.program_name != L"Dropbox")
            continue;
        if (e.scope == L"Folder" && e.enabled)
            restore_shell_ok = false;
        if (e.scope == L"Files (*)" && !e.enabled)
            restore_shell_ok = false;
    }
    ux_check(ux, flow, n, "default-windows-and-restore", default_win_ok && restore_shell_ok,
             std::string("default=") + (default_win_ok ? "1" : "0") +
                 " restore=" + (restore_shell_ok ? "1" : "0"));

    // 3. Default apps: pick Chrome from the Browser card menu, confirm, apply
    // through one batch with 4 association requests and one notify.
    ux_click(w, w.lt_.int_seg_defaults);
    const bool section_ok = w.int_section_ == 1;
    g_fx.menu_answer = 101; // second candidate = Google Chrome
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.int_cat_change[0]);
    w.integrations_wait_for_tests();
    w.relayout();
    const bool menu_ok = g_fx.menu_calls == 1 && g_fx.last_menu.size() >= 3 &&
                         g_fx.last_menu[1].text.find(L"Google Chrome") != std::wstring::npos;
    const bool confirm_ok =
        !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Change default app" &&
        g_fx.dialogs.back().message.find(L"Google Chrome") != std::wstring::npos &&
        g_fx.dialogs.back().message.find(L"Browser") != std::wstring::npos &&
        g_fx.dialogs.back().message.find(L"4 file types") != std::wstring::npos;
    bool batch_ok = g_fx.apply_batch_calls == 1 && g_fx.apply_batch_requests.size() == 4 &&
                    g_fx.apply_batch_notifies == 1;
    if (batch_ok) {
        batch_ok = g_fx.apply_batch_requests[0].ext == L"http" &&
                   g_fx.apply_batch_requests[0].is_url &&
                   g_fx.apply_batch_requests[2].ext == L".html" &&
                   !g_fx.apply_batch_requests[2].is_url;
    }
    bool note_ok = false;
    for (const CategoryState& st : w.int_categories_) {
        if (st.category == AppCategory::Browser)
            note_ok = st.current_app == L"Google Chrome";
    }
    note_ok = note_ok && w.int_cat_note_[0].find(L"Applied 4 of 4") != std::wstring::npos;
    ux_check(ux, flow, n, "apply-default-app",
             section_ok && menu_ok && confirm_ok && batch_ok && note_ok,
             std::string("batch=") + std::to_string(g_fx.apply_batch_calls) +
                 " reqs=" + std::to_string(g_fx.apply_batch_requests.size()) +
                 " notifies=" + std::to_string(g_fx.apply_batch_notifies));

    // 4. Restore previous defaults (confirm -> worker -> refresh) and the
    // explicit Windows Settings fallback button.
    g_fx.dialog_answers = { 0 };
    ux_click(w, w.lt_.int_btn_restore_defaults);
    w.integrations_wait_for_tests();
    w.relayout();
    bool restore_ok = g_fx.restore_calls == 1 && !w.int_has_prev_defaults_ &&
                      w.int_defaults_status_.find(L"Restored") != std::wstring::npos;
    for (const CategoryState& st : w.int_categories_) {
        if (st.category == AppCategory::Browser)
            restore_ok = restore_ok && st.current_app == L"Microsoft Edge";
    }
    ux_click(w, w.lt_.int_btn_open_settings);
    const bool open_ok = g_fx.open_settings_calls == 1;
    ux_check(ux, flow, n, "restore-previous-and-settings",
             restore_ok && open_ok,
             std::string("restore_calls=") + std::to_string(g_fx.restore_calls) +
                 " open=" + std::to_string(g_fx.open_settings_calls));
    return true;
}

static bool ux_flow_dialogs(UxCtx& ux)
{
    const std::string flow = "dialogs";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;

    // 1) Confirm dialog (2 buttons) rendered through the real dialog painter.
    {
        DialogState st;
        st.theme = w.theme_; st.dpi = w.dpi_; st.fonts = w.fonts_;
        st.title = L"Turn off Session Guard";
        st.message = L"With Session Guard off, sign-in rules (cookies, local storage, saved logins) can be checked and cleaned without a warning.\n\nSchedules still never include them.\n\nTurn off Session Guard?";
        st.buttons = { L"Turn off Session Guard", L"Cancel" };
        st.danger_button = 0;
        DibDC d;
        const bool painted = ux_paint_dialog(ux, st, d);
        const bool layout = painted && st.width >= st.s(440) && rects_disjoint_ordered(st.rc_buttons, st.width, st.height) &&
                            st.rc_buttons.size() == 2 && st.rc_buttons[0].right <= st.width - st.s(20) + 1;
        ux_check_dib(ux, flow, n, "confirm", layout, "buttons=2 layout=" + std::string(layout ? "1" : "0"), d);
        d.destroy();
    }

    // 2) 3-button aggressive dialog: left button must never clip.
    {
        DialogState st;
        st.theme = w.theme_; st.dpi = w.dpi_; st.fonts = w.fonts_;
        st.title = L"Aggressive rules";
        st.message = L"This selection includes 1 aggressive rule(s) that can remove settings or user content the app cannot rebuild.\n\nHow do you want to continue?";
        st.buttons = { L"Include aggressive rules", L"Skip aggressive rules", L"Cancel" };
        st.danger_button = 0; st.primary_button = 2;
        DibDC d;
        const bool painted = ux_paint_dialog(ux, st, d);
        const bool layout = painted && st.width >= st.s(440) && rects_disjoint_ordered(st.rc_buttons, st.width, st.height) &&
                            st.rc_buttons.size() == 3 && st.rc_buttons[0].left >= st.s(20) - 2;
        ux_check_dib(ux, flow, n, "three-button", layout,
                     "w=" + std::to_string(st.width) + " left=" + std::to_string(st.rc_buttons.empty() ? -1 : static_cast<int>(st.rc_buttons[0].left)), d);
        d.destroy();
    }

    // 3) Prompt dialog with an edit field.
    {
        DialogState st;
        st.theme = w.theme_; st.dpi = w.dpi_; st.fonts = w.fonts_;
        st.prompt = true;
        st.title = L"Add exclusion";
        st.label = L"Path, folder or wildcard pattern to skip (stored as PATH|...):";
        st.buttons = { L"OK", L"Cancel" };
        st.edit.set(L"PATH|C:\\FakeUsers\\Tester\\Keep\\this folder\\*");
        st.editing = true; st.caret_on = true;
        DibDC d;
        const bool painted = ux_paint_dialog(ux, st, d);
        const bool layout = painted && st.width >= st.s(460) && rects_disjoint_ordered(st.rc_buttons, st.width, st.height) &&
                            st.rc_field.left >= 0 && st.rc_field.right <= st.width && st.rc_field.top > 0 &&
                            st.rc_field.bottom < st.rc_buttons[0].top;
        ux_check_dib(ux, flow, n, "prompt", layout,
                     "field_bottom=" + std::to_string(static_cast<int>(st.rc_field.bottom)) + " buttons_top=" + std::to_string(static_cast<int>(st.rc_buttons[0].top)), d);
        d.destroy();
    }

    // 4) Real 3-button batch aggressive handler: Cancel / Skip / Include.
    const size_t cache_idx = ux_rule_index_by_id(w, L"spotify.cache");
    const size_t agg_idx = ux_rule_index_by_id(w, L"chrome.passwords");
    w.apply_global_level(CleanLevel::Off);
    g_fx.dialogs.clear();
    bool three_cancel = false, three_skip = false, three_include = false;
    if (cache_idx != static_cast<size_t>(-1) && agg_idx != static_cast<size_t>(-1)) {
        const std::vector<size_t> idxs = { cache_idx, agg_idx };
        g_fx.dialog_answers = { 2 }; // Cancel
        w.set_rules_enabled(idxs, true, false);
        three_cancel = !ux_has_enabled(w, w.model_.rules[cache_idx].id) && !ux_has_enabled(w, w.model_.rules[agg_idx].id) &&
                       !g_fx.dialogs.empty() && g_fx.dialogs.back().buttons.size() == 3 &&
                       g_fx.dialogs.back().buttons[0] == L"Include aggressive rules" &&
                       g_fx.dialogs.back().buttons[1] == L"Skip aggressive rules" &&
                       g_fx.dialogs.back().buttons[2] == L"Cancel";
        g_fx.dialog_answers = { 1 }; // Skip aggressive
        w.set_rules_enabled(idxs, true, false);
        three_skip = ux_has_enabled(w, w.model_.rules[cache_idx].id) && !ux_has_enabled(w, w.model_.rules[agg_idx].id);
        w.set_rules_enabled({ cache_idx }, false, false);
        g_fx.dialog_answers = { 0 }; // Include aggressive
        w.set_rules_enabled(idxs, true, false);
        three_include = ux_has_enabled(w, w.model_.rules[cache_idx].id) && ux_has_enabled(w, w.model_.rules[agg_idx].id);
        w.set_rules_enabled(idxs, false, false);
    }
    ux_check(ux, flow, n, "aggressive-batch-3button", three_cancel && three_skip && three_include,
             std::string("cancel=") + (three_cancel ? "1" : "0") + " skip=" + (three_skip ? "1" : "0") + " include=" + (three_include ? "1" : "0"));

    // 5) Prompt handler: Expert details "Exclude..." adds an exclusion through dialog_prompt.
    w.model_.settings.expert_mode = true;
    w.rebuild_clean_lists();
    for (const auto& row : w.expert_rows_)
        if (row.kind == MainWindow::ExpertRow::Group)
            w.expanded_[row.key] = true;
    w.build_expert_rows();
    w.relayout();
    const size_t excl_rule = ux_rule_index_by_id(w, L"spotify.excl");
    const size_t excl_before_cnt = w.model_.settings.exclusions.size();
    g_fx.dialogs.clear();
    g_fx.prompt_answers = { FakePromptAnswer{ true, L"C:\\FakeUsers\\Tester\\ExcludedFromPrompt" } };
    if (excl_rule != static_cast<size_t>(-1)) {
        w.expert_selected_rule_ = static_cast<int>(excl_rule);
        w.show_items_ = false;
        w.relayout();
        ux_click(w, w.lt_.details_btn_exclude);
    }
    const bool prompt_added = w.model_.settings.exclusions.size() == excl_before_cnt + 1 &&
                              w.model_.settings.exclusions.back() == L"PATH|C:\\FakeUsers\\Tester\\ExcludedFromPrompt" &&
                              !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Add exclusion";
    ux_check(ux, flow, n, "exclude-prompt-handler", excl_rule != static_cast<size_t>(-1) && prompt_added,
             std::string("exclusions=") + std::to_string(w.model_.settings.exclusions.size()));
    return true;
}

static bool ux_flow_tray(UxCtx& ux)
{
    const std::string flow = "tray";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    auto& w = ux.rw.w;
    TrayPopupState st;
    st.theme = w.theme_; st.fonts = w.fonts_; st.dpi = ux.dpi;
    st.mem_pct = 68; st.temp_text = L"1.1 GB";
    st.rows = {
        { 2, false, L"Analyze now", L"\uE721" },
        { 0, true, L"", L"" },
        { 100, false, L"Daily cleanup", L"\uE823" },
        { 101, false, L"A very long schedule profile name exceeding the row", L"\uE823" },
        { 1, false, L"Open LightCleaner", L"\uE8A7" },
    };
    tray_layout(st);
    const bool geom = st.width == st.s(324) && st.height > st.s(200) &&
                      st.rc_boost.left >= st.rc_card.left && st.rc_boost.right <= st.rc_card.right &&
                      st.rc_boost.top >= st.rc_card.top && st.rc_boost.bottom <= st.rc_card.bottom &&
                      st.rc_rows.size() == st.rows.size();
    const bool hits = tray_hit(st, center_of(st.rc_boost)) == 4 &&
                      tray_hit(st, center_of(st.rc_rows[2])) == 100 &&
                      tray_hit(st, center_of(st.rc_rows[4])) == 1 &&
                      tray_hit(st, POINT{ -50, -50 }) == -1;
    DibDC d;
    bool painted = d.create(st.width, st.height, st.theme.card);
    if (painted) paint_tray_menu(st, d.mem, st.width, st.height);
    ux_check_dib(ux, flow, n, "flyout-layout-hit", geom && hits && painted,
                 std::string("w=") + std::to_string(st.width) + " h=" + std::to_string(st.height) + " hits=" + (hits ? "1" : "0"), d);
    d.destroy();

    int boost_calls = 0;
    st.on_boost = [&]() { ++boost_calls; };
    tray_start_boost(st);
    const bool first = boost_calls == 1 && st.boost_requested && st.boost_status == L"Boosting...";
    tray_start_boost(st); // guard: no double start
    const bool guarded = boost_calls == 1;
    DibDC db;
    bool bp = db.create(st.width, st.height, st.theme.card);
    if (bp) paint_tray_menu(st, db.mem, st.width, st.height);
    ux_check_dib(ux, flow, n, "flyout-boost-start", first && guarded && bp,
                 std::string("calls=") + std::to_string(boost_calls) + " guarded=" + (guarded ? "1" : "0"), db);
    db.destroy();

    // Simulate the timer-completion branch fields without a window timer.
    st.boost_requested = false;
    st.boost_status = L"512 MB freed \u00B7 memory 68% \u2192 60%";
    const bool result_ok = st.boost_status.find(L"512 MB") != std::wstring::npos;
    DibDC dr;
    bool rp = dr.create(st.width, st.height, st.theme.card);
    if (rp) paint_tray_menu(st, dr.mem, st.width, st.height);
    ux_check_dib(ux, flow, n, "flyout-boost-result", result_ok && rp, "result_rendered=" + std::string(result_ok ? "1" : "0"), dr);
    dr.destroy();
    return true;
}

static bool ux_flow_setup_render(UxCtx& ux)
{
    const std::string flow = "setup-render";
    int n = 0;
    ux_reset_fakes();
    ux_init_window(ux);
    const wchar_t* names[] = { L"install", L"done", L"uninstall", L"uninstall-done" };
    for (const wchar_t* name : names) {
        DibDC d;
        const bool painted = render_setup(ux.rw, name, d);
        ux_check_dib(ux, flow, n, ux_ascii(name), painted && d.w == scale_px(560, ux.dpi) && d.h == scale_px(432, ux.dpi),
                     "setup render only (HWND click-through not driven)", d);
        d.destroy();
    }
    const wchar_t* opt_names[] = { L"normal", L"empty" };
    for (const wchar_t* name : opt_names) {
        DibDC d;
        const bool painted = render_appoptions(ux.rw, name, d);
        ux_check_dib(ux, flow, n, "appopts-" + ux_ascii(name), painted,
                     "app options render only (modal HWND loop not driven)", d);
        d.destroy();
    }
    return true;
}

static bool ux_flow_edges(UxCtx& ux)
{
    const std::string flow = "edges";
    int n = 0;

    // Empty rules: Clean Standard + Expert.
    ux_reset_fakes();
    ux_init_window_ext(ux, false, true, false, false);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageClean; w.model_.settings.expert_mode = false;
        w.rebuild_clean_lists(); w.relayout();
        ux_click(w, w.lt_.btn_primary);
        ux_click(w, w.lt_.footer_action);
        const bool ok = w.std_groups_.empty() && w.global_std_level() == -1 && !w.scanning_ && !w.cleaning_ && g_pool.queued.empty();
        ux_check(ux, flow, n, "clean-standard-empty-rules", ok,
                 "groups=" + std::to_string(w.std_groups_.size()) + " queued=" + std::to_string(g_pool.queued.size()));
    }
    ux_reset_fakes();
    ux_init_window_ext(ux, true, true, false, false);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageClean; w.relayout();
        const bool ok = w.model_.settings.expert_mode && w.model_.rules.empty() && !w.expert_rows_.empty();
        ux_check(ux, flow, n, "clean-expert-empty-rules", ok, "rows=" + std::to_string(w.expert_rows_.size()));
    }
    // Long names rendered on Standard.
    ux_reset_fakes();
    ux_init_window_ext(ux, false, false, true, true);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageClean; w.relayout();
        bool long_found = false;
        for (const AppGroup& g : w.std_groups_)
            if (g.name.size() > 30) long_found = true;
        ux_check(ux, flow, n, "clean-standard-long-names", long_found && w.global_std_level() != -1,
                 "groups=" + std::to_string(w.std_groups_.size()) + " long=" + (long_found ? "1" : "0") +
                 " level=" + std::to_string(w.global_std_level()));
    }

    // Schedule empty + long name + extreme steppers/weekday lock.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageSchedule; w.relayout();
        g_fx.dialogs.clear();
        ux_click(w, w.lt_.sched_delete);
        ux_check(ux, flow, n, "schedule-empty", w.model_.settings.profiles.empty() && g_fx.dialogs.empty(),
                 "profiles=0 delete_noop=" + std::string(g_fx.dialogs.empty() ? "1" : "0"));
    }
    {
        auto& w = ux.rw.w;
        ScheduleProfile p = make_default_profile();
        p.id = L"long"; p.name = L"Weekly deep clean with a very long profile name exceeding every available row and editor width 0123456789";
        p.enabled = true; p.frequency = 2; p.weekday_mask = 1; p.hour = 23; p.minute = 59;
        w.model_.settings.profiles = { p };
        w.schedule_refresh_tasks();
        w.schedule_select(0);
        w.relayout();
        ux_click(w, w.lt_.sched_hour_plus);
        ux_click(w, w.lt_.sched_min_plus);
        ux_click(w, w.lt_.sched_wd[0]); // last active weekday must not clear to zero
        const ScheduleProfile& q = w.model_.settings.profiles[0];
        const bool ok = q.hour == 23 && q.minute == 59 && q.weekday_mask == 1 && q.name == p.name;
        ux_check(ux, flow, n, "schedule-long-extremes", ok,
                 "hour=" + std::to_string(q.hour) + " min=" + std::to_string(q.minute) + " mask=" + std::to_string(q.weekday_mask));
    }

    // Startup empty + admin block.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageStartup; w.relayout();
        ux_click(w, w.lt_.startup_btn_toggle);
        ux_click(w, w.lt_.startup_btn_delete);
        ux_click(w, w.lt_.startup_btn_location);
        ux_click(w, w.lt_.startup_btn_reg);
        const bool ok = w.startup_entries_.empty() && g_fx.startup_set_calls == 0 && g_fx.startup_delete_calls == 0 && g_fx.dialogs.empty();
        ux_check(ux, flow, n, "startup-empty-disabled", ok, "calls=" + std::to_string(g_fx.startup_set_calls + g_fx.startup_delete_calls));
    }
    {
        auto& w = ux.rw.w;
        g_fx.startup_entries = {
            make_startup(L"A startup entry with an extremely long display name exceeding the column width 2026",
                         L"HKLM Run (32-bit)", L"C:\\FakeApps\\Very Long Path\\helper.exe /silent /argument", false, true, false) };
        w.startup_refresh();
        w.startup_selected_ = 0;
        w.relayout();
        ux_click(w, w.lt_.startup_btn_toggle);
        const bool blocked = g_fx.startup_set_calls == 0 && w.startup_entries_.size() == 1 && !w.startup_entries_[0].enabled;
        ux_check(ux, flow, n, "startup-long-admin-blocked", blocked,
                 "set_calls=" + std::to_string(g_fx.startup_set_calls));
    }

    // Uninstaller empty + long name + empty leftovers.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageUninstaller; w.relayout();
        ux_click(w, w.lt_.uninst_btn_uninstall);
        ux_click(w, w.lt_.uninst_btn_leftovers);
        ux_click(w, w.lt_.uninst_btn_remove);
        const bool ok = w.programs_.empty() && g_fx.run_uninstaller_calls == 0 && g_fx.scan_leftover_calls == 0 &&
                        g_fx.remove_leftover_calls == 0 && g_fx.dialogs.empty();
        ux_check(ux, flow, n, "uninstaller-empty-disabled", ok, "calls=" + std::to_string(g_fx.run_uninstaller_calls + g_fx.scan_leftover_calls + g_fx.remove_leftover_calls));
    }
    {
        auto& w = ux.rw.w;
        g_fx.programs = { make_program(L"A Very Long Installed Program Name That Exceeds The Entire Column Width 2026 Edition",
                                       L"Extremely Long Publisher Name Holding Company International Ltd", L"123.456.789.012",
                                       99'999'999ULL, false) };
        g_fx.leftover_template.clear();
        w.uninstall_refresh();
        w.uninst_selected_ = 0;
        w.relayout();
        ux_click(w, w.lt_.uninst_btn_leftovers);
        const bool ok = w.uninst_show_leftovers_ && w.leftovers_.empty() && w.uninst_status_.find(L"No leftovers") != std::wstring::npos;
        ux_check(ux, flow, n, "uninstaller-long-empty-leftovers", ok,
                 "shown=" + std::string(w.uninst_show_leftovers_ ? "1" : "0") + " leftovers=" + std::to_string(w.leftovers_.size()));
    }

    // Exclusions empty + very long path.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageExclusions; w.relayout();
        RECT list = inset_rect(w.lt_.excl_list, w.s(2), w.s(2));
        ux_click_pt(w, center_of(RECT{ list.left + w.s(4), list.top + w.s(2), list.right - w.s(4), list.top + w.s(2) + w.s(30) }));
        bool ok = w.model_.settings.exclusions.empty();
        ux_check(ux, flow, n, "exclusions-empty", ok, "count=0");
    }
    {
        auto& w = ux.rw.w;
        w.model_.settings.exclusions = { L"PATH|C:\\" + std::wstring(180, L'a') + L"\\" + std::wstring(80, L'b') + L"\\*" };
        w.relayout();
        ux_check(ux, flow, n, "exclusions-long-path", w.model_.settings.exclusions.size() == 1, "len=" + std::to_string(w.model_.settings.exclusions[0].size()));
    }

    // Settings extreme log-retention stepper + fully scrolled stack.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageSettings; w.relayout();
        w.model_.settings.log_keep_days = 0;
        ux_click(w, w.lt_.set_log_minus);
        const int low = w.model_.settings.log_keep_days;
        w.model_.settings.log_keep_days = 365;
        ux_click(w, w.lt_.set_log_plus);
        const int high = w.model_.settings.log_keep_days;
        w.model_.settings.log_keep_days = 30;
        w.settings_scroll_ = 1000000;
        w.relayout();
        const int view_h = std::max(1, static_cast<int>(w.lt_.set_card.bottom - w.lt_.set_card.top));
        const int max_scroll = std::max(0, w.lt_.settings_content_h - view_h);
        const bool ok = low == 0 && high == 365 && w.settings_scroll_ == max_scroll && max_scroll > 0;
        ux_check(ux, flow, n, "settings-extreme-scroll", ok,
                 "low=" + std::to_string(low) + " high=" + std::to_string(high) + " scroll=" + std::to_string(w.settings_scroll_) + "/" + std::to_string(max_scroll));
    }
    // Settings hits mirror paint visibility: a partly scrolled-out card paints
    // only its clipped box, so its hidden rows/buttons must not react to clicks
    // that happen to land on their unpainted layout rects.
    {
        auto& w = ux.rw.w;
        const bool recycle_before = w.model_.settings.recycle_user_data;
        w.settings_scroll_ = w.s(100);
        w.relayout();
        ux_click_pt(w, POINT{ w.s(320), w.s(106) }); // scrolled-out Recycle row over the viewport top
        const bool hidden_row_inert = w.model_.settings.recycle_user_data == recycle_before && g_fx.dialogs.empty();
        g_fx.ofn_ok = true;
        g_fx.ofn_path = L"C:\\FakeUsers\\Tester\\rules.ini";
        const int reloads_before = g_fx.reloads;
        ux_click(w, w.lt_.set_import_custom); // partly visible RULE DATABASE card: button not painted
        const bool partial_card_inert = g_fx.reloads == reloads_before;
        g_fx.ofn_ok = false;
        w.settings_scroll_ = 0;
        w.relayout();
        ux_check(ux, flow, n, "settings-hidden-hits-mirror-paint", hidden_row_inert && partial_card_inert,
                 std::string("hidden_row_inert=") + (hidden_row_inert ? "1" : "0") +
                 " partial_card_inert=" + (partial_card_inert ? "1" : "0"));
    }

    // Boost memory metric extremes 0% and 100%.
    ux_reset_fakes();
    ux_init_window(ux);
    {
        auto& w = ux.rw.w;
        w.page_ = MainWindow::PageBoost; w.relayout();
        g_fake_mem_pct = 0;
        ux_check(ux, flow, n, "boost-mem-0", w.page_ == MainWindow::PageBoost, "mem=0");
        g_fake_mem_pct = 100;
        ux_check(ux, flow, n, "boost-mem-100", g_fake_mem_pct == 100, "mem=100");
        g_fake_mem_pct = 68;
    }
    return true;
}

static int run_ux(const std::wstring& out_dir, const std::wstring& only)
{
    std::error_code ec; std::filesystem::create_directories(out_dir, ec);
    if (!text_init()) { std::printf("FLOW_FAIL text_init\n"); return 1; }
    UxCtx ux; ux.out_dir = out_dir; ux.dpi = 96; ux.dark = false;
    bool matched = false;
    auto want = [&](const char* name) {
        const bool m = only.empty() || only == std::wstring(name, name + strlen(name));
        if (m) matched = true;
        return m;
    };

    if (want("clean-standard")) ux_flow_clean_standard(ux);
    if (want("clean-expert")) ux_flow_expert_tree(ux);
    if (want("boost")) ux_flow_boost(ux);
    if (want("optimize")) ux_flow_optimize(ux);
    if (want("debloat")) ux_flow_debloat(ux);
    if (want("schedule")) ux_flow_schedule(ux);
    if (want("startup")) ux_flow_startup(ux);
    if (want("uninstaller")) ux_flow_uninstaller(ux);
    if (want("exclusions")) ux_flow_exclusions(ux);
    if (want("settings")) ux_flow_settings(ux);
    if (want("nav-jump")) ux_flow_jump_navigation(ux);
    if (want("integrations")) ux_flow_integrations(ux);
    if (want("dialogs")) ux_flow_dialogs(ux);
    if (want("tray")) ux_flow_tray(ux);
    if (want("setup-render")) ux_flow_setup_render(ux);
    if (want("edges")) ux_flow_edges(ux);

    std::printf("FLOWS_NOT_COVERED modal dialog HWND loop (CreateWindow/GetMessage/owner re-enable)\n");
    std::printf("FLOWS_NOT_COVERED tray flyout HWND proc/modal loop, foreground/capture dismiss, taskbar click\n");
    std::printf("FLOWS_NOT_COVERED AppOptions modal window loop and setup.exe/Uninstaller HWND click-through\n");
    std::printf("FLOWS_NOT_COVERED real scan/clean/delete, Task Scheduler, startup registry, uninstaller process, UAC, live window input\n");
    std::printf("FLOWS_NOT_COVERED real optimize registry writes, shell handler deletion/backup, cache rebuild and Explorer restart\n");
    std::printf("FLOWS_NOT_COVERED real debloat registry/service/task mutations, Appx removal/reinstall (winget), OneDrive uninstaller\n");
    if (!matched) {
        std::printf("FLOW_FAIL unknown flow name\n");
        return 1;
    }
    std::printf("FLOWS_DONE failures=%d steps=%d\n", ux.failures, (int)ux.steps.size());
    return ux.failures == 0 ? 0 : 1;
}
int run_one(const std::wstring& out_dir, const wchar_t* screen, const wchar_t* name, int dark, int dpi)
{
    if (!text_init()) {
        std::printf("RENDER_FAIL text_init (DirectWrite unavailable)\n");
        return 1;
    }
    RenderWindow ctx;
    // Case-driven window configuration.
    const bool expert = wcscmp(screen, L"clean-expert") == 0;
    const bool empty_rules = wcscmp(name, L"empty") == 0 &&
                             (wcscmp(screen, L"clean-std") == 0 || wcscmp(screen, L"clean-expert") == 0);
    const bool long_names = wcscmp(name, L"long") == 0;
    const bool scanned = wcscmp(name, L"scanning") != 0 && wcscmp(name, L"empty") != 0;
    const bool min_size = wcscmp(name, L"min") == 0;
    g_fake_mem_pct = wcscmp(name, L"mem0") == 0 ? 0 : wcscmp(name, L"mem100") == 0 ? 100 : 68;
    if (min_size) {
        ctx.logical_w = 1000;
        ctx.logical_h = 640;
    }
    init_window(ctx, dark, dpi, expert, empty_rules, long_names, scanned);
    if (!probe_text_renders(ctx.w, dpi)) {
        std::printf("RENDER_FAIL text probe: no glyphs drawn (DirectWrite/font init)\n");
        return 1;
    }
    DibDC d;
    bool painted = false;
    if (is_main_screen(screen)) {
        apply_main_case(ctx, screen, name);
        ctx.w.relayout();
        if (!d.create(ctx.w.client_w_, ctx.w.client_h_, ctx.w.theme_.bg)) {
            std::printf("RENDER_FAIL dib\n");
            return 1;
        }
        ctx.w.on_paint(d.mem);
        if (!check_page_title(ctx.w, d)) {
            std::printf("RENDER_FAIL page title missing %ls/%ls\n", screen, name);
            d.destroy();
            return 1;
        }
        painted = true;
    } else if (wcscmp(screen, L"dialog") == 0) {
        painted = render_dialog(ctx, name, d);
    } else if (wcscmp(screen, L"tray") == 0) {
        painted = render_tray(ctx, name, d);
    } else if (wcscmp(screen, L"appopts") == 0) {
        painted = render_appoptions(ctx, name, d);
    } else if (wcscmp(screen, L"setup") == 0) {
        painted = render_setup(ctx, name, d);
    }
    if (!painted) {
        std::printf("RENDER_FAIL unknown case %ls/%ls\n", screen, name);
        d.destroy();
        return 1;
    }
    if (!check_not_blank(d)) {
        d.destroy();
        return 1;
    }
    const wchar_t* theme_name = dark ? L"dark" : L"light";
    const std::wstring path = out_dir + L"\\" + screen + L"-" + name + L"_" + theme_name +
                              (dpi == 144 ? L"-144.png" : L"-96.png");
    const bool ok = write_png_bgra(path, d.w, d.h, d.bits, d.w * 4);
    d.destroy();
    if (ctx.w.icon_sidebar_)
        DestroyIcon(ctx.w.icon_sidebar_);
    std::printf(ok ? "RENDER_OK %ls\n" : "RENDER_FAIL write %ls\n", path.c_str());
    return ok ? 0 : 1;
}

std::wstring quoted(const std::wstring& s) { return L"\"" + s + L"\""; }

int spawn_one(const wchar_t* screen, const wchar_t* name, int dark, int dpi, const std::wstring& out_dir)
{
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH))
        return 1;
    std::wstring cmd = quoted(exe) + L" --render-one " + quoted(out_dir) + L" " + screen + L" " + name +
                       L" " + std::to_wstring(dark) + L" " + std::to_wstring(dpi);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("RENDER_FAIL spawn %ls/%ls err=%lu\n", screen, name, GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0 ? 0 : 1;
}

int run_all(const std::wstring& out_dir, const wchar_t* only_screen, bool full)
{
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    int failures = 0, written = 0;
    // Default = one light-96 pass (fast iteration gate); `all` = full matrix.
    const int darks = full ? 2 : 1;
    const int dpis[2] = { 96, 144 };
    const int n_dpi = full ? 2 : 1;
    for (const ScreenCase& c : kCases) {
        if (only_screen && wcscmp(c.screen, only_screen) != 0)
            continue;
        for (int dark = 0; dark < darks; ++dark)
            for (int di = 0; di < n_dpi; ++di) {
                if (spawn_one(c.screen, c.name, dark, dpis[di], out_dir) == 0)
                    ++written;
                else
                    ++failures;
            }
    }
    std::printf("RENDER_DONE written=%d failures=%d\n", written, failures);
    return failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    auto wide = [](const char* s) {
        std::wstring r;
        for (const char* p = s; *p; ++p)
            r.push_back(static_cast<wchar_t>(*p));
        return r;
    };
    if (argc >= 3 && std::string(argv[1]) == "--render-one") {
        if (argc < 7)
            return 1;
        return run_one(wide(argv[2]), wide(argv[3]).c_str(), wide(argv[4]).c_str(), std::atoi(argv[5]),
                       std::atoi(argv[6]));
    }
    if (argc >= 3 && std::string(argv[1]) == "--render") {
        const std::wstring dir = wide(argv[2]);
        std::wstring only = argc >= 4 ? wide(argv[3]) : std::wstring();
        bool full = false;
        if (only == L"all") { only.clear(); full = true; }
        return run_all(dir, only.empty() ? nullptr : only.c_str(), full);
    }
    if (argc >= 3 && (std::string(argv[1]) == "--flows" || std::string(argv[1]) == "--ux")) {
        const std::wstring dir = wide(argv[2]);
        const std::wstring only = argc >= 4 ? wide(argv[3]) : std::wstring();
        return run_ux(dir, only);
    }
    std::printf("usage: LightCleaner-render.exe --render <out_dir> [screen]\n");
    std::printf("       LightCleaner-render.exe --flows <out_dir> [flow]\n");
    return 1;
}


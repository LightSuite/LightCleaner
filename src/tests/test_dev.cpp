#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "test_util.h"

#include "../app_version.h"
#include "../core/clean_plan.h"
#include "../core/env_expand.h"
#include "../core/rule.h"
#include "../core/schedule.h"
#include "../core/startup_logic.h"
#include "../core/uninstall_logic.h"
#include "../platform/scan.h"
#include "../platform/shell_integration.h"
#include "../platform/startup.h"
#include "../platform/task_scheduler.h"
#include "../platform/uninstall.h"
#include "../platform/util.h"

namespace {

std::wstring join_dev(const std::wstring& a, const std::wstring& b)
{
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

// Removes only a test-created directory whose leaf starts with the given
// prefix under %TEMP% (never touches any other path).
void remove_test_tree(const std::wstring& path, const std::wstring& prefix)
{
    const std::wstring name = canonicalize_path(path);
    const size_t slash = name.find_last_of(L'\\');
    const std::wstring leaf = slash == std::wstring::npos ? name : name.substr(slash + 1);
    if (leaf.rfind(prefix, 0) != 0)
        return;
    if (!path_is_within(name, canonicalize_path(temp_dir())))
        return;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(name.c_str(), GetFileExInfoStandard, &fad))
        return;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(join_dev(name, L"*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                    continue;
                remove_test_tree(join_dev(name, fd.cFileName), leaf);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        RemoveDirectoryW(name.c_str());
    } else {
        DeleteFileW(name.c_str());
    }
}

bool write_dev_test_file(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    const char bytes[] = "dev wall fixture";
    DWORD written = 0;
    const BOOL ok = WriteFile(h, bytes, sizeof(bytes) - 1, &written, nullptr);
    CloseHandle(h);
    return ok && written == sizeof(bytes) - 1;
}

Rule make_scan_rule(const std::wstring& dir)
{
    Rule r;
    r.id = L"devtest:wall";
    r.section = L"devtest";
    r.display_name = L"devtest wall";
    r.risk = RiskClass::Safe;
    r.source = RuleSource::Builtin;
    FileKey fk;
    fk.dir = dir;
    fk.patterns = { L"*" };
    fk.raw = dir + L"|*";
    r.file_keys.push_back(fk);
    return r;
}

} // namespace

void test_dev()
{
    lc_set_dev_mode(false);
    lc_set_dev_root(L"");

    // ---------------------------------------------------- production identity
    CHECK(!lc_dev_mode());
    CHECK(std::wstring(lc_data_folder_name()) == L"LightCleaner");
    CHECK(!lc_exe_name_is_dev(L"C:\\Apps\\LightCleaner.exe"));
    CHECK(lc_exe_name_is_dev(L"C:\\Apps\\LightCleaner-DEV.exe"));
    CHECK(lc_exe_name_is_dev(L"c:\\apps\\lightcleaner-dev.EXE"));
    CHECK(!lc_exe_name_is_dev(L"C:\\DEV\\LightCleaner.exe"));
    CHECK(lc_data_root_path(L"C:\\Fake\\Roaming", false) == L"C:\\Fake\\Roaming\\LightCleaner");
    CHECK(lc_data_root_path(L"C:\\Fake\\Local", true) == L"C:\\Fake\\Local\\LightCleaner-DEV");
    CHECK(lc_app_title(false) == L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE);
    CHECK(lc_app_title(true) == L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE L" (DEV)");
    CHECK(lc_tray_tooltip(false) == L"LightCleaner");
    CHECK(lc_tray_tooltip(true) == lc_app_title(true));
    CHECK(std::wstring(lc_app_user_model_id(false)) == L"LightSuite.LightCleaner");
    CHECK(std::wstring(lc_app_user_model_id(true)) == L"LightSuite.LightCleaner-DEV");
    CHECK(std::wstring(lc_single_instance_mutex(false)) == L"Local\\LightCleaner.SingleInstance");
    CHECK(std::wstring(lc_single_instance_mutex(true)) == L"Local\\LightCleaner-DEV.SingleInstance");
    CHECK(std::wstring(lc_auto_clean_mutex(false)) == L"Local\\LightCleaner.AutoClean");
    CHECK(std::wstring(lc_auto_clean_mutex(true)) == L"Local\\LightCleaner-DEV.AutoClean");
    CHECK(lc_window_class(L"LightCleaner.MainWindow", false) == L"LightCleaner.MainWindow");
    CHECK(lc_window_class(L"LightCleaner.MainWindow", true) == L"LightCleaner-DEV.MainWindow");
    CHECK(lc_window_class(L"LightCleaner.TrayMenu", false) == L"LightCleaner.TrayMenu");
    CHECK(lc_window_class(L"LightCleaner.TrayMenu", true) == L"LightCleaner-DEV.TrayMenu");
    CHECK(lc_window_class(L"LightCleaner.Dialog", false) == L"LightCleaner.Dialog");
    CHECK(lc_window_class(L"LightCleaner.Dialog", true) == L"LightCleaner-DEV.Dialog");
    CHECK(lc_window_class(L"LightCleaner.AppOptions", false) == L"LightCleaner.AppOptions");
    CHECK(lc_window_class(L"LightCleaner.AppOptions", true) == L"LightCleaner-DEV.AppOptions");
    CHECK(lc_window_class(L"LightCleanerNotifyWnd", false) == L"LightCleanerNotifyWnd");
    CHECK(lc_window_class(L"LightCleanerNotifyWnd", true) == L"LightCleanerNotifyWnd-DEV");

    // Production behavior unchanged: temp targets and HKCU registry allowed.
    const std::wstring prod_temp_dir = join_dev(temp_dir(), L"LightCleanerTestDir");
    CHECK(delete_target_block_reason(join_dev(prod_temp_dir, L"a.tmp"), false, false).empty());
    CHECK(registry_target_block_reason(L"HKCU\\Software\\Vendor").empty());

    // ------------------------------------------------------ DEV mode identity
    lc_set_dev_mode(true);
    CHECK(lc_dev_mode());
    CHECK(std::wstring(lc_data_folder_name()) == L"LightCleaner-DEV");
    CHECK(std::wstring(lc_runtime_window_class(L"LightCleaner.MainWindow")) == L"LightCleaner-DEV.MainWindow");
    CHECK(lc_dev_mode());
    lc_set_dev_mode(false);
    CHECK(std::wstring(lc_runtime_window_class(L"LightCleaner.MainWindow")) == L"LightCleaner.MainWindow");
    lc_set_dev_mode(true);

    // --------------------------------------------------- DEV root validation
    lc_set_dev_root(L"");
    CHECK(!lc_dev_root_resolved());
    lc_set_dev_root(L"C:\\");
    CHECK(!lc_dev_root_resolved());
    lc_set_dev_root(temp_dir());
    CHECK(!lc_dev_root_resolved());
    lc_set_dev_root(join_dev(temp_dir(), L"LightCleaner-tests-no-marker"));
    CHECK(!lc_dev_root_resolved());
    lc_set_dev_root(join_dev(temp_dir(), L"LightCleaner-dev-escape\\..\\..\\.."));
    CHECK(!lc_dev_root_resolved());
    CHECK(!lc_dev_root_is_sandbox(L"C:\\Windows\\LightCleaner-dev"));

    wchar_t suffix[96] = {};
    swprintf(suffix, 96, L"LightCleaner-devtest-%lu", static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring dev_root = join_dev(temp_dir(), suffix);
    lc_set_dev_root(dev_root);
    CHECK(lc_dev_root_resolved());
    CHECK(lc_dev_root() == canonicalize_path(dev_root));

    // ------------------------------------------------- DEV sandbox wall paths
    const std::wstring inside = join_dev(dev_root, L"cache\\file.tmp");
    CHECK(delete_target_block_reason(inside, false, false).empty());
    CHECK(!delete_target_block_reason(join_dev(dev_root, L"..\\other\\file.tmp"), false, false).empty());
    CHECK(!delete_target_block_reason(join_dev(temp_dir(), L"LightCleaner-devtest-other\\cache\\file.tmp"), false, false).empty());
    CHECK(!delete_target_block_reason(L"%LOCALAPPDATA%\\Temp\\LightCleanerTestDir\\file.tmp", false, false).empty());
    CHECK(!delete_target_block_reason(L"C:\\Windows\\Temp\\file.tmp", false, false).empty());
    CHECK(!delete_target_block_reason(L"C:\\Fake\\file.tmp", false, false).empty());
    CHECK(!delete_target_block_reason(L"%TEMP%\\LightCleanerTestDir\\file.tmp", false, false).empty());
    CHECK(!registry_target_block_reason(L"HKCU\\Software\\Vendor").empty());
    CHECK(!registry_target_block_reason(L"HKCU\\Software\\LightCleanerTests").empty());

    // Missing root fails closed even for a path that would otherwise be allowed.
    lc_set_dev_root(L"");
    CHECK(!lc_dev_root_resolved());
    CHECK(!delete_target_block_reason(inside, false, false).empty());
    lc_set_dev_root(dev_root);
    CHECK(lc_dev_root_resolved());

    // Physical confinement (own temp fixture, never real user data):
    // scan and leftover removal must skip a file outside the DEV root.
    wchar_t scan_suffix[96] = {};
    swprintf(scan_suffix, 96, L"LightCleaner-devtest-scan-%lu", static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring scan_dir = join_dev(temp_dir(), scan_suffix);
    ensure_directory(scan_dir);
    const std::wstring victim = join_dev(scan_dir, L"fixture.tmp");
    CHECK(write_dev_test_file(victim));
    Rule wall_rule = make_scan_rule(scan_dir);
    RuleScanResult scan_res = scan_rule(wall_rule, {});
    CHECK(scan_res.items.empty());
    CHECK(file_exists(victim));
    LeftoverItem leftover;
    leftover.kind = LeftoverItem::Kind::File;
    leftover.path = victim;
    leftover.bytes = 16;
    leftover.selected = true;
    CleanReport rep = remove_leftovers({ leftover }, false, L"", L"devtest");
    CHECK(rep.cleaned == 0);
    CHECK(rep.skipped >= 1);
    CHECK(file_exists(victim));
    remove_test_tree(scan_dir, scan_suffix);

    // -------------------------------------------------------- platform walls
    std::wstring err;
    StartupEntry run_entry;
    run_entry.name = L"LightCleanerDevTest";
    run_entry.location = L"HKCU Run";
    run_entry.command = L"C:\\Fake\\devtest.exe";
    run_entry.reg_key = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    run_entry.reg_value = L"LightCleanerDevTest";
    run_entry.approval_key = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
    run_entry.id = L"id:devtest";
    CHECK(!startup_set_enabled(run_entry, true, err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!startup_delete_entry(run_entry, L"", err));
    CHECK(err == L"Disabled in DEV mode.");
    StartupEntry folder_entry = run_entry;
    folder_entry.is_folder_item = true;
    folder_entry.file_path = L"C:\\Fake\\devtest.lnk";
    err.clear();
    CHECK(!startup_delete_entry(folder_entry, L"", err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!startup_self_set_enabled(true, err));
    CHECK(err == L"Disabled in DEV mode.");

    ScheduleProfile profile;
    profile.id = L"devtest";
    profile.name = L"LightCleanerDevTest";
    err.clear();
    CHECK(!task_upsert(profile, L"C:\\Fake\\LightCleaner-DEV.exe", err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!task_delete(profile.name, err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!task_run_now(profile.name, err));
    CHECK(err == L"Disabled in DEV mode.");

    CHECK(!create_desktop_shortcut());
    CHECK(!remove_desktop_shortcut());
    CHECK(!create_start_menu_shortcut());
    CHECK(!remove_start_menu_shortcut());
    CHECK(!create_app_shortcuts());
    CHECK(!remove_app_shortcuts());
    CHECK(!create_shell_link(L"C:\\Fake\\devtest.lnk", L"C:\\Fake\\devtest.exe", L"", L"", L"", L""));
    CHECK(!delete_shortcut(L"C:\\Fake\\devtest.lnk"));

    // Restore globals so later tests see production behavior.
    lc_set_dev_root(L"");
    lc_set_dev_mode(false);
    CHECK(!lc_dev_mode());
    CHECK(!lc_dev_root_resolved());
    CHECK(delete_target_block_reason(join_dev(prod_temp_dir, L"a.tmp"), false, false).empty());
    CHECK(registry_target_block_reason(L"HKCU\\Software\\Vendor").empty());
}

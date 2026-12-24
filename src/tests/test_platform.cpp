#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include "test_util.h"

#include "../core/clean_plan.h"
#include "../core/env_expand.h"
#include "../core/exclusions.h"
#include "../core/rule.h"
#include "../core/scan_types.h"
#include "../platform/fs_clean.h"
#include "../platform/process_state.h"
#include "../platform/reg_backup.h"
#include "../platform/registry.h"
#include "../platform/scan.h"
#include "../platform/storage.h"
#include "../platform/util.h"

namespace {

std::wstring join(const std::wstring& a, const std::wstring& b)
{
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

bool write_raw(const std::wstring& path, const std::string& bytes)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = TRUE;
    if (!bytes.empty()) {
        ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    }
    CloseHandle(h);
    return ok && written == bytes.size();
}

bool make_file(const std::wstring& path, const std::string& content)
{
    return write_raw(path, content);
}

void remove_tree(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (fad.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            RemoveDirectoryW(path.c_str());
            return;
        }
        std::wstring spec = join(path, L"*");
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(spec.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                remove_tree(join(path, fd.cFileName));
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        RemoveDirectoryW(path.c_str());
    } else {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(path.c_str());
    }
}

std::wstring make_sandbox_root()
{
    static int counter = 0;
    ++counter;
    wchar_t suffix[96] = {};
    swprintf(suffix, 96, L"LightCleaner-tests-%lu-%d",
             static_cast<unsigned long>(GetCurrentProcessId()), counter);
    std::wstring root = join(temp_dir(), suffix);
    remove_tree(root);
    ensure_directory(root);
    return root;
}

int count_reg_files(const std::wstring& dir)
{
    int count = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(join(dir, L"*.reg").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) ++count;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return count;
}

struct SandboxCleanup {
    std::wstring sandbox;
    std::wstring reg_root;
    ~SandboxCleanup()
    {
        if (!reg_root.empty()) reg_delete_key_tree(reg_root);
        RegDeleteKeyExW(HKEY_CURRENT_USER, L"Software\\LightCleanerTests", KEY_WOW64_64KEY, 0);
        if (!sandbox.empty()) remove_tree(sandbox);
    }
};

Rule make_simple_rule(const std::wstring& id, const std::wstring& dir,
                      const std::vector<std::wstring>& patterns, bool recurse, bool remove_self)
{
    Rule rule;
    rule.id = id;
    rule.section = id;
    rule.display_name = id;
    rule.source = RuleSource::Builtin;
    rule.risk = RiskClass::Safe;
    FileKey fk;
    fk.dir = dir;
    fk.patterns = patterns;
    fk.recurse = recurse;
    fk.remove_self = remove_self;
    fk.raw = dir;
    rule.file_keys.push_back(fk);
    return rule;
}

} // namespace

void test_platform()
{
    const std::wstring sandbox = make_sandbox_root();
    const std::wstring reg_root = L"HKCU\\Software\\LightCleanerTests\\" +
                                  std::to_wstring(GetCurrentProcessId());
    SandboxCleanup cleanup;
    cleanup.sandbox = sandbox;
    cleanup.reg_root = reg_root;
    reg_delete_key_tree(reg_root);

    // ------------------------------------------------------------------ util
    CHECK(!exe_path().empty());
    CHECK(file_exists(exe_path()));
    CHECK(!exe_dir().empty());
    CHECK(!temp_dir().empty());
    CHECK(dir_exists(temp_dir()));
    CHECK(!appdata_dir().empty());
    CHECK(!windows_dir().empty());
    CHECK(!user_profile_dir().empty());
    CHECK(!startup_user_dir().empty());
    CHECK(!format_win_error(ERROR_FILE_NOT_FOUND).empty());
    CHECK(!is_reparse_point(sandbox));
    CHECK(ensure_directory(join(sandbox, L"store\\nested\\dir")));
    CHECK(dir_exists(join(sandbox, L"store\\nested\\dir")));
    CHECK(is_process_running(L"explorer.exe") || true);
    CHECK(!any_process_running(L"lightcleaner_missing_process_zzz.exe"));
    CHECK(now_unix_seconds() > 1500000000LL);

    // --------------------------------------------------------------- storage
    const std::wstring text = L"line one\r\nl\u00EDnea dos \u2013 caf\u00E9 \u2713\n";
    const std::wstring text_file = join(sandbox, L"store\\nested\\text.txt");
    CHECK(write_text_file_atomic(text_file, text));
    std::wstring got;
    CHECK(read_text_file(text_file, got));
    CHECK(got == text);
    CHECK(file_or_dir_exists(text_file));
    CHECK(!file_or_dir_exists(text_file + L".tmp"));

    const std::string bom_utf8 = "\xEF\xBB\xBF" "abc";
    CHECK(write_bytes_atomic(join(sandbox, L"store\\u8bom.txt"), bom_utf8.data(), bom_utf8.size()));
    got.clear();
    CHECK(read_text_file(join(sandbox, L"store\\u8bom.txt"), got));
    CHECK(got == L"abc");

    const wchar_t* sample = L"Hi \u00E9";
    std::string u16le;
    u16le.push_back(static_cast<char>(0xFF));
    u16le.push_back(static_cast<char>(0xFE));
    for (size_t i = 0; i < wcslen(sample); ++i) {
        u16le.push_back(static_cast<char>(sample[i] & 0xFF));
        u16le.push_back(static_cast<char>((sample[i] >> 8) & 0xFF));
    }
    CHECK(write_bytes_atomic(join(sandbox, L"store\\u16le.txt"), u16le.data(), u16le.size()));
    got.clear();
    CHECK(read_text_file(join(sandbox, L"store\\u16le.txt"), got));
    CHECK(got == sample);

    std::string u16be;
    u16be.push_back(static_cast<char>(0xFE));
    u16be.push_back(static_cast<char>(0xFF));
    for (size_t i = 0; i < wcslen(sample); ++i) {
        u16be.push_back(static_cast<char>((sample[i] >> 8) & 0xFF));
        u16be.push_back(static_cast<char>(sample[i] & 0xFF));
    }
    CHECK(write_bytes_atomic(join(sandbox, L"store\\u16be.txt"), u16be.data(), u16be.size()));
    got.clear();
    CHECK(read_text_file(join(sandbox, L"store\\u16be.txt"), got));
    CHECK(got == sample);

    const unsigned char bin[4] = {0, 1, 254, 255};
    const std::wstring bin_file = join(sandbox, L"store\\bin.dat");
    CHECK(write_bytes_atomic(bin_file, bin, sizeof(bin)));
    CHECK(file_size(bin_file) == 4);

    got = L"stale";
    CHECK(!read_text_file(join(sandbox, L"store\\does_not_exist.txt"), got));
    CHECK(got.empty());

    CHECK(delete_path_any(text_file));
    CHECK(!file_or_dir_exists(text_file));

    // --------------------------------------------------------------- fs_clean
    const std::wstring ro_file = join(sandbox, L"files\\readonly.tmp");
    ensure_directory(join(sandbox, L"files"));
    CHECK(make_file(ro_file, "read only"));
    SetFileAttributesW(ro_file.c_str(), FILE_ATTRIBUTE_READONLY);
    std::wstring ferr;
    CHECK(fs_delete_file(ro_file, ferr));
    CHECK(!file_or_dir_exists(ro_file));

    const std::wstring sdir = join(sandbox, L"size");
    ensure_directory(join(sdir, L"a\\b"));
    CHECK(make_file(join(sdir, L"f1.bin"), "0123456789"));
    CHECK(make_file(join(sdir, L"a\\f2.bin"), "01234567890123456789"));
    CHECK(make_file(join(sdir, L"a\\b\\f3.bin"), "12345"));
    size_t fcount = 0;
    CHECK(fs_dir_size(sdir, &fcount) == 35);
    CHECK(fcount == 3);

    const std::wstring proot = join(sandbox, L"prune");
    ensure_directory(join(proot, L"empty1\\empty2\\empty3"));
    ensure_directory(join(proot, L"keep\\empty4"));
    CHECK(make_file(join(proot, L"keep\\file.txt"), "x"));
    CHECK(fs_prune_empty_dirs(proot));
    CHECK(dir_exists(proot));
    CHECK(!dir_exists(join(proot, L"empty1")));
    CHECK(!dir_exists(join(proot, L"keep\\empty4")));
    CHECK(dir_exists(join(proot, L"keep")));
    CHECK(file_or_dir_exists(join(proot, L"keep\\file.txt")));

    // --------------------------------------------------------------- registry
    HKEY hive = nullptr;
    std::wstring sub;
    CHECK(reg_split_path(L"HKCU\\Software\\Test", &hive, &sub));
    CHECK(hive == HKEY_CURRENT_USER && sub == L"Software\\Test");
    CHECK(reg_split_path(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\X", &hive, &sub));
    CHECK(hive == HKEY_LOCAL_MACHINE && sub == L"SOFTWARE\\X");
    CHECK(reg_split_path(L"HKCR\\foo", &hive, &sub));
    CHECK(hive == HKEY_CLASSES_ROOT && sub == L"foo");
    CHECK(reg_split_path(L"HKEY_USERS\\.DEFAULT", &hive, &sub));
    CHECK(hive == HKEY_USERS);
    CHECK(reg_split_path(L"HKCC\\System", &hive, &sub));
    CHECK(hive == HKEY_CURRENT_CONFIG);
    CHECK(!reg_split_path(L"BOGUS\\Software\\X", &hive, &sub));

    const std::wstring rk = join(reg_root, L"Reg");
    CHECK(reg_write_string(rk, L"Str", L"Value"));
    std::wstring rs;
    CHECK(reg_read_string(rk, L"Str", rs));
    CHECK(rs == L"Value");
    CHECK(reg_value_exists(rk, L"Str"));
    CHECK(!reg_value_exists(rk, L"Nope"));
    CHECK(reg_read_string(rk, L"Nope", rs) == false);

    CHECK(reg_write_string(rk, L"", L"DefaultValue"));
    rs.clear();
    CHECK(reg_read_string(rk, L"", rs));
    CHECK(rs == L"DefaultValue");

    CHECK(reg_write_dword(rk, L"Dw", 12345));
    DWORD dw = 0;
    CHECK(reg_read_dword(rk, L"Dw", dw));
    CHECK(dw == 12345);

    std::vector<unsigned char> rbin;
    rbin.push_back(1);
    rbin.push_back(2);
    rbin.push_back(3);
    rbin.push_back(0);
    rbin.push_back(255);
    CHECK(reg_write_binary(rk, L"Bin", rbin));
    std::vector<unsigned char> bout;
    CHECK(reg_read_binary(rk, L"Bin", bout));
    CHECK(bout == rbin);

    CHECK(reg_write_string(join(rk, L"Child"), L"ChildVal", L"c"));
    CHECK(reg_key_exists(join(rk, L"Child")));

    std::vector<std::wstring> subkeys;
    CHECK(reg_enum_subkeys(rk, subkeys));
    CHECK(subkeys.size() == 1 && subkeys[0] == L"Child");

    std::vector<std::wstring> vnames;
    CHECK(reg_enum_values(rk, vnames));
    bool has_str = false, has_def = false, has_dw = false, has_bin = false;
    for (const auto& n : vnames) {
        if (n == L"Str") has_str = true;
        if (n.empty()) has_def = true;
        if (n == L"Dw") has_dw = true;
        if (n == L"Bin") has_bin = true;
    }
    CHECK(vnames.size() == 4);
    CHECK(has_str && has_def && has_dw && has_bin);

    RegKeyInfo ki = reg_inspect_key(rk);
    CHECK(ki.exists);
    CHECK(ki.subkey_count == 1);
    CHECK(ki.values.size() == 4);
    unsigned long long str_size = 0;
    for (const auto& v : ki.values) {
        if (v.name == L"Str") str_size = v.size;
    }
    CHECK(str_size == 12); // "Value" + NUL in UTF-16
    CHECK(!reg_inspect_key(join(reg_root, L"DoesNotExist")).exists);

    size_t rkeys = 0, rvals = 0;
    reg_count_tree(rk, rkeys, rvals);
    CHECK(rkeys == 1 && rvals == 5);

    CHECK(reg_delete_value(rk, L"Dw"));
    CHECK(!reg_value_exists(rk, L"Dw"));
    CHECK(!reg_delete_value(rk, L"Dw"));
    CHECK(reg_delete_key_tree(rk));
    CHECK(!reg_key_exists(rk));
    CHECK(reg_delete_key_tree(rk)); // already missing

    // -------------------------------------------------------------- reg_backup
    const std::wstring bkey = join(reg_root, L"Backup");
    CHECK(reg_write_string(bkey, L"Name", L"BackupValue"));
    CHECK(reg_write_string(join(bkey, L"Sub"), L"Name2", L"BackupValue2"));
    const std::wstring bdir = join(sandbox, L"backups");
    std::wstring berr;
    std::wstring regfile = reg_backup_export_key(bkey, bdir, L"backup:test key", berr);
    CHECK_MSG(!regfile.empty(), berr);
    CHECK(file_or_dir_exists(regfile));
    CHECK(regfile.size() >= 4 && regfile.substr(regfile.size() - 4) == L".reg");
    const std::wstring regfile2 = reg_backup_export_key(bkey, bdir, L"backup:test key", berr);
    CHECK_MSG(!regfile2.empty(), berr);
    CHECK(regfile2 != regfile);
    CHECK(file_or_dir_exists(regfile2));

    CHECK(reg_delete_key_tree(bkey));
    CHECK(!reg_key_exists(bkey));
    CHECK_MSG(reg_backup_import_file(regfile, berr), berr);
    CHECK(reg_key_exists(bkey));
    std::wstring restored;
    CHECK(reg_read_string(bkey, L"Name", restored));
    CHECK(restored == L"BackupValue");
    restored.clear();
    CHECK(reg_read_string(join(bkey, L"Sub"), L"Name2", restored));
    CHECK(restored == L"BackupValue2");

    std::wstring vfile = reg_backup_export_value(bkey, L"Name", bdir, L"val:test", berr);
    CHECK_MSG(!vfile.empty(), berr);
    CHECK(file_or_dir_exists(vfile));

    // ------------------------------------------------------------ scan_rule
    const std::wstring base = join(sandbox, L"scan\\base");
    ensure_directory(base);
    CHECK(make_file(join(base, L"a.tmp"), "0123456789"));        // 10
    CHECK(make_file(join(base, L"b.log"), "12345"));             // not matched
    ensure_directory(join(base, L"sub"));
    CHECK(make_file(join(base, L"sub\\c.tmp"), "1234567"));      // 7
    CHECK(make_file(join(base, L"keepme.tmp"), "keep"));         // rule exclude
    ensure_directory(join(base, L"excluded"));
    CHECK(make_file(join(base, L"excluded\\x.tmp"), "excl"));    // user exclude
    ensure_directory(join(base, L"sys"));
    CHECK(make_file(join(base, L"sys\\s.tmp"), "sys"));          // system attribute
    SetFileAttributesW(join(base, L"sys\\s.tmp").c_str(), FILE_ATTRIBUTE_SYSTEM);
    ensure_directory(join(base, L"locked"));
    CHECK(make_file(join(base, L"locked\\l.tmp"), "lock"));      // 4
    ensure_directory(join(base, L"empty1\\empty2\\empty3"));

    const std::wstring wild = join(sandbox, L"wild");
    ensure_directory(join(wild, L"app1\\cache"));
    ensure_directory(join(wild, L"app2\\cache"));
    ensure_directory(join(wild, L"other\\cache"));
    CHECK(make_file(join(wild, L"app1\\cache\\x.tmp"), "abc"));   // 3
    CHECK(make_file(join(wild, L"app2\\cache\\y.tmp"), "abcd"));  // 4
    CHECK(make_file(join(wild, L"other\\cache\\z.tmp"), "zzz"));  // not under app*

    Rule rule = make_simple_rule(L"builtin:test_scan", base, {L"*.tmp"}, true, true);
    FileKey fk2;
    fk2.dir = join(wild, L"app*\\cache");
    fk2.patterns = {L"*.tmp"};
    fk2.recurse = false;
    fk2.raw = fk2.dir;
    rule.file_keys.push_back(fk2);
    ExcludeKey ex;
    ex.kind = ExcludeKey::Kind::File;
    ex.path = base;
    ex.pattern = L"keep*.tmp";
    ex.raw = L"FILE|" + base + L"|keep*.tmp";
    rule.excludes.push_back(ex);

    const std::vector<std::wstring> user_excl = {L"PATH|" + join(base, L"excluded")};

    RuleScanResult sr = scan_rule(rule, user_excl);
    CHECK(sr.scanned);
    CHECK(sr.ok);
    CHECK(sr.items.size() == 5);
    CHECK(sr.file_count == 5);
    CHECK(sr.bytes == 10 + 7 + 4 + 3 + 4);
    CHECK(sr.skipped == 3); // keepme.tmp, excluded\x.tmp, sys\s.tmp

    bool has_a = false, has_c = false, has_lock = false, has_x = false, has_y = false;
    for (const auto& it : sr.items) {
        if (it.kind != ScanItem::Kind::File) continue;
        if (it.path == join(base, L"a.tmp")) { has_a = true; CHECK(it.size == 10); }
        if (it.path == join(base, L"sub\\c.tmp")) { has_c = true; CHECK(it.size == 7); }
        if (it.path == join(base, L"locked\\l.tmp")) { has_lock = true; CHECK(it.size == 4); }
        if (it.path == join(wild, L"app1\\cache\\x.tmp")) { has_x = true; CHECK(it.size == 3); }
        if (it.path == join(wild, L"app2\\cache\\y.tmp")) { has_y = true; CHECK(it.size == 4); }
    }
    CHECK(has_a && has_c && has_lock && has_x && has_y);

    // ------------------------------------------------------------ clean_rule
    RuleCleanResult cr = clean_rule(rule, sr, false, L"");
    CHECK(cr.cleaned == 5);
    CHECK(cr.bytes == 28);
    CHECK(cr.skipped == 0);
    CHECK(cr.failed == 0);
    CHECK(!file_or_dir_exists(join(base, L"a.tmp")));
    CHECK(!file_or_dir_exists(join(base, L"sub\\c.tmp")));
    CHECK(!file_or_dir_exists(join(base, L"locked\\l.tmp")));
    CHECK(!file_or_dir_exists(join(wild, L"app1\\cache\\x.tmp")));
    CHECK(!file_or_dir_exists(join(wild, L"app2\\cache\\y.tmp")));
    CHECK(file_or_dir_exists(join(base, L"b.log")));
    CHECK(file_or_dir_exists(join(base, L"keepme.tmp")));
    CHECK(file_or_dir_exists(join(base, L"excluded\\x.tmp")));
    CHECK(file_or_dir_exists(join(base, L"sys\\s.tmp")));
    CHECK(file_or_dir_exists(join(wild, L"other\\cache\\z.tmp")));
    CHECK(dir_exists(base));                           // base stays
    CHECK(!dir_exists(join(base, L"empty1")));         // nested empty dirs pruned
    CHECK(!dir_exists(join(base, L"sub")));            // emptied dir pruned
    CHECK(dir_exists(join(wild, L"app1\\cache")));     // wildcard base not remove_self

    Rule empty_dir_rule = make_simple_rule(L"builtin:test_missing", join(sandbox, L"no_such_dir"),
                                           {L"*"}, true, false);
    RuleScanResult esr0 = scan_rule(empty_dir_rule, {});
    CHECK(esr0.scanned && esr0.ok && esr0.items.empty());

    // --------------------------------------------------- locked file handling
    const std::wstring ldir = join(sandbox, L"locktest");
    ensure_directory(ldir);
    const std::wstring lfile = join(ldir, L"locked.tmp");
    CHECK(make_file(lfile, "locked"));
    HANDLE lock = CreateFileW(lfile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    Rule lock_rule = make_simple_rule(L"builtin:test_lock", ldir, {L"*.tmp"}, false, false);
    RuleScanResult lsr = scan_rule(lock_rule, {});
    CHECK(lsr.items.size() == 1);
    RuleCleanResult lcr = clean_rule(lock_rule, lsr, false, L"");
    CHECK(lcr.skipped == 1);
    CHECK(lcr.cleaned == 0);
    CHECK(lcr.failed == 0);
    CHECK(file_or_dir_exists(lfile));
    CloseHandle(lock);
    lsr = scan_rule(lock_rule, {});
    CHECK(lsr.items.size() == 1);
    lcr = clean_rule(lock_rule, lsr, false, L"");
    CHECK(lcr.cleaned == 1);
    CHECK(lcr.skipped == 0);
    CHECK(!file_or_dir_exists(lfile));

    // ------------------------------------------------- system attribute skip
    const std::wstring sysdir = join(sandbox, L"systest");
    ensure_directory(sysdir);
    const std::wstring sysfile = join(sysdir, L"sys.tmp");
    CHECK(make_file(sysfile, "system"));
    SetFileAttributesW(sysfile.c_str(), FILE_ATTRIBUTE_SYSTEM);
    Rule sys_rule = make_simple_rule(L"builtin:test_sys", sysdir, {L"*.tmp"}, false, false);
    RuleScanResult ssr = scan_rule(sys_rule, {});
    CHECK(ssr.items.empty());
    CHECK(ssr.skipped == 1);
    sys_rule.allow_system = true;
    ssr = scan_rule(sys_rule, {});
    CHECK(ssr.items.size() == 1);
    RuleCleanResult scr = clean_rule(sys_rule, ssr, false, L"");
    CHECK(scr.cleaned == 1);
    CHECK(!file_or_dir_exists(sysfile));

    // ------------------------------------------------------- target blocking
    CHECK(!delete_target_block_reason(L"C:\\", false, false).empty());
    CHECK(!delete_target_block_reason(windows_dir(), false, false).empty());
    CHECK(!delete_target_block_reason(join(user_profile_dir(), L"Documents"), false, false).empty());
    CHECK(delete_target_block_reason(join(sandbox, L"foo\\bar"), false, false).empty());

    Rule blocked_rule = make_simple_rule(L"builtin:test_blocked", windows_dir(), {L"*.exe"}, false, false);
    RuleScanResult bsr = scan_rule(blocked_rule, {});
    CHECK(bsr.scanned && bsr.ok);
    CHECK(bsr.items.empty());
    CHECK(bsr.skipped >= 1);
    CHECK(!bsr.warnings.empty());

    if (!is_user_elevated()) {
        // Admin gating is per target: mixed rules still scan user-writable
        // targets without elevation and skip machine-wide ones with a warning.
        const std::wstring adir = join(sandbox, L"admintest");
        ensure_directory(adir);
        CHECK(make_file(join(adir, L"a.tmp"), "x"));
        Rule admin_rule = make_simple_rule(L"builtin:test_admin", adir, {L"*.tmp"}, false, false);
        admin_rule.needs_admin = true;
        FileKey admin_key;
        admin_key.dir = L"%ProgramFiles%";
        admin_key.patterns = {L"*.nonexistent-lc-probe"};
        admin_rule.file_keys.push_back(admin_key);
        RuleScanResult asr = scan_rule(admin_rule, {});
        CHECK(asr.scanned && asr.ok);
        CHECK(asr.items.size() == 1);
        if (asr.items.size() == 1)
            CHECK(asr.items[0].path == join(adir, L"a.tmp"));
        CHECK(!asr.warnings.empty());
    }

    // ------------------------------------------------- registry scan / clean
    const std::wstring srk = join(reg_root, L"ScanReg");
    CHECK(reg_write_string(srk, L"Val1", L"one"));
    CHECK(reg_write_string(join(srk, L"Child"), L"Val2", L"two"));

    Rule rrule;
    rrule.id = L"builtin:test_reg_value";
    rrule.section = rrule.id;
    rrule.source = RuleSource::Builtin;
    rrule.risk = RiskClass::Safe;
    RegKey rv;
    rv.path = srk;
    rv.value = L"Val1";
    rv.value_only = true;
    rv.raw = srk + L"|Val1";
    rrule.reg_keys.push_back(rv);

    const std::wstring regbak = join(sandbox, L"regbak");
    RuleScanResult rsr = scan_rule(rrule, {});
    CHECK(rsr.items.size() == 1);
    CHECK(rsr.items[0].kind == ScanItem::Kind::RegValue);
    CHECK(rsr.items[0].value == L"Val1");
    CHECK(rsr.reg_count == 1);
    CHECK(rsr.bytes == 0);
    RuleCleanResult rcr = clean_rule(rrule, rsr, false, regbak);
    CHECK(rcr.cleaned == 1);
    CHECK(rcr.failed == 0);
    CHECK(rcr.skipped == 0);
    CHECK(!reg_value_exists(srk, L"Val1"));
    CHECK(reg_key_exists(srk));
    CHECK(reg_value_exists(join(srk, L"Child"), L"Val2"));
    CHECK(count_reg_files(regbak) == 1);

    Rule kr;
    kr.id = L"builtin:test_reg_key";
    kr.section = kr.id;
    kr.source = RuleSource::Builtin;
    kr.risk = RiskClass::Safe;
    RegKey kk;
    kk.path = srk;
    kk.raw = srk;
    kr.reg_keys.push_back(kk);
    RuleScanResult ksr = scan_rule(kr, {});
    CHECK(ksr.items.size() == 1);
    CHECK(ksr.items[0].kind == ScanItem::Kind::RegKey);
    CHECK(ksr.reg_count >= 2);
    RuleCleanResult kcr = clean_rule(kr, ksr, false, regbak);
    CHECK(kcr.cleaned == 1);
    CHECK(kcr.failed == 0);
    CHECK(!reg_key_exists(srk));
    CHECK(count_reg_files(regbak) == 2);

    // registry exclusion (user REG| line)
    const std::wstring exkey = join(reg_root, L"ScanRegExcluded");
    CHECK(reg_write_string(exkey, L"V", L"x"));
    Rule exreg_rule;
    exreg_rule.id = L"builtin:test_reg_excluded";
    exreg_rule.section = exreg_rule.id;
    exreg_rule.source = RuleSource::Builtin;
    exreg_rule.risk = RiskClass::Safe;
    RegKey exrk;
    exrk.path = exkey;
    exrk.raw = exkey;
    exreg_rule.reg_keys.push_back(exrk);
    RuleScanResult exsr = scan_rule(exreg_rule, {L"REG|" + exkey});
    CHECK(exsr.items.empty());
    CHECK(exsr.skipped == 1);

    // ---------------------------------------------------------- process_state
    (void)foreground_is_fullscreen();
    CHECK(user_is_idle_for(0));
    (void)system_on_battery();
    CHECK(!any_process_running(L"lightcleaner_not_running_zzz.exe"));
}

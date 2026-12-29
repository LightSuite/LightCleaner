#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "test_util.h"

#include "../core/debloat.h"
#include "../core/tune.h"
#include "../platform/debloat.h"
#include "../platform/registry.h"
#include "../platform/tune.h"
#include "../platform/util.h"

namespace {

bool contains_ci_deb(const std::wstring& haystack, const wchar_t* needle)
{
    std::wstring lower = haystack;
    for (wchar_t& ch : lower)
        ch = static_cast<wchar_t>(towlower(ch));
    std::wstring n = needle;
    for (wchar_t& ch : n)
        ch = static_cast<wchar_t>(towlower(ch));
    return lower.find(n) != std::wstring::npos;
}

bool is_protected_package(const std::wstring& name)
{
    static const wchar_t* kProtected[] = {
        L"Microsoft.DesktopAppInstaller", L"Microsoft.WindowsStore", L"Microsoft.WindowsTerminal",
        L"Microsoft.WindowsNotepad", L"Microsoft.Paint", L"Microsoft.Windows.Photos",
        L"Microsoft.ScreenSketch", L"Microsoft.WindowsCalculator", L"Microsoft.WindowsCamera",
        L"Microsoft.WindowsAlarms", L"Microsoft.WindowsSoundRecorder", L"MicrosoftWindows.Client.CoreAI"
    };
    for (const wchar_t* p : kProtected)
        if (_wcsicmp(name.c_str(), p) == 0)
            return true;
    return false;
}

} // namespace

void test_debloat()
{
    const std::vector<DebloatTweak>& catalog = debloat_catalog();
    const std::vector<TuneTweak>& opt = tune_catalog();
    int counts[10] = {};
    int safe_count = 0, adv_count = 0;
    std::vector<std::wstring> ids;
    std::set<std::wstring> seen_ops;
    bool ops_unique = true;
    for (const DebloatTweak& t : catalog) {
        CHECK(!t.id.empty());
        CHECK(std::find(ids.begin(), ids.end(), t.id) == ids.end());
        ids.push_back(t.id);
        CHECK(!t.title.empty());
        CHECK(!t.description.empty());
        CHECK_MSG(t.description.size() <= 140, t.id);
        CHECK(!t.ops.empty());
        CHECK(find_debloat(t.id) == &t);
        const int ci = static_cast<int>(t.category);
        CHECK(ci >= 0 && ci < kDebloatCategoryCount);
        if (ci >= 0 && ci < kDebloatCategoryCount)
            ++counts[ci];
        CHECK_MSG(t.requires_admin == debloat_tweak_requires_admin(t), t.id);
        if (t.advanced)
            ++adv_count;
        else
            ++safe_count;
        for (const DebloatOp& op : t.ops) {
            if (!seen_ops.insert(debloat_op_identity(op)).second)
                ops_unique = false;
            if (op.kind == DebloatOpKind::Registry) {
                CHECK(!contains_ci_deb(op.tune.key_path, L"visualeffects"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"dwm"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"IsEducationEnvironment"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"VisualFX"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"MinAnimate"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"IconsOnly"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"ShowPreviewHandlers"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"Thumbnail"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"Transparency"));
                CHECK(!contains_ci_deb(op.tune.value_name, L"Animations"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"Windows Defender"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"WinDefend"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"SecurityHealth"));
                CHECK(!contains_ci_deb(op.tune.key_path, L"WindowsUpdate"));
                CHECK(op.tune.key_path.size() >= 5 && op.tune.key_path[4] == L'\\');
            } else if (op.kind == DebloatOpKind::ServiceStart) {
                CHECK(!op.tune.service_name.empty());
                CHECK(op.tune.value_name == L"Start");
                CHECK(op.tune.target.kind == TuneValueKind::Dword);
                const std::wstring& s = op.tune.service_name;
                CHECK(_wcsicmp(s.c_str(), L"SysMain") != 0);
                CHECK(_wcsicmp(s.c_str(), L"WSearch") != 0);
                CHECK(_wcsicmp(s.c_str(), L"DiagTrack") != 0);
                CHECK(_wcsicmp(s.c_str(), L"Dosvc") != 0);
                CHECK(!contains_ci_deb(s, L"windefend"));
                CHECK(!contains_ci_deb(s, L"wscsvc"));
                CHECK(!contains_ci_deb(s, L"mpssvc"));
                CHECK(!contains_ci_deb(s, L"eventlog"));
                CHECK(!contains_ci_deb(s, L"rpcss"));
            } else if (op.kind == DebloatOpKind::ScheduledTask) {
                CHECK(op.task_path.size() > 2 && op.task_path[0] == L'\\' &&
                      op.task_path[1] == L'M');
            } else if (op.kind == DebloatOpKind::AppxPackage) {
                CHECK(!op.package_name.empty());
                CHECK(!op.store_id.empty());
                CHECK(!is_protected_package(op.package_name));
                CHECK(t.advanced);
                CHECK(!t.requires_admin);
            } else {
                CHECK(!op.command_id.empty());
                CHECK(t.advanced);
            }
        }
    }
    CHECK(ops_unique);
    CHECK(counts[0] == 10); // Ads
    CHECK(counts[1] == 8);  // Telemetry
    CHECK(counts[2] == 7);  // AI
    CHECK(counts[3] == 4);  // Search
    CHECK(counts[4] == 5);  // Shell
    CHECK(counts[5] == 5);  // Cloud
    CHECK(counts[6] == 5);  // Privacy
    CHECK(counts[7] == 23); // Apps
    CHECK(counts[8] == 10); // Tasks
    CHECK(counts[9] == 10); // Services
    CHECK(catalog.size() == 87);
    CHECK(safe_count == 38);
    CHECK(adv_count == 49);
    CHECK(debloat_safe_preset().size() == 38);
    bool safe_has_removal = false;
    for (const DebloatTweak* t : debloat_safe_preset()) {
        for (const DebloatOp& op : t->ops)
            if (op.kind == DebloatOpKind::AppxPackage || op.kind == DebloatOpKind::Command)
                safe_has_removal = true;
    }
    CHECK(!safe_has_removal);
    const auto standard_preset = debloat_standard_preset();
    CHECK(standard_preset.size() > debloat_safe_preset().size());
    bool standard_has_removal = false;
    bool standard_has_advanced = false;
    for (const DebloatTweak* t : standard_preset) {
        if (t->advanced)
            standard_has_advanced = true;
        for (const DebloatOp& op : t->ops)
            if (op.kind == DebloatOpKind::AppxPackage || op.kind == DebloatOpKind::Command)
                standard_has_removal = true;
    }
    CHECK(!standard_has_removal);
    CHECK(standard_has_advanced);

    // No shared registry value or service between Optimize and Debloat (or
    // between rows of either catalog): each original has exactly one owner.
    std::set<std::wstring> owned;
    bool opt_unique = true;
    for (const TuneTweak& t : opt) {
        for (const TuneOp& op : t.ops) {
            const std::wstring key = tune_op_identity(op);
            if (!owned.insert(key).second)
                opt_unique = false;
        }
    }
    bool cross_unique = true;
    for (const DebloatTweak& t : catalog) {
        for (const DebloatOp& op : t.ops) {
            if (op.kind == DebloatOpKind::Registry || op.kind == DebloatOpKind::ServiceStart) {
                const std::wstring key = tune_op_identity(op.tune);
                if (!owned.insert(key).second)
                    cross_unique = false;
            }
        }
    }
    CHECK(opt_unique);
    CHECK(cross_unique);

    // ------------------------------------------------------- state codec
    std::vector<DebloatSavedTweak> saved;
    DebloatSavedTweak reg_entry;
    reg_entry.id = L"ads.content_delivery";
    DebloatSavedOp rop;
    rop.identity = L"r|HKCU\\Software\\Test|Value|With|Pipe";
    rop.kind = DebloatOpKind::Registry;
    rop.reg_value = tune_expand_string(L"%TEMP%\\line\nnext|pipe");
    rop.reg_value.raw_type = REG_EXPAND_SZ;
    rop.key_existed = false;
    reg_entry.ops.push_back(rop);
    DebloatSavedOp bop;
    bop.identity = L"r|HKCU\\Software\\Test|Bin";
    bop.kind = DebloatOpKind::Registry;
    bop.reg_value = tune_binary({ 0, 1, 2, 255, 64 });
    bop.reg_value.raw_type = REG_BINARY;
    reg_entry.ops.push_back(bop);
    DebloatSavedOp qop;
    qop.identity = L"r|HKCU\\Software\\Test|Qw";
    qop.kind = DebloatOpKind::Registry;
    qop.reg_value = tune_qword(0x1122334455667788ULL);
    qop.reg_value.raw_type = REG_QWORD;
    reg_entry.ops.push_back(qop);
    DebloatSavedOp sop;
    sop.identity = L"s|RetailDemo";
    sop.kind = DebloatOpKind::ServiceStart;
    sop.reg_value = tune_dword(2);
    sop.service_existed = true;
    sop.service_running = true;
    reg_entry.ops.push_back(sop);
    DebloatSavedOp top;
    top.identity = L"t|\\Microsoft\\Windows\\Test";
    top.kind = DebloatOpKind::ScheduledTask;
    top.task_existed = true;
    top.task_enabled = true;
    reg_entry.ops.push_back(top);
    DebloatSavedOp aop;
    aop.identity = L"a|Microsoft.BingNews";
    aop.kind = DebloatOpKind::AppxPackage;
    aop.appx_installed = true;
    aop.appx_full_name = L"Microsoft.BingNews_4.54_x64__8wekyb3d8bbwe";
    aop.appx_family = L"Microsoft.BingNews_8wekyb3d8bbwe";
    aop.appx_version = L"4.54.63057.0";
    reg_entry.ops.push_back(aop);
    DebloatSavedOp cop;
    cop.identity = L"c|onedrive_uninstall";
    cop.kind = DebloatOpKind::Command;
    cop.command_installed = true;
    cop.command_meta = L"C:\\Windows\\System32\\OneDriveSetup.exe";
    reg_entry.ops.push_back(cop);
    saved.push_back(reg_entry);
    const std::wstring ini = debloat_state_to_ini(saved);
    const std::vector<DebloatSavedTweak> parsed = debloat_state_from_ini(ini);
    CHECK(parsed.size() == 1);
    if (parsed.size() == 1) {
        CHECK(parsed[0].id == L"ads.content_delivery");
        CHECK(parsed[0].ops.size() == 7);
        if (parsed[0].ops.size() == 7) {
            const DebloatSavedOp& r = parsed[0].ops[0];
            CHECK(r.identity == rop.identity);
            CHECK(r.kind == DebloatOpKind::Registry);
            CHECK(r.reg_value.kind == TuneValueKind::ExpandString);
            CHECK(r.reg_value.text == rop.reg_value.text);
            CHECK(r.reg_value.raw_type == REG_EXPAND_SZ);
            CHECK(!r.key_existed);
            const DebloatSavedOp& b = parsed[0].ops[1];
            CHECK(b.reg_value.kind == TuneValueKind::Binary);
            CHECK(b.reg_value.bytes == bop.reg_value.bytes);
            CHECK(b.reg_value.raw_type == REG_BINARY);
            const DebloatSavedOp& q = parsed[0].ops[2];
            CHECK(q.reg_value.kind == TuneValueKind::Qword);
            CHECK(q.reg_value.number == 0x1122334455667788ULL);
            const DebloatSavedOp& s = parsed[0].ops[3];
            CHECK(s.kind == DebloatOpKind::ServiceStart);
            CHECK(s.service_existed && s.service_running && s.reg_value.number == 2);
            const DebloatSavedOp& t = parsed[0].ops[4];
            CHECK(t.kind == DebloatOpKind::ScheduledTask && t.task_existed && t.task_enabled);
            const DebloatSavedOp& a = parsed[0].ops[5];
            CHECK(a.kind == DebloatOpKind::AppxPackage && a.appx_installed);
            CHECK(a.appx_full_name == aop.appx_full_name && a.appx_family == aop.appx_family &&
                  a.appx_version == aop.appx_version);
            const DebloatSavedOp& c = parsed[0].ops[6];
            CHECK(c.kind == DebloatOpKind::Command && c.command_installed &&
                  c.command_meta == cop.command_meta);
        }
    }
    CHECK(debloat_state_from_ini(L"").empty());
    CHECK(debloat_state_from_ini(L"[tweak:bad]\nop=z|garbage\n[tweak:also]\nop=r|missing\n").empty());

    // ------------------------------------ raw value roundtrip (test key)
    const std::wstring root =
        L"HKCU\\Software\\LightCleanerTests\\Debloat" + std::to_wstring(GetCurrentProcessId());
    reg_delete_key_tree(root);
    const wchar_t* raw_w = L"%TEMP%\\debloat raw";
    std::vector<unsigned char> raw_sz;
    for (const wchar_t* p = raw_w; *p; ++p) {
        raw_sz.push_back(static_cast<unsigned char>(*p & 0xFF));
        raw_sz.push_back(static_cast<unsigned char>((*p >> 8) & 0xFF));
    }
    raw_sz.push_back(0);
    raw_sz.push_back(0);
    CHECK(reg_write_raw(root, L"Expand", REG_EXPAND_SZ, raw_sz));
    const unsigned char bin[] = { 0, 1, 2, 255, 64 };
    CHECK(reg_write_raw(root, L"Bin", REG_BINARY, std::vector<unsigned char>(bin, bin + 5)));
    unsigned long long qw = 0x1122334455667788ULL;
    std::vector<unsigned char> raw_qw(sizeof(qw));
    memcpy(raw_qw.data(), &qw, sizeof(qw));
    CHECK(reg_write_raw(root, L"Qw", REG_QWORD, raw_qw));
    DWORD type = 0;
    bool exists = false;
    std::vector<unsigned char> data;
    CHECK(reg_read_raw(root, L"Expand", type, data, exists));
    CHECK(exists && type == REG_EXPAND_SZ && data == raw_sz);
    CHECK(reg_read_raw(root, L"Bin", type, data, exists));
    CHECK(exists && type == REG_BINARY && data == std::vector<unsigned char>(bin, bin + 5));
    CHECK(reg_read_raw(root, L"Qw", type, data, exists));
    CHECK(exists && type == REG_QWORD && data == raw_qw);
    CHECK(reg_read_raw(root, L"Missing", type, data, exists));
    CHECK(!exists);

    // ---------------------------------- tune apply/revert preserves raw type
    TuneTweak tw;
    tw.id = L"test.raw";
    tw.requires_admin = false;
    TuneOp op;
    op.key_path = root;
    op.value_name = L"Qw";
    op.target = tune_dword(7);
    op.default_value = tune_dword(0);
    tw.ops = { op };
    std::vector<TuneSavedTweak> tsaved;
    std::wstring err;
    CHECK(tune_apply(tw, tsaved, err));
    DWORD written = 0;
    CHECK(reg_read_dword(root, L"Qw", written));
    CHECK(written == 7);
    CHECK(tune_revert(tw, tsaved, err));
    CHECK(reg_read_raw(root, L"Qw", type, data, exists));
    CHECK(exists && type == REG_QWORD && data == raw_qw);

    // Empty key created by apply is removed on revert; pre-existing stays.
    TuneTweak newkey;
    newkey.id = L"test.newkey";
    TuneOp nop;
    nop.key_path = root + L"\\Created";
    nop.value_name = L"V";
    nop.target = tune_dword(1);
    nop.default_value = tune_absent();
    newkey.ops = { nop };
    std::vector<TuneSavedTweak> ktsaved;
    CHECK(tune_apply(newkey, ktsaved, err));
    CHECK(reg_value_exists(nop.key_path, nop.value_name));
    CHECK(tune_revert(newkey, ktsaved, err));
    CHECK(!reg_key_exists(nop.key_path));

    // Restore defaults targets: saved + available non-default rows, reverse order.
    {
        CHECK(catalog.size() > 3);
        std::vector<bool> avail(catalog.size(), true);
        std::vector<bool> at_def(catalog.size(), true);
        avail[2] = false;
        at_def[2] = false;
        at_def[1] = false;
        std::vector<DebloatSavedTweak> rsaved(1);
        rsaved[0].id = catalog[0].id;
        const auto targets = debloat_restore_defaults_targets(rsaved, avail, at_def);
        CHECK(targets.size() == 2);
        if (targets.size() == 2) {
            CHECK(targets[0] == &catalog[1]);
            CHECK(targets[1] == &catalog[0]);
        }
        CHECK(debloat_restore_defaults_targets({}, avail, at_def).size() == 1);
        CHECK(debloat_restore_defaults_targets({}, avail,
                                               std::vector<bool>(catalog.size(), true))
                  .empty());
        bool expected_removal = false;
        for (const DebloatOp& op : catalog[1].ops)
            if (op.kind == DebloatOpKind::AppxPackage || op.kind == DebloatOpKind::Command)
                expected_removal = true;
        CHECK(debloat_tweak_has_removal(catalog[1]) == expected_removal);
    }

    // Read-only live refresh: registry/SCM/task/Appx probe must return a
    // status+availability per catalog row without crashing (values vary by PC).
    {
        const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<int> statuses;
        std::vector<bool> available;
        std::vector<bool> at_default;
        debloat_refresh_states({}, statuses, available, at_default);
        CHECK(statuses.size() == catalog.size());
        CHECK(available.size() == catalog.size());
        CHECK(at_default.size() == catalog.size());
        bool range_ok = true;
        for (int st : statuses)
            if (st < 0 || st > 3)
                range_ok = false;
        CHECK(range_ok);
        if (SUCCEEDED(hr_com))
            CoUninitialize();
    }

    // ----------------------------------------------- DEV walls (debloat)
    lc_set_dev_mode(true);
    std::vector<DebloatSavedTweak> dev_saved;
    err.clear();
    CHECK(!debloat_apply(catalog[0], dev_saved, err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!debloat_revert(catalog[0], dev_saved, err));
    CHECK(err == L"Disabled in DEV mode.");
    lc_set_dev_mode(false);

    reg_delete_key_tree(root);
}

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "test_util.h"

#include "../core/explorer_restart.h"
#include "../core/tune.h"
#include "../platform/registry.h"
#include "../platform/shell_health.h"
#include "../platform/tune.h"
#include "../platform/util.h"

namespace {

bool tune_contains_ci(const std::wstring& haystack, const wchar_t* needle)
{
    std::wstring lower = haystack;
    for (wchar_t& ch : lower)
        ch = static_cast<wchar_t>(towlower(ch));
    std::wstring n = needle;
    for (wchar_t& ch : n)
        ch = static_cast<wchar_t>(towlower(ch));
    return lower.find(n) != std::wstring::npos;
}

} // namespace

void test_tune()
{
    // ------------------------------------------------------------- catalog
    const std::vector<TuneTweak>& catalog = tune_catalog();
    CHECK(!catalog.empty());
    std::vector<std::wstring> seen_ids;
    int counts[5] = {};
    for (const TuneTweak& t : catalog) {
        CHECK(!t.id.empty());
        CHECK(std::find(seen_ids.begin(), seen_ids.end(), t.id) == seen_ids.end());
        seen_ids.push_back(t.id);
        CHECK(!t.title.empty());
        CHECK(!t.description.empty());
        CHECK(!t.ops.empty());
        CHECK_MSG(t.requires_admin == tune_ops_require_admin(t.ops), t.id);
        const int ci = static_cast<int>(t.category);
        CHECK(ci >= 0 && ci < 5);
        if (ci >= 0 && ci < 5)
            ++counts[ci];
        // Guard: the optimizer never turns off visuals, animations or previews.
        for (const TuneOp& op : t.ops) {
            CHECK(!tune_contains_ci(op.key_path, L"visualeffects"));
            CHECK(!tune_contains_ci(op.key_path, L"dwm"));
            CHECK(!tune_contains_ci(op.value_name, L"VisualFX"));
            CHECK(!tune_contains_ci(op.value_name, L"Transparency"));
            CHECK(!tune_contains_ci(op.value_name, L"Animations"));
            CHECK(!tune_contains_ci(op.value_name, L"IconsOnly"));
            CHECK(!tune_contains_ci(op.value_name, L"ThumbnailCache"));
            CHECK(!tune_contains_ci(op.value_name, L"MinAnimate"));
            CHECK(op.target.kind != TuneValueKind::Absent || op.default_value.kind != TuneValueKind::Absent);
            if (!op.service_name.empty()) {
                CHECK(op.value_name == L"Start");
                CHECK(op.target.kind == TuneValueKind::Dword);
                CHECK(op.default_value.kind == TuneValueKind::Dword);
                CHECK(tune_contains_ci(op.key_path, L"\\Services\\"));
            }
        }
    }
    CHECK(counts[0] >= 8); // Explorer & Shell
    CHECK(counts[1] >= 3); // System
    CHECK(counts[2] >= 3); // Gaming & Multimedia
    CHECK(counts[3] >= 5); // Services & Background
    CHECK(counts[4] >= 4); // Memory, Disk & Shutdown
    CHECK(find_tune(L"missing.tweak") == nullptr);
    CHECK(find_tune(L"explorer.icon_cache") != nullptr);
    CHECK(tune_category_label(TuneCategory::Gaming) == L"GAMING & MULTIMEDIA");
    CHECK(tune_category_label(TuneCategory::Services) == L"SERVICES & BACKGROUND");
    CHECK(tune_category_label(TuneCategory::MemoryDisk) == L"MEMORY, DISK & SHUTDOWN");
    CHECK(tune_standard_preset().size() == catalog.size());
    {
        // Boost page Game boost section: ordered recommended gaming tweaks.
        const std::vector<const TuneTweak*> gb = game_boost_catalog();
        CHECK(gb.size() == 9);
        const wchar_t* expected[] = {
            L"gaming.game_mode", L"gaming.game_dvr", L"gaming.mmcss_games",
            L"gaming.mouse_acceleration", L"gaming.gpu_scheduling",
            L"system.power_throttling", L"system.multimedia",
            L"system.priority", L"services.background_apps",
        };
        for (size_t i = 0; i < gb.size() && i < 9; ++i)
            CHECK(gb[i]->id == expected[i]);
        const TuneTweak* gm = find_tune(L"gaming.game_mode");
        CHECK(gm && !gm->requires_admin && gm->ops.size() == 2);
        if (gm && gm->ops.size() == 2) {
            CHECK(gm->ops[0].key_path == L"HKCU\\Software\\Microsoft\\GameBar");
            CHECK(gm->ops[0].value_name == L"AutoGameModeEnabled");
            CHECK(gm->ops[0].target.kind == TuneValueKind::Dword && gm->ops[0].target.number == 1);
        }
        const TuneTweak* ma = find_tune(L"gaming.mouse_acceleration");
        CHECK(ma && !ma->requires_admin && ma->ops.size() == 3);
        if (ma && ma->ops.size() == 3) {
            CHECK(ma->ops[0].value_name == L"MouseSpeed" && ma->ops[0].target.text == L"0");
            CHECK(ma->ops[1].value_name == L"MouseThreshold1" && ma->ops[2].value_name == L"MouseThreshold2");
        }
        const TuneTweak* hags = find_tune(L"gaming.gpu_scheduling");
        CHECK(hags && hags->needs_reboot && hags->advanced);
    }
    {
        bool has_advanced = false;
        for (const TuneTweak& t : catalog)
            if (t.advanced)
                has_advanced = true;
        CHECK(has_advanced);
    }

    const TuneTweak* menu = find_tune(L"explorer.menu_delay");
    CHECK(menu && !menu->requires_admin && menu->ops.size() == 1);
    if (menu && menu->ops.size() == 1) {
        CHECK(menu->ops[0].key_path == L"HKCU\\Control Panel\\Desktop");
        CHECK(menu->ops[0].value_name == L"MenuShowDelay");
        CHECK(menu->ops[0].target.kind == TuneValueKind::String);
        CHECK(menu->ops[0].target.text == L"200");
        CHECK(menu->ops[0].default_value.kind == TuneValueKind::String);
        CHECK(menu->ops[0].default_value.text == L"400");
    }
    const TuneTweak* icon = find_tune(L"explorer.icon_cache");
    CHECK(icon && icon->requires_admin && icon->ops.size() == 1);
    if (icon && icon->ops.size() == 1) {
        CHECK(icon->ops[0].key_path ==
              L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer");
        CHECK(icon->ops[0].value_name == L"MaxCachedIcons");
        CHECK(icon->ops[0].target.kind == TuneValueKind::String);
        CHECK(icon->ops[0].target.text == L"8192");
        CHECK(icon->ops[0].default_value.kind == TuneValueKind::Absent);
    }
    const TuneTweak* thumb = find_tune(L"explorer.thumbnail_cache");
    CHECK(thumb && thumb->requires_admin && thumb->ops.size() == 2);
    if (thumb && thumb->ops.size() == 2) {
        CHECK(thumb->ops[0].target.kind == TuneValueKind::Dword && thumb->ops[0].target.number == 0);
        CHECK(thumb->ops[0].default_value.kind == TuneValueKind::Dword &&
              thumb->ops[0].default_value.number == 3);
        CHECK(tune_contains_ci(thumb->ops[1].key_path, L"WOW6432Node"));
    }
    const TuneTweak* folder = find_tune(L"explorer.folder_discovery");
    CHECK(folder && folder->advanced && !folder->requires_admin && folder->needs_explorer_restart);
    if (folder && folder->ops.size() == 1) {
        CHECK(folder->ops[0].target.kind == TuneValueKind::String &&
              folder->ops[0].target.text == L"NotSpecified");
        CHECK(folder->ops[0].default_value.kind == TuneValueKind::Absent);
    }
    const TuneTweak* priority = find_tune(L"system.priority");
    CHECK(priority && priority->advanced && priority->requires_admin);
    if (priority && priority->ops.size() == 1) {
        CHECK(priority->ops[0].target.kind == TuneValueKind::Dword &&
              priority->ops[0].target.number == 38);
        CHECK(priority->ops[0].default_value.kind == TuneValueKind::Dword &&
              priority->ops[0].default_value.number == 2);
    }
    const TuneTweak* media = find_tune(L"system.multimedia");
    CHECK(media && media->advanced && media->requires_admin && media->ops.size() == 2);
    if (media && media->ops.size() == 2) {
        CHECK(media->ops[0].value_name == L"SystemResponsiveness");
        CHECK(media->ops[0].target.number == 10 && media->ops[0].default_value.number == 20);
        CHECK(media->ops[1].value_name == L"NetworkThrottlingIndex");
        CHECK(media->ops[1].target.number == 0xFFFFFFFFul &&
              media->ops[1].default_value.number == 10);
    }

    const TuneTweak* quick = find_tune(L"explorer.quick_access");
    CHECK(quick && quick->advanced && quick->needs_explorer_restart && quick->ops.size() == 3);
    if (quick && quick->ops.size() == 3) {
        CHECK(quick->ops[0].value_name == L"LaunchTo" && quick->ops[0].target.number == 1);
        CHECK(quick->ops[1].value_name == L"ShowRecent" && quick->ops[1].target.number == 0);
        CHECK(quick->ops[2].value_name == L"ShowFrequent" && quick->ops[2].target.number == 0);
    }
    const TuneTweak* sysmain = find_tune(L"services.sysmain");
    CHECK(sysmain && sysmain->advanced && sysmain->requires_admin && sysmain->ops.size() == 2);
    if (sysmain && sysmain->ops.size() == 2) {
        CHECK(sysmain->ops[0].service_name == L"SysMain" && sysmain->ops[0].target.number == 4 &&
              sysmain->ops[0].default_value.number == 2);
        CHECK(sysmain->ops[1].value_name == L"EnablePrefetcher" &&
              sysmain->ops[1].target.number == 0 && sysmain->ops[1].default_value.number == 3);
    }
    const TuneTweak* search = find_tune(L"services.search");
    CHECK(search && search->ops.size() == 1 && search->ops[0].service_name == L"WSearch" &&
          search->ops[0].target.number == 4);
    const TuneTweak* telemetry = find_tune(L"services.telemetry");
    CHECK(telemetry && telemetry->ops.size() == 2 &&
          telemetry->ops[0].service_name == L"DiagTrack" && telemetry->ops[0].target.number == 4);
    const TuneTweak* gpu = find_tune(L"gaming.gpu_scheduling");
    CHECK(gpu && gpu->needs_reboot && gpu->ops.size() == 1 && gpu->ops[0].value_name == L"HwSchMode" &&
          gpu->ops[0].target.number == 2 && gpu->ops[0].default_value.number == 1);
    const TuneTweak* game_dvr = find_tune(L"gaming.game_dvr");
    CHECK(game_dvr && game_dvr->requires_admin && game_dvr->ops.size() == 3);
    const TuneTweak* power = find_tune(L"system.power_throttling");
    CHECK(power && power->ops.size() == 1 && power->ops[0].value_name == L"PowerThrottlingOff" &&
          power->ops[0].target.number == 1);
    const TuneTweak* kernel = find_tune(L"memory.kernel_cache");
    CHECK(kernel && kernel->needs_reboot && kernel->ops.size() == 2);
    const TuneTweak* fast_shutdown = find_tune(L"shutdown.fast");
    CHECK(fast_shutdown && fast_shutdown->requires_admin && fast_shutdown->ops.size() == 4);

    // ------------------------------------------------- values and satisfied
    CHECK(tune_values_equal(tune_absent(), tune_absent()));
    CHECK(!tune_values_equal(tune_absent(), tune_string(L"")));
    CHECK(tune_values_equal(tune_string(L"x"), tune_string(L"x")));
    CHECK(!tune_values_equal(tune_string(L"x"), tune_string(L"y")));
    CHECK(tune_values_equal(tune_dword(38), tune_dword(38)));
    CHECK(!tune_values_equal(tune_dword(38), tune_string(L"38")));

    TuneOp op_dw;
    op_dw.key_path = L"HKCU\\Software\\LightCleanerTests\\TuneOp";
    op_dw.value_name = L"Dw";
    op_dw.target = tune_dword(1);
    op_dw.default_value = tune_dword(0);
    CHECK(tune_op_is_satisfied(op_dw, tune_dword(1)));
    CHECK(!tune_op_is_satisfied(op_dw, tune_dword(0)));
    CHECK(!tune_op_is_satisfied(op_dw, tune_string(L"1")));
    TuneOp op_abs;
    op_abs.target = tune_absent();
    CHECK(tune_op_is_satisfied(op_abs, tune_absent()));
    CHECK(!tune_op_is_satisfied(op_abs, tune_string(L"")));

    TuneTweak tw_state;
    tw_state.ops = { op_dw, op_abs };
    CHECK(tune_tweak_is_applied(tw_state, { tune_dword(1), tune_absent() }));
    CHECK(tune_tweak_is_applied(tw_state, { tune_dword(1) })); // missing == absent
    CHECK(!tune_tweak_is_applied(tw_state, { tune_dword(1), tune_dword(0) }));
    CHECK(!tune_tweak_is_applied(tw_state, { tune_dword(0), tune_absent() }));
    TuneTweak empty_tweak;
    CHECK(!tune_tweak_is_applied(empty_tweak, {}));
    TuneTweak tw_def;
    tw_def.ops = { op_dw, op_abs };
    CHECK(tune_tweak_is_default(tw_def, { tune_dword(0), tune_absent() }));
    CHECK(tune_tweak_is_default(tw_def, { tune_dword(0) })); // missing == absent
    CHECK(!tune_tweak_is_default(tw_def, { tune_dword(1), tune_absent() }));
    CHECK(!tune_tweak_is_default(tw_def, { tune_dword(0), tune_dword(0) }));
    CHECK(!tune_tweak_is_default(empty_tweak, {}));

    // ------------------------------------------------ state serialization
    std::vector<TuneSavedTweak> saved;
    TuneSavedTweak e1;
    e1.id = L"explorer.menu_delay";
    e1.originals = { tune_string(L"400") };
    TuneSavedTweak e2;
    e2.id = L"multi.op";
    e2.originals = { tune_absent(), tune_dword(4294967295ul), tune_string(L"line1\nline2%25") };
    saved = { e1, e2 };
    const std::wstring ini = tune_state_to_ini(saved);
    const std::vector<TuneSavedTweak> parsed = tune_state_from_ini(ini);
    CHECK(parsed.size() == 2);
    CHECK(find_saved_tweak(parsed, L"explorer.menu_delay") != nullptr);
    if (parsed.size() == 2) {
        CHECK(parsed[0].id == L"explorer.menu_delay" && parsed[0].originals.size() == 1 &&
              parsed[0].originals[0].kind == TuneValueKind::String &&
              parsed[0].originals[0].text == L"400");
        CHECK(parsed[1].id == L"multi.op" && parsed[1].originals.size() == 3);
        if (parsed[1].originals.size() == 3) {
            CHECK(parsed[1].originals[0].kind == TuneValueKind::Absent);
            CHECK(parsed[1].originals[1].kind == TuneValueKind::Dword &&
                  parsed[1].originals[1].number == 4294967295ul);
            CHECK(parsed[1].originals[2].kind == TuneValueKind::String &&
                  parsed[1].originals[2].text == L"line1\nline2%25");
        }
    }
    CHECK(tune_state_from_ini(L"").empty());
    CHECK(tune_state_from_ini(L"garbage\n[tweak:]\nop=0|s|0|x\n[tweak:a]\nop=bad\n[tweak:b]\nop=0|z|0|x\n").empty());
    const std::vector<TuneSavedTweak> dup =
        tune_state_from_ini(L"[tweak:one]\nop=0|s|0|first\n[tweak:one]\nop=0|s|0|second\n");
    CHECK(dup.size() == 1 && dup[0].originals.size() == 1 && dup[0].originals[0].text == L"first");

    std::vector<TuneSavedTweak> mut = { e1 };
    TuneSavedTweak upd;
    upd.id = L"explorer.menu_delay";
    upd.originals = { tune_string(L"500") };
    upsert_saved_tweak(mut, upd);
    CHECK(mut.size() == 1 && mut[0].originals[0].text == L"500");
    CHECK(remove_saved_tweak(mut, L"explorer.menu_delay"));
    CHECK(!remove_saved_tweak(mut, L"explorer.menu_delay"));
    CHECK(mut.empty());

    // Restore defaults targets: saved records + non-default rows, reverse order.
    {
        const std::vector<TuneTweak>& cat = tune_catalog();
        CHECK(cat.size() > 2);
        std::vector<bool> at_def(cat.size(), true);
        at_def[0] = false;
        std::vector<TuneSavedTweak> rsaved(1);
        rsaved[0].id = cat.back().id;
        const auto targets = tune_restore_defaults_targets(rsaved, at_def);
        CHECK(targets.size() == 2);
        if (targets.size() == 2) {
            CHECK(targets[0]->id == cat.back().id);
            CHECK(targets[1] == &cat[0]);
        }
        CHECK(tune_restore_defaults_targets({}, at_def).size() == 1);
        CHECK(tune_restore_defaults_targets({}, {}).size() == cat.size());
        CHECK(tune_restore_defaults_targets({}, std::vector<bool>(cat.size(), true)).empty());
    }

    // ----------------------------------------- platform tune apply/revert
    const std::wstring root =
        L"HKCU\\Software\\LightCleanerTests\\Tune" + std::to_wstring(GetCurrentProcessId());
    reg_delete_key_tree(root);
    TuneTweak tw;
    tw.id = L"test.platform";
    TuneOp o1;
    o1.key_path = root;
    o1.value_name = L"Str";
    o1.target = tune_string(L"target");
    o1.default_value = tune_string(L"default");
    TuneOp o2;
    o2.key_path = root;
    o2.value_name = L"Dw";
    o2.target = tune_dword(7);
    o2.default_value = tune_dword(1);
    TuneOp o3;
    o3.key_path = root;
    o3.value_name = L"Fresh";
    o3.target = tune_string(L"created");
    o3.default_value = tune_absent();
    tw.ops = { o1, o2, o3 };

    std::vector<TuneValue> cur;
    tune_read_all(tw, cur);
    CHECK(cur.size() == 3);
    if (cur.size() == 3) {
        CHECK(cur[0].kind == TuneValueKind::Absent);
        CHECK(cur[1].kind == TuneValueKind::Absent);
        CHECK(cur[2].kind == TuneValueKind::Absent);
    }
    CHECK(!tune_tweak_is_applied(tw, cur));
    CHECK(reg_write_string(root, L"Str", L"custom-original"));
    CHECK(reg_write_dword(root, L"Dw", 99));

    std::vector<TuneSavedTweak> tw_saved;
    std::wstring err;
    CHECK_MSG(tune_apply(tw, tw_saved, err), err);
    tune_read_all(tw, cur);
    CHECK(tune_tweak_is_applied(tw, cur));
    CHECK(tw_saved.size() == 1);
    if (tw_saved.size() == 1 && tw_saved[0].originals.size() == 3) {
        CHECK(tw_saved[0].originals[0].kind == TuneValueKind::String &&
              tw_saved[0].originals[0].text == L"custom-original");
        CHECK(tw_saved[0].originals[1].kind == TuneValueKind::Dword &&
              tw_saved[0].originals[1].number == 99);
        CHECK(tw_saved[0].originals[2].kind == TuneValueKind::Absent);
    }
    // Re-applying keeps the first originals.
    CHECK(tune_apply(tw, tw_saved, err));
    CHECK(tw_saved.size() == 1 && tw_saved[0].originals[0].text == L"custom-original");
    // Revert restores the exact pre-existing values.
    CHECK_MSG(tune_revert(tw, tw_saved, err), err);
    CHECK(tw_saved.empty());
    tune_read_all(tw, cur);
    CHECK(cur.size() == 3 && cur[0].text == L"custom-original" && cur[1].number == 99 &&
          cur[2].kind == TuneValueKind::Absent);
    // Without a saved record revert falls back to catalog defaults.
    CHECK(tune_apply(tw, tw_saved, err));
    tw_saved.clear();
    CHECK(tune_revert(tw, tw_saved, err));
    tune_read_all(tw, cur);
    CHECK(cur.size() == 3 && cur[0].text == L"default" && cur[1].number == 1 &&
          cur[2].kind == TuneValueKind::Absent);

    // DEV wall blocks apply/revert.
    lc_set_dev_mode(true);
    err.clear();
    CHECK(!tune_apply(tw, tw_saved, err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!tune_revert(tw, tw_saved, err));
    CHECK(err == L"Disabled in DEV mode.");
    lc_set_dev_mode(false);

    // Machine tweaks require elevation (never writes HKLM in tests).
    if (!is_user_elevated()) {
        TuneTweak hk;
        hk.id = L"test.hklm";
        hk.requires_admin = true;
        TuneOp ho;
        ho.key_path = L"HKLM\\Software\\LightCleanerTests\\NeverWritten";
        ho.value_name = L"X";
        ho.target = tune_dword(1);
        ho.default_value = tune_dword(0);
        hk.ops = { ho };
        err.clear();
        CHECK(!tune_apply(hk, tw_saved, err));
        CHECK(err.find(L"administrator") != std::wstring::npos);
    }
    reg_delete_key_tree(root);

    // Service start-type ops read through the SCM (read-only check).
    {
        TuneOp svc;
        svc.key_path = L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SysMain";
        svc.value_name = L"Start";
        svc.target = tune_dword(4);
        svc.default_value = tune_dword(2);
        svc.service_name = L"SysMain";
        const TuneValue current = tune_read_reg_value(svc);
        CHECK(current.kind == TuneValueKind::Dword);
        CHECK(current.number <= 4);
    }

    // --------------------------------------- Explorer restart policy/state
    {
        const ExplorerRestartPlan prod = explorer_restart_plan(false);
        CHECK(prod.allow_restart && prod.fallback_to_terminate && prod.always_relaunch);
        CHECK(prod.graceful_wait_ms > 0 && prod.force_wait_ms > 0);
        const ExplorerRestartPlan dev = explorer_restart_plan(true);
        CHECK(!dev.allow_restart && !dev.fallback_to_terminate && !dev.always_relaunch);
        CHECK(decide_explorer_close_action(false, false, true) == ExplorerCloseAction::None);
        CHECK(decide_explorer_close_action(true, false, true) == ExplorerCloseAction::Wait);
        CHECK(decide_explorer_close_action(true, true, true) ==
              ExplorerCloseAction::ForceTerminate);
        CHECK(decide_explorer_close_action(true, true, false) == ExplorerCloseAction::None);
    }

    // --------------------------------------- platform shell walls
    lc_set_dev_mode(true);
    err.clear();
    CHECK(!shell_rebuild_caches(err));
    CHECK(err == L"Disabled in DEV mode.");
    err.clear();
    CHECK(!shell_restart_explorer(err));
    CHECK(err == L"Disabled in DEV mode.");
    lc_set_dev_mode(false);
}

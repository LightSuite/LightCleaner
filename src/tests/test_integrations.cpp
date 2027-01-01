#include <map>
#include <string>
#include <vector>

#include "test_util.h"

#include "../core/default_apps.h"
#include "../core/shell_entries.h"
#include "../platform/default_apps.h"
#include "../platform/shell_entries.h"
#include "../platform/util.h"

namespace {

ShellEntry make_entry(const wchar_t* id, const wchar_t* prog, const wchar_t* exe,
                      const wchar_t* name, const wchar_t* scope, ShellEntryKind kind,
                      bool enabled, bool windows = false, bool can_toggle = true)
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
    e.can_toggle = can_toggle;
    if (kind == ShellEntryKind::ContextMenu) {
        e.clsid = L"{11111111-2222-3333-4444-555555555555}";
        e.display_name = name;
    } else {
        e.verb = name;
    }
    return e;
}

} // namespace

void test_integrations()
{
    // ---- pure shell entry helpers -----------------------------------------
    CHECK(shell_canonical_clsid(L" 11111111-2222-3333-4444-555555555555 ") ==
          L"{11111111-2222-3333-4444-555555555555}");
    CHECK(shell_canonical_clsid(L"{abcdef}") == L"{ABCDEF}");
    CHECK(shell_scope_label(L"*") == L"Files (*)");
    CHECK(shell_scope_label(L"Directory") == L"Folder");
    CHECK(shell_scope_label(L"Directory\\Background") == L"Folder background");
    CHECK(shell_scope_label(L".mp3") == L".mp3");
    CHECK(shell_normalize_path(L"C:/Program Files/App/App.exe") ==
          L"c:\\program files\\app\\app.exe");
    CHECK(shell_path_is_windows_builtin(L"C:\\Windows\\System32\\shell32.dll", L"C:\\Windows"));
    CHECK(shell_path_is_windows_builtin(
        L"C:\\Program Files\\WindowsApps\\Foo\\bar.dll", L"C:\\Windows"));
    CHECK(shell_path_is_windows_builtin(L"", L"C:\\Windows"));
    CHECK(!shell_path_is_windows_builtin(L"C:\\Program Files\\AIMP\\AIMP.exe", L"C:\\Windows"));

    std::vector<ShellEntry> entries = {
        make_entry(L"com|*|{A}", L"Dropbox", L"c:\\program files\\dropbox\\dropboxext.dll",
                   L"DropboxExt", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_entry(L"com|Directory|{B}", L"Dropbox", L"c:\\program files\\dropbox\\dropboxext.dll",
                   L"DropboxExt", L"Folder", ShellEntryKind::ContextMenu, false),
        make_entry(L"com|*|{C}", L"NVIDIA", L"c:\\program files\\nvidia\\nvshell.dll",
                   L"NVIDIA Shell Extension", L"Files (*)", ShellEntryKind::ContextMenu, true),
        make_entry(L"verb|*|7-Zip", L"7-Zip", L"c:\\program files\\7-zip\\7zfm.exe", L"7-Zip",
                   L"Files (*)", ShellEntryKind::Verb, true),
        make_entry(L"verb|Directory|open", L"Windows", L"c:\\windows\\explorer.exe", L"Open",
                   L"Folder", ShellEntryKind::Verb, true, true),
        make_entry(L"verb|*|blocked", L"BlockedApp", L"c:\\program files\\blocked\\b.exe",
                   L"Blocked", L"Files (*)", ShellEntryKind::Verb, false, false, false),
    };
    entries.back().system_blocked = true;

    // Search: AND tokens across program/entry/scope/command.
    CHECK(shell_entry_matches_search(entries[0], L"dropbox files"));
    CHECK(shell_entry_matches_search(entries[0], L"dropboxext"));
    CHECK(!shell_entry_matches_search(entries[0], L"dropbox nvidia"));
    CHECK(shell_entry_matches_search(entries[2], L"nvidia shell"));

    // Filter All: third-party groups first (7-Zip, BlockedApp, Dropbox, NVIDIA),
    // Windows group last; entries inside a group sorted by scope then kind.
    ShellFilterResult all = shell_filter_entries(entries, L"", 0);
    CHECK(all.total == 6 && all.enabled == 4 && all.disabled == 2);
    CHECK(all.groups.size() == 5);
    if (all.groups.size() == 5) {
        CHECK(all.groups.back().program_name == L"Windows");
        CHECK(all.groups.back().windows_builtin);
        bool dropbox_found = false;
        for (const ShellProgramGroup& g : all.groups) {
            if (g.program_name == L"Dropbox") {
                dropbox_found = true;
                CHECK(g.total_count == 2 && g.enabled_count == 1);
                CHECK(g.toggle_state() == 2); // mixed
                CHECK(g.entries.size() == 2);
                CHECK(g.entries[0].scope == L"Files (*)"); // Files before Folder
                CHECK(g.entries[1].scope == L"Folder");
            }
        }
        CHECK(dropbox_found);
    }
    // Filter Enabled/Disabled: counts stay global, group entries filtered,
    // master state still computed from all entries of the program.
    ShellFilterResult enabled_only = shell_filter_entries(entries, L"", 1);
    CHECK(enabled_only.enabled == 4 && enabled_only.disabled == 2);
    bool dropbox_on = false;
    for (const ShellProgramGroup& g : enabled_only.groups) {
        if (g.program_name == L"Dropbox") {
            dropbox_on = true;
            CHECK(g.entries.size() == 1 && g.entries[0].enabled);
            CHECK(g.total_count == 2 && g.enabled_count == 1 && g.toggle_state() == 2);
        }
    }
    CHECK(dropbox_on);
    ShellFilterResult disabled_only = shell_filter_entries(entries, L"", 2);
    for (const ShellProgramGroup& g : disabled_only.groups)
        CHECK(!g.entries.empty());
    CHECK(disabled_only.groups.size() == 2); // Dropbox, BlockedApp
    // Search + filter combine.
    ShellFilterResult searched = shell_filter_entries(entries, L"dropbox folder", 0);
    CHECK(searched.groups.size() == 1 && searched.groups[0].entries.size() == 1);
    CHECK(searched.groups[0].entries[0].scope == L"Folder");
    ShellFilterResult none = shell_filter_entries(entries, L"zzz-no-match", 0);
    CHECK(none.groups.empty());

    // Master toggle: mixed -> turn off enabled entries; all off -> turn on;
    // all on -> turn off; system-blocked entries are never targeted.
    for (const ShellProgramGroup& g : all.groups) {
        bool enable = true;
        if (g.program_name == L"Dropbox") {
            const std::vector<std::wstring> ids = shell_program_toggle_ids(g, enable);
            CHECK(!enable && ids.size() == 1 && ids[0] == L"com|*|{A}");
        } else if (g.program_name == L"BlockedApp") {
            const std::vector<std::wstring> ids = shell_program_toggle_ids(g, enable);
            CHECK(ids.empty());
        } else if (g.program_name == L"7-Zip") {
            const std::vector<std::wstring> ids = shell_program_toggle_ids(g, enable);
            CHECK(!enable && ids.size() == 1 && ids[0] == L"verb|*|7-Zip");
        }
    }
    ShellProgramGroup off_group;
    off_group.all_entries = { make_entry(L"a", L"X", L"c:\\x\\x.exe", L"A", L"Files (*)",
                                         ShellEntryKind::Verb, false),
                              make_entry(L"b", L"X", L"c:\\x\\x.exe", L"B", L"Folder",
                                         ShellEntryKind::Verb, false) };
    off_group.total_count = 2;
    off_group.enabled_count = 0;
    bool enable_off = false;
    const std::vector<std::wstring> off_ids = shell_program_toggle_ids(off_group, enable_off);
    CHECK(enable_off && off_ids.size() == 2);

    // Restore all targets disabled togglable entries only.
    const std::vector<std::wstring> restore_ids = shell_restore_all_ids(entries);
    CHECK(restore_ids.size() == 1 && restore_ids[0] == L"com|Directory|{B}");
    CHECK(shell_find_entry(entries, L"verb|*|7-Zip") != nullptr);
    CHECK(shell_find_entry(entries, L"nope") == nullptr);

    // ---- pure default apps helpers ----------------------------------------
    CHECK(default_app_assocs().size() == 36);
    CHECK(category_assocs(AppCategory::Browser).size() == 4);
    CHECK(category_assocs(AppCategory::Music).size() == 8);
    CHECK(category_assocs(AppCategory::Video).size() == 7);
    CHECK(category_assocs(AppCategory::Images).size() == 6);
    CHECK(category_assocs(AppCategory::Pdf).size() == 1);
    CHECK(category_assocs(AppCategory::Archives).size() == 5);
    CHECK(category_assocs(AppCategory::Text).size() == 5);
    CHECK(std::wstring(default_app_category_name(AppCategory::Browser)) == L"Browser");
    CHECK(std::wstring(default_app_category_name(AppCategory::Pdf)) == L"PDF");
    bool is_url = false;
    const AssocDef* http_def = find_default_app_assoc(L"http", &is_url);
    CHECK(http_def != nullptr && is_url && http_def->category == AppCategory::Browser);
    const AssocDef* mp3_def = find_default_app_assoc(L".MP3", &is_url);
    CHECK(mp3_def != nullptr && !is_url && mp3_def->category == AppCategory::Music);
    CHECK(normalize_assoc_key(L"MP3", false) == L".mp3");
    CHECK(normalize_assoc_key(L"HTTP", true) == L"http");

    DefaultAppCandidate aimp;
    aimp.app_id = L"c:\\program files\\aimp\\aimp.exe";
    aimp.name = L"AIMP";
    aimp.exe_path = L"C:\\Program Files\\AIMP\\AIMP.exe";
    aimp.progid = L"AIMP.mp3";
    aimp.assoc_progids[L".mp3"] = L"AIMP.mp3";
    aimp.assoc_progids[L".flac"] = L"AIMP.flac";
    DefaultAppCandidate edge;
    edge.app_id = L"c:\\program files\\edge\\msedge.exe";
    edge.name = L"Microsoft Edge";
    edge.progid = L"MSEdgeHTM";
    for (const wchar_t* a : { L"http", L"https", L".html", L".htm" })
        edge.assoc_progids[a] = L"MSEdgeHTM";
    DefaultAppCandidate vlc;
    vlc.app_id = L"c:\\program files\\vlc\\vlc.exe";
    vlc.name = L"VLC";
    vlc.progid = L"VLC.mp4";
    vlc.assoc_progids[L".mp4"] = L"VLC.mp4";
    std::vector<DefaultAppCandidate> apps = { aimp, edge, vlc };

    CHECK(candidate_category_coverage(aimp, AppCategory::Music) == 2);
    CHECK(candidate_category_coverage(aimp, AppCategory::Video) == 0);
    CHECK(candidate_category_coverage(edge, AppCategory::Browser) == 4);

    // Candidates: >=1 mapped assoc, sorted coverage desc, current first,
    // unknown current app included as synthetic candidate.
    const std::vector<DefaultAppCandidate> music = select_category_candidates(
        apps, AppCategory::Music, L"AIMP.mp3", L"AIMP", L"C:\\Program Files\\AIMP\\AIMP.exe");
    CHECK(music.size() == 1 && music[0].name == L"AIMP");
    const std::vector<DefaultAppCandidate> browser = select_category_candidates(
        apps, AppCategory::Browser, L"ChromeHTML", L"Google Chrome",
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe");
    CHECK(browser.size() == 2);
    if (browser.size() == 2) {
        CHECK(browser[0].name == L"Google Chrome" && browser[0].progid == L"ChromeHTML");
        CHECK(browser[1].name == L"Microsoft Edge");
    }
    const std::vector<DefaultAppCandidate> music_nocurrent =
        select_category_candidates(apps, AppCategory::Music, L"", L"", L"");
    CHECK(music_nocurrent.size() == 1 && music_nocurrent[0].name == L"AIMP");
    const std::vector<DefaultAppCandidate> video_cur = select_category_candidates(
        apps, AppCategory::Video, L"VLC.mp4", L"VLC", L"C:\\Program Files\\VLC\\vlc.exe");
    CHECK(video_cur.size() == 1 && video_cur[0].name == L"VLC");

    // Apply plan: declared ProgID per assoc; generic fallback for undeclared
    // assocs; skipped when neither exists.
    const AssocApplyPlan plan = plan_category_apply(aimp, AppCategory::Music);
    CHECK(plan.assocs.size() == 8 && plan.progids.size() == 8 && plan.skipped.empty());
    if (plan.assocs.size() == 8) {
        CHECK(plan.assocs[0] == L".mp3" && plan.progids[0] == L"AIMP.mp3");
        CHECK(plan.assocs[1] == L".flac" && plan.progids[1] == L"AIMP.flac");
        CHECK(plan.assocs[2] == L".wav" && plan.progids[2] == L"AIMP.mp3"); // fallback
    }
    const AssocApplyPlan browser_plan = plan_category_apply(edge, AppCategory::Browser);
    CHECK(browser_plan.assocs.size() == 4 && browser_plan.is_url.size() == 4);
    if (browser_plan.assocs.size() == 4) {
        CHECK(browser_plan.assocs[0] == L"http" && browser_plan.is_url[0]);
        CHECK(browser_plan.assocs[2] == L".html" && !browser_plan.is_url[2]);
        CHECK(browser_plan.progids[0] == L"MSEdgeHTM");
    }
    DefaultAppCandidate no_progid;
    no_progid.name = L"NoProg";
    const AssocApplyPlan empty_plan = plan_category_apply(no_progid, AppCategory::Pdf);
    CHECK(empty_plan.assocs.empty() && empty_plan.skipped.size() == 1);

    // Current-default summary: single, mixed, not set.
    std::map<std::wstring, std::wstring> names = {
        { L"aimp.mp3", L"AIMP" }, { L"aimp.flac", L"AIMP" }, { L"vlc.mp4", L"VLC" },
    };
    bool mixed = true;
    int distinct = -1;
    CHECK(summarize_current_default({ L"AIMP.mp3", L"AIMP.flac" }, names, mixed, distinct) ==
          L"AIMP");
    CHECK(!mixed && distinct == 1);
    CHECK(summarize_current_default({ L"AIMP.mp3", L"VLC.mp4" }, names, mixed, distinct) ==
          L"Mixed (2 apps)");
    CHECK(mixed && distinct == 2);
    CHECK(summarize_current_default({ L"", L"" }, names, mixed, distinct) == L"Not set");
    CHECK(!mixed && distinct == 0);
    CHECK(summarize_current_default({ L"Unknown.Prog" }, names, mixed, distinct) ==
          L"Unknown.Prog");
    CHECK(!mixed && distinct == 1);

    // Read-only effective-ProgID priority: UserChoiceLatest > UserChoice >
    // HKCU Classes > HKCR; all empty stays empty.
    CHECK(resolve_effective_progid(L"Latest.Prog", L"UC.Prog", L"HKCU.Prog", L"HKCR.Prog") ==
          L"Latest.Prog");
    CHECK(resolve_effective_progid(L"", L"UC.Prog", L"HKCU.Prog", L"HKCR.Prog") == L"UC.Prog");
    CHECK(resolve_effective_progid(L"", L"", L"HKCU.Prog", L"HKCR.Prog") == L"HKCU.Prog");
    CHECK(resolve_effective_progid(L"", L"", L"", L"HKCR.Prog") == L"HKCR.Prog");
    CHECK(resolve_effective_progid(L"", L"", L"", L"").empty());

    // Settings URI selection/encoding: generic page without a registered app
    // name; documented registeredAppUser filter with percent-encoded value.
    CHECK(encode_uri_component(L"MSEdge") == L"MSEdge");
    CHECK(encode_uri_component(L"Az09-_.~") == L"Az09-_.~");
    CHECK(encode_uri_component(L"My App&Co/+") == L"My%20App%26Co%2F%2B");
    CHECK(encode_uri_component(L"Caf\u00E9") == L"Caf%C3%A9");
    CHECK(default_apps_settings_uri(L"") == L"ms-settings:defaultapps");
    CHECK(default_apps_settings_uri(L"   ") == L"ms-settings:defaultapps");
    CHECK(default_apps_settings_uri(L"MSEdge") ==
          L"ms-settings:defaultapps?registeredAppUser=MSEdge");
    CHECK(default_apps_settings_uri(L" My App ") ==
          L"ms-settings:defaultapps?registeredAppUser=My%20App");

    // Settings plan: per-app filter when registered, generic fallback for
    // candidates without a RegisteredApplications name (e.g. OpenWithProgids).
    DefaultAppCandidate edge_reg = edge;
    edge_reg.registered_name = L"MSEdge";
    const DefaultSettingsPlan reg_plan = plan_default_app_settings(edge_reg, AppCategory::Browser);
    CHECK(reg_plan.registered_name == L"MSEdge");
    CHECK(reg_plan.uri == L"ms-settings:defaultapps?registeredAppUser=MSEdge");
    CHECK(reg_plan.assocs.size() == 4);
    const DefaultSettingsPlan gen_plan = plan_default_app_settings(aimp, AppCategory::Music);
    CHECK(gen_plan.registered_name.empty());
    CHECK(gen_plan.uri == L"ms-settings:defaultapps");
    CHECK(gen_plan.assocs.size() == 8);
    DefaultAppCandidate no_progid2;
    no_progid2.name = L"NoProg";
    CHECK(plan_default_app_settings(no_progid2, AppCategory::Pdf).assocs.empty());

    // DEV walls: every mutation/fallback is rejected before touching the
    // registry or launching Settings; enumeration helpers stay pure.
    {
        lc_set_dev_mode(true);
        std::wstring err;
        ShellEntry dummy;
        dummy.id = L"verb|*|open";
        dummy.kind = ShellEntryKind::Verb;
        dummy.class_key = L"*";
        dummy.verb = L"open";
        dummy.entry_name = L"Open";
        dummy.can_toggle = true;
        CHECK(!shell_entries_set_enabled({ dummy }, false, err));
        CHECK(err.find(L"DEV") != std::wstring::npos);
        DefaultAppCandidate app;
        app.name = L"TestApp";
        app.progid = L"TestApp.Prog";
        const CategoryApplyResult res =
            open_default_app_category_settings(AppCategory::Pdf, app);
        CHECK(!res.ok && res.error.find(L"DEV") != std::wstring::npos);
        int restored = -1;
        std::wstring rerr;
        CHECK(!shell_entries_restore_on_uninstall(restored, rerr));
        CHECK(rerr.find(L"DEV") != std::wstring::npos);
        std::wstring oerr;
        CHECK(!open_default_apps_settings(oerr));
        CHECK(oerr.find(L"DEV") != std::wstring::npos);
        lc_set_dev_mode(false);
    }
}

#include <algorithm>
#include <string>
#include <vector>

#include "core/levels.h"
#include "test_util.h"

namespace {

Rule make_rule(const std::wstring& id, RuleSource source, RiskClass risk, bool detected = true)
{
    Rule r;
    r.id = id;
    r.section = id;
    r.display_name = id;
    r.source = source;
    r.risk = risk;
    r.detected = detected;
    return r;
}

} // namespace

void test_levels()
{
    std::vector<Rule> rules;
    rules.push_back(make_rule(L"builtin:spotify.cache", RuleSource::Builtin, RiskClass::Safe));
    rules.push_back(make_rule(L"builtin:spotify.history", RuleSource::Builtin, RiskClass::Privacy));
    rules.push_back(make_rule(L"builtin:spotify.session", RuleSource::Builtin, RiskClass::Session));
    rules.push_back(make_rule(L"winapp2:Spotify Extra *", RuleSource::Winapp2, RiskClass::Privacy));
    rules.push_back(make_rule(L"winapp2:Spotify Not Detected *", RuleSource::Winapp2, RiskClass::Safe, false));
    rules.push_back(make_rule(L"winapp3:Spotify Aggressive *", RuleSource::Winapp3, RiskClass::Aggressive));
    rules[0].section = L"Spotify Cache *";
    rules[0].display_name = L"Spotify Cache";
    rules[1].section = L"Spotify History *";
    rules[1].display_name = L"Spotify History";
    rules[2].section = L"Spotify Sessions *";
    rules[2].display_name = L"Spotify Sessions";
    rules[3].section = L"Spotify Extra *";
    rules[3].display_name = L"Spotify Extra";

    apply_app_groups(rules);
    CHECK(rules[0].app_key == L"spotify");
    CHECK(rules[3].app_key == L"spotify");

    std::vector<AppGroup> groups = build_app_groups(rules, true, false);
    CHECK(groups.size() == 1);
    if (groups.size() != 1)
        return;
    const AppGroup& spotify = groups[0];
    CHECK(spotify.key == L"spotify");
    CHECK(spotify.featured);
    CHECK(spotify.rule_indices.size() == 4); // 3 builtin + 1 detected winapp2; aggressive/undetected excluded

    std::vector<std::wstring> enabled;
    auto apply = [&](CleanLevel level) {
        LevelChange change = level_selection_for_group(spotify, rules, level);
        for (const auto& id : change.enable_ids) {
            if (std::find(enabled.begin(), enabled.end(), id) == enabled.end())
                enabled.push_back(id);
        }
        for (const auto& id : change.disable_ids) {
            enabled.erase(std::remove(enabled.begin(), enabled.end(), id), enabled.end());
        }
        return change;
    };

    apply(CleanLevel::Off);
    CHECK(enabled.empty());
    CHECK(derive_group_level(spotify, rules, enabled) == 0);

    LevelChange minimal = apply(CleanLevel::Minimal);
    CHECK(!minimal.includes_session);
    CHECK(enabled.size() == 1);
    CHECK(derive_group_level(spotify, rules, enabled) == 1);

    LevelChange standard = apply(CleanLevel::Standard);
    CHECK(!standard.includes_session);
    CHECK(enabled.size() == 3); // safe + 2 privacy
    CHECK(derive_group_level(spotify, rules, enabled) == 2);

    LevelChange full = apply(CleanLevel::Full);
    CHECK(full.includes_session);
    CHECK(full.session_rule_count == 1);
    CHECK(enabled.size() == 4);
    CHECK(derive_group_level(spotify, rules, enabled) == 3);

    // Custom subset: drop one privacy rule -> not a full level.
    enabled.erase(std::remove(enabled.begin(), enabled.end(), L"winapp2:Spotify Extra *"), enabled.end());
    CHECK(derive_group_level(spotify, rules, enabled) == -1);

    // Disabling everything again returns Off.
    apply(CleanLevel::Off);
    CHECK(enabled.empty());
    CHECK(derive_group_level(spotify, rules, enabled) == 0);

    // Unknown app (no builtin) is hidden from standard groups.
    std::vector<Rule> extra;
    extra.push_back(make_rule(L"winapp2:SomeTool Cleaner *", RuleSource::Winapp2, RiskClass::Privacy));
    extra[0].section = L"SomeTool Cleaner *";
    extra[0].display_name = L"SomeTool Cleaner";
    extra[0].category = L"Applications";
    extra[0].group = L"Applications";
    apply_app_groups(extra);
    CHECK(!extra[0].app_key.empty());
    CHECK(build_app_groups(extra, true, false).empty());
    CHECK(build_app_groups(extra, true, true).size() == 1);
}

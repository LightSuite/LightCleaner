#include "session_guard.h"

#include "env_expand.h"

#include <unordered_map>
#include <unordered_set>

namespace {

std::wstring rule_display_name(const Rule& rule)
{
    if (!rule.display_name.empty())
        return rule.display_name;
    if (!rule.section.empty())
        return rule.section;
    return rule.id;
}

bool schedule_allowed(const Rule& rule)
{
    if (rule.source == RuleSource::Winapp3)
        return false;
    return rule.risk == RiskClass::Safe || rule.risk == RiskClass::Privacy;
}

} // namespace

bool rule_initially_checked(const Rule& rule)
{
    return rule.default_on && rule.source == RuleSource::Builtin && rule.risk == RiskClass::Safe;
}

bool rule_blocked_by_guard(const Rule& rule, bool session_guard_on)
{
    return session_guard_on && rule.risk == RiskClass::Session;
}

std::vector<std::wstring> apply_session_guard_defaults(std::vector<Rule>& rules, bool session_guard_on)
{
    std::vector<std::wstring> cleared;
    for (Rule& rule : rules) {
        if (!rule.default_on)
            continue;
        bool keep = rule_initially_checked(rule) && !rule_blocked_by_guard(rule, session_guard_on);
        if (!keep) {
            rule.default_on = false;
            cleared.push_back(rule.id);
        }
    }
    return cleared;
}

std::wstring session_guard_warning_text(const Rule& rule)
{
    std::wstring name = rule_display_name(rule);
    return L"This rule can sign you out of websites or apps and delete saved logins (" + name +
           L"). Check it only if you accept that.";
}

std::vector<std::wstring> validate_unattended_rule_set(const std::vector<Rule>& rules,
                                                       const std::vector<std::wstring>& chosen_ids)
{
    std::unordered_map<std::wstring, const Rule*> by_id;
    for (const Rule& rule : rules)
        by_id[rule.id] = &rule;

    std::vector<std::wstring> violations;
    std::unordered_set<std::wstring> seen_ids;
    for (const std::wstring& id : chosen_ids) {
        if (!seen_ids.insert(id).second)
            continue;
        auto it = by_id.find(id);
        if (it == by_id.end()) {
            violations.push_back(id + L": unknown rule");
            continue;
        }
        const Rule& rule = *it->second;
        std::wstring name = rule_display_name(rule);
        if (rule.risk == RiskClass::Session) {
            violations.push_back(name + L": can sign you out (blocked in schedules)");
        } else if (rule.risk == RiskClass::Aggressive) {
            violations.push_back(name + L": aggressive rules are not allowed in schedules");
        } else if (rule.source == RuleSource::Winapp3) {
            violations.push_back(name + L": Winapp3 rules are not allowed in schedules");
        } else if (rule.risk != RiskClass::Safe && rule.risk != RiskClass::Privacy) {
            violations.push_back(name + L": rule risk class is not allowed in schedules");
        }
    }
    return violations;
}

std::vector<std::wstring> filter_schedule_rule_ids(const std::vector<Rule>& rules,
                                                   const std::vector<std::wstring>& chosen_ids)
{
    std::unordered_map<std::wstring, const Rule*> by_id;
    for (const Rule& rule : rules)
        by_id[rule.id] = &rule;

    std::vector<std::wstring> kept;
    std::unordered_set<std::wstring> seen;
    for (const std::wstring& id : chosen_ids) {
        if (!seen.insert(id).second)
            continue;
        auto it = by_id.find(id);
        if (it == by_id.end())
            continue;
        if (!schedule_allowed(*it->second))
            continue;
        kept.push_back(id);
    }
    return kept;
}

#include "rule_classifier.h"

#include "env_expand.h"

#include <vector>

namespace {

bool contains_text(const std::wstring& hay, const wchar_t* needle)
{
    return hay.find(needle) != std::wstring::npos;
}

std::vector<std::wstring> split_keep_empty_local(const std::wstring& s, wchar_t sep)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(sep, start);
        if (pos == std::wstring::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::wstring build_rule_expression(const Rule& rule)
{
    std::wstring expr;
    auto add_line = [&](const std::wstring& line) {
        if (!expr.empty())
            expr.push_back(L'\n');
        expr += line;
    };
    for (const FileKey& fk : rule.file_keys) {
        std::wstring line = to_lower_ascii(canonicalize_path(expand_env_vars(fk.dir)));
        line.push_back(L'|');
        for (size_t i = 0; i < fk.patterns.size(); ++i) {
            if (i > 0)
                line.push_back(L';');
            line += to_lower_ascii(fk.patterns[i]);
        }
        if (fk.recurse)
            line += L"|recurse";
        if (fk.remove_self)
            line += L"|removeself";
        add_line(line);
    }
    for (const RegKey& rk : rule.reg_keys) {
        std::wstring line = L"reg:" + to_lower_ascii(rk.path);
        if (rk.value_only) {
            line.push_back(L'|');
            line += to_lower_ascii(rk.value);
        }
        add_line(line);
    }
    add_line(L"section:" + to_lower_ascii(rule.section));
    add_line(L"name:" + to_lower_ascii(rule_label_text(rule)));
    if (!rule.warning.empty())
        add_line(L"warning:" + to_lower_ascii(rule.warning));
    return expr;
}

const wchar_t* const kSessionTokens[] = {
    L"cookies",
    L"cookie",
    L"login data",
    L"logins.json",
    L"local state",
    L"web data",
    L"local storage",
    L"session storage",
    L"indexeddb",
    L"leveldb",
    L"key3.db",
    L"key4.db",
    L"signons.sqlite",
    L"cookies.sqlite",
    L"sessionstore",
    L"sign-in",
    L"sign in",
    L"saved password",
    L"saved login",
    L"\\spotify\\users",
    L"\\steam\\userdata",
    L"\\steam\\config",
    L"\\steam\\registry.vdf",
    L"\\discord\\local storage",
    L"\\discord\\indexeddb",
    L"\\telegram desktop\\tdata",
    L"\\whatsapp\\session",
    L"\\whatsapp\\databases",
    L"\\onedrive\\settings",
    L"\\epicgameslauncher\\saved\\webcache",
    L"\\microsoft\\credentials",
    L"\\microsoft\\protect",
    L"\\microsoft\\vault",
    L"token",
    L"\\storage\\default",
};

const wchar_t* const kSessionContexts[] = {
    L"user data",
    L"profiles",
    L"mozilla",
    L"firefox",
    L"chrome",
    L"edge",
    L"brave",
    L"opera",
    L"vivaldi",
    L"browser",
};

const wchar_t* const kPrivacyTokens[] = {
    L"history",
    L"recent",
    L"jumplist",
    L"jump list",
    L"top sites",
    L"visited links",
    L"formhistory",
    L"form data",
    L"autofill",
    L"download history",
    L"downloadmetadata",
    L"places.sqlite",
    L"favicons",
    L"mru",
    L"recentdocs",
    L"runmru",
    L"typedpaths",
    L"network action predictor",
    L"shortcuts",
};

bool contains_preferences_token(const std::wstring& lower_expr)
{
    const std::wstring token = L"preferences";
    size_t pos = 0;
    while ((pos = lower_expr.find(token, pos)) != std::wstring::npos) {
        wchar_t before = pos == 0 ? L'\0' : lower_expr[pos - 1];
        size_t end = pos + token.size();
        wchar_t after = end >= lower_expr.size() ? L'\0' : lower_expr[end];
        bool left_ok = pos == 0 || before == L'\\' || before == L'|' || before == L';' ||
                       before == L'\n' || before == L' ' || before == L'/';
        bool right_ok = end >= lower_expr.size() || after == L'\\' || after == L'|' ||
                        after == L';' || after == L'\n' || after == L'*' || after == L'.' ||
                        after == L' ';
        if (left_ok && right_ok)
            return true;
        pos = end;
    }
    return false;
}

const std::vector<std::wstring>& user_content_roots()
{
    static const std::vector<std::wstring> roots = [] {
        std::vector<std::wstring> out;
        std::wstring profile = canonicalize_path(expand_env_vars(L"%USERPROFILE%"));
        if (profile.empty() || profile.find(L'%') != std::wstring::npos)
            return out;
        std::wstring base = to_lower_ascii(profile);
        const wchar_t* names[] = { L"Desktop", L"Documents", L"Downloads",
                                   L"Pictures", L"Music", L"Videos" };
        for (const wchar_t* name : names) {
            std::wstring root = canonicalize_path(path_join(base, name));
            if (!root.empty())
                out.push_back(to_lower_ascii(root));
        }
        return out;
    }();
    return roots;
}

bool line_targets_user_content(const std::wstring& lower_line,
                               const std::vector<std::wstring>& roots)
{
    if (roots.empty())
        return false;
    if (lower_line.rfind(L"section:", 0) == 0 || lower_line.rfind(L"name:", 0) == 0 ||
        lower_line.rfind(L"warning:", 0) == 0 || lower_line.rfind(L"reg:", 0) == 0)
        return false;
    size_t bar = lower_line.find(L'|');
    std::wstring dir_part = bar == std::wstring::npos ? lower_line : lower_line.substr(0, bar);
    if (dir_part.empty())
        return false;
    std::wstring dir = to_lower_ascii(canonicalize_path(expand_env_vars(dir_part)));
    if (dir.empty())
        return false;
    bool in_content = false;
    for (const std::wstring& root : roots) {
        if (path_is_within(dir, root)) {
            in_content = true;
            break;
        }
    }
    if (!in_content || bar == std::wstring::npos)
        return false;

    std::wstring rest = lower_line.substr(bar + 1);
    std::vector<std::wstring> parts = split_keep_empty_local(rest, L'|');
    bool pattern_all = false;
    if (!parts.empty()) {
        const std::wstring& pats = parts[0];
        size_t start = 0;
        while (start <= pats.size()) {
            size_t pos = pats.find(L';', start);
            if (pos == std::wstring::npos)
                pos = pats.size();
            std::wstring pat = trim_ws(pats.substr(start, pos - start));
            if (pat == L"*")
                pattern_all = true;
            if (pos == pats.size())
                break;
            start = pos + 1;
        }
    }
    bool flags_all = false;
    for (size_t i = 1; i < parts.size(); ++i) {
        std::wstring flag = trim_ws(parts[i]);
        if (flag == L"recurse" || flag == L"removeself")
            flags_all = true;
    }
    return pattern_all || flags_all;
}

bool expression_triggers_user_content(const std::wstring& lower_expr)
{
    const std::vector<std::wstring>& roots = user_content_roots();
    if (roots.empty())
        return false;
    size_t start = 0;
    while (start <= lower_expr.size()) {
        size_t nl = lower_expr.find(L'\n', start);
        if (nl == std::wstring::npos)
            nl = lower_expr.size();
        std::wstring line = lower_expr.substr(start, nl - start);
        if (!line.empty() && line_targets_user_content(line, roots))
            return true;
        if (nl == lower_expr.size())
            break;
        start = nl + 1;
    }
    return false;
}

} // namespace

bool session_fingerprint_match(const std::wstring& path_expression)
{
    std::wstring expr = to_lower_ascii(path_expression);
    if (expr.empty())
        return false;
    for (const wchar_t* token : kSessionTokens) {
        if (contains_text(expr, token))
            return true;
    }
    if (contains_text(expr, L"sessions")) {
        for (const wchar_t* ctx : kSessionContexts) {
            if (contains_text(expr, ctx))
                return true;
        }
    }
    return false;
}

bool privacy_fingerprint_match(const std::wstring& path_expression)
{
    std::wstring expr = to_lower_ascii(path_expression);
    if (expr.empty())
        return false;
    for (const wchar_t* token : kPrivacyTokens) {
        if (contains_text(expr, token))
            return true;
    }
    return false;
}

bool aggressive_fingerprint_match(const std::wstring& path_expression)
{
    std::wstring expr = to_lower_ascii(path_expression);
    if (expr.empty())
        return false;
    if (contains_text(expr, L"$recycle.bin"))
        return true;
    if (contains_preferences_token(expr))
        return true;
    static const wchar_t* const kShellStateTokens[] = {
        L"\\classes\\mime\\database",
        L"\\currentversion\\explorer\\fileexts",
        L"\\currentversion\\explorer\\taskband",
        L"\\currentversion\\explorer\\streams",
        L"\\currentversion\\explorer\\startpage",
        L"\\currentversion\\explorer\\comdlg32",
        L"\\currentversion\\ufh",
        L"\\currentversion\\shell extensions\\cached",
        L"\\microsoft\\windows\\shell\\bags",
        L"\\microsoft\\windows\\shell\\bagmru",
        L"\\microsoft\\windows\\shellnoroam\\bags",
        L"\\microsoft\\windows\\shellnoroam\\bagmru",
        L"\\microsoftwindows.client.cbs_cw5n1h2txyewy\\localstate\\ebwebview",
        L"\\microsoftwindows.client.cbs_cw5n1h2txyewy\\appdata",
        L"\\shellexperiencehost_cw5n1h2txyewy\\localcache",
        // Browser bookmark icons/backups are user-facing data, not caches;
        // never part of Standard levels — for any browser/engine (Chromium,
        // Gecko, WebView, Sleipnir, Dooble, etc.).
        L"favicon",
        L"bookmark",
    };
    for (const wchar_t* token : kShellStateTokens) {
        if (contains_text(expr, token))
            return true;
    }
    return expression_triggers_user_content(expr);
}

namespace {

// External entries whose section/display name is explicitly about rebuildable
// data (caches, temp, logs, crash reports, telemetry, diagnostics) are Safe as
// long as no session/privacy/aggressive fingerprint matched their targets and
// they carry no Warning=. This makes Winapp2 "Caches"/"Logs"/"Telemetry"
// entries part of level 1 Minimal and lets them be deleted permanently (fast,
// frees disk immediately) instead of being sent to the Recycle Bin.
bool rule_looks_rebuildable(const Rule& rule)
{
    if (rule.has_warning || !rule.warning.empty())
        return false;
    std::wstring name = to_lower_ascii(rule.section + L" " + rule_label_text(rule));
    static const wchar_t* const kRebuildablePhrases[] = {
        L"cache",        L"temporary",        L"temp files",    L"temp folder",
        L"logs",         L"log files",        L"log file",      L"crash reports",
        L"crash dumps",  L"crashpad",         L"dumps",         L"thumbnails",
        L"telemetry",    L"diagnostics",      L"error reporting", L"shader cache",
        L"icon cache",   L"thumbnail cache"};
    for (const wchar_t* phrase : kRebuildablePhrases) {
        if (contains_text(name, phrase))
            return true;
    }
    return false;
}

} // namespace

RiskClass classify_rule_risk(const Rule& rule)
{
    if (rule.explicit_risk)
        return rule.risk;
    if (rule.source == RuleSource::Winapp3)
        return RiskClass::Aggressive;

    std::wstring expr = build_rule_expression(rule);
    if (session_fingerprint_match(expr))
        return RiskClass::Session;
    if (aggressive_fingerprint_match(expr))
        return RiskClass::Aggressive;
    if (privacy_fingerprint_match(expr))
        return RiskClass::Privacy;

    if (rule.source == RuleSource::Builtin) {
        if (rule.has_warning || !rule.warning.empty())
            return RiskClass::Privacy;
        return RiskClass::Safe;
    }
    if (rule_looks_rebuildable(rule))
        return RiskClass::Safe;
    return RiskClass::Privacy;
}

void classify_all_rules(std::vector<Rule>& rules)
{
    for (Rule& rule : rules) {
        if (!rule.explicit_risk)
            rule.risk = classify_rule_risk(rule);
    }
}

std::vector<std::wstring> rule_risk_signals(const Rule& rule)
{
    std::wstring expr = to_lower_ascii(build_rule_expression(rule));
    std::vector<std::wstring> signals;
    auto push_unique = [&](const std::wstring& item) {
        for (const std::wstring& existing : signals) {
            if (existing == item)
                return;
        }
        signals.push_back(item);
    };

    for (const wchar_t* token : kSessionTokens) {
        if (contains_text(expr, token))
            push_unique(std::wstring(L"session: ") + token);
    }
    if (contains_text(expr, L"sessions")) {
        for (const wchar_t* ctx : kSessionContexts) {
            if (contains_text(expr, ctx)) {
                push_unique(L"session: sessions (browser profile)");
                break;
            }
        }
    }
    for (const wchar_t* token : kPrivacyTokens) {
        if (contains_text(expr, token))
            push_unique(std::wstring(L"privacy: ") + token);
    }
    if (contains_text(expr, L"$recycle.bin"))
        push_unique(L"aggressive: recycle bin");
    if (contains_preferences_token(expr))
        push_unique(L"aggressive: preferences");
    if (expression_triggers_user_content(expr))
        push_unique(L"aggressive: user content folder");
    return signals;
}

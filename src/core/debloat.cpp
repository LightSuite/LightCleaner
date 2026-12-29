#include "debloat.h"

#include <algorithm>
#include <cwchar>

namespace {

DebloatOp R(const wchar_t* key, const wchar_t* value, const TuneValue& target,
            const TuneValue& def)
{
    DebloatOp op;
    op.kind = DebloatOpKind::Registry;
    op.tune.key_path = key;
    op.tune.value_name = value;
    op.tune.target = target;
    op.tune.default_value = def;
    return op;
}

DebloatOp S(const wchar_t* service, unsigned long target, unsigned long def)
{
    DebloatOp op;
    op.kind = DebloatOpKind::ServiceStart;
    op.tune.key_path = std::wstring(L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\") + service;
    op.tune.value_name = L"Start";
    op.tune.service_name = service;
    op.tune.target = tune_dword(target);
    op.tune.default_value = tune_dword(def);
    return op;
}

DebloatOp T(const wchar_t* path)
{
    DebloatOp op;
    op.kind = DebloatOpKind::ScheduledTask;
    op.task_path = path;
    return op;
}

DebloatOp AP(const wchar_t* package, const wchar_t* store)
{
    DebloatOp op;
    op.kind = DebloatOpKind::AppxPackage;
    op.package_name = package;
    op.store_id = store;
    return op;
}

DebloatOp CMD(const wchar_t* id)
{
    DebloatOp op;
    op.kind = DebloatOpKind::Command;
    op.command_id = id;
    return op;
}

const wchar_t* const kCDM = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager";
const wchar_t* const kCDP = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\CDP";
const wchar_t* const kExp = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer";
const wchar_t* const kExpAdv = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
const wchar_t* const kPolUserExplorer = L"HKCU\\Software\\Policies\\Microsoft\\Windows\\Explorer";
const wchar_t* const kSearch = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Search";
const wchar_t* const kSearchSet = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings";
const wchar_t* const kStart = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Start";
const wchar_t* const kWinai = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI";
const wchar_t* const kWcloud = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\CloudContent";
const wchar_t* const kWdo = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization";
const wchar_t* const kWone = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive";
const wchar_t* const kKfm = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\OneDrive";
const wchar_t* const kWsearchPolicy = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search";
const wchar_t* const kWerPolicy = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Error Reporting";
const wchar_t* const kLocPolicy = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\LocationAndSensors";
const wchar_t* const kConsentLoc =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\location";
const wchar_t* const kRemoteAssist = L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Remote Assistance";
const wchar_t* const kSystemPolicy = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\System";
const wchar_t* const kPaintPolicy = L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Paint";

std::wstring escape_deb(const std::wstring& text)
{
    std::wstring out;
    for (wchar_t ch : text) {
        if (ch == L'%')
            out += L"%25";
        else if (ch == L'|')
            out += L"%7C";
        else if (ch == L'\n')
            out += L"%0A";
        else if (ch == L'\r')
            out += L"%0D";
        else
            out.push_back(ch);
    }
    return out;
}

std::wstring unescape_deb(const std::wstring& text)
{
    std::wstring out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'%' && i + 2 < text.size()) {
            const wchar_t a = text[i + 1], b = text[i + 2];
            if (a == L'2' && b == L'5') {
                out.push_back(L'%');
                i += 2;
                continue;
            }
            if (a == L'7' && (b == L'C' || b == L'c')) {
                out.push_back(L'|');
                i += 2;
                continue;
            }
            if (a == L'0' && (b == L'A' || b == L'a')) {
                out.push_back(L'\n');
                i += 2;
                continue;
            }
            if (a == L'0' && (b == L'D' || b == L'd')) {
                out.push_back(L'\r');
                i += 2;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

std::vector<std::wstring> split_pipes_deb(const std::wstring& text)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    for (;;) {
        const size_t pos = text.find(L'|', start);
        if (pos == std::wstring::npos) {
            out.push_back(text.substr(start));
            return out;
        }
        out.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
}

std::vector<DebloatTweak> build_catalog();

} // namespace

const std::vector<DebloatTweak>& debloat_catalog()
{
    static const std::vector<DebloatTweak> kCatalog = build_catalog();
    return kCatalog;
}

const DebloatTweak* find_debloat(const std::wstring& id)
{
    for (const DebloatTweak& t : debloat_catalog())
        if (t.id == id)
            return &t;
    return nullptr;
}

std::wstring debloat_category_label(DebloatCategory category)
{
    switch (category) {
    case DebloatCategory::Ads: return L"ADS & SUGGESTIONS";
    case DebloatCategory::Telemetry: return L"TELEMETRY & DIAGNOSTICS";
    case DebloatCategory::Ai: return L"COPILOT, RECALL & AI";
    case DebloatCategory::Search: return L"SEARCH & WEB";
    case DebloatCategory::Shell: return L"START, TASKBAR & WIDGETS";
    case DebloatCategory::Cloud: return L"FILE EXPLORER & CLOUD";
    case DebloatCategory::Privacy: return L"PRIVACY & DEVICE ACCESS";
    case DebloatCategory::Apps: return L"PREINSTALLED APPS";
    case DebloatCategory::Tasks: return L"SCHEDULED TASKS";
    case DebloatCategory::Services: return L"BACKGROUND SERVICES";
    }
    return L"DEBLOAT";
}

std::wstring debloat_op_identity(const DebloatOp& op)
{
    switch (op.kind) {
    case DebloatOpKind::Registry: return L"r|" + op.tune.key_path + L"|" + op.tune.value_name;
    case DebloatOpKind::ServiceStart: return L"s|" + op.tune.service_name;
    case DebloatOpKind::ScheduledTask: return L"t|" + op.task_path;
    case DebloatOpKind::AppxPackage: return L"a|" + op.package_name;
    case DebloatOpKind::Command: return L"c|" + op.command_id;
    }
    return L"?";
}

bool debloat_tweak_requires_admin(const DebloatTweak& tweak)
{
    for (const DebloatOp& op : tweak.ops) {
        if (op.kind == DebloatOpKind::ServiceStart || op.kind == DebloatOpKind::ScheduledTask ||
            op.kind == DebloatOpKind::Command)
            return true;
        if (op.kind == DebloatOpKind::Registry && op.tune.key_path.size() >= 4 &&
            _wcsnicmp(op.tune.key_path.c_str(), L"HKLM", 4) == 0)
            return true;
    }
    return false;
}

bool debloat_tweak_has_removal(const DebloatTweak& tweak)
{
    for (const DebloatOp& op : tweak.ops) {
        if (op.kind == DebloatOpKind::AppxPackage || op.kind == DebloatOpKind::Command)
            return true;
    }
    return false;
}

std::vector<const DebloatTweak*> debloat_standard_preset()
{
    std::vector<const DebloatTweak*> out;
    for (const DebloatTweak& t : debloat_catalog()) {
        if (t.ops.empty())
            continue;
        if (!debloat_tweak_has_removal(t))
            out.push_back(&t);
    }
    return out;
}

std::vector<const DebloatTweak*> debloat_safe_preset()
{
    std::vector<const DebloatTweak*> out;
    for (const DebloatTweak* t : debloat_standard_preset()) {
        if (!t->advanced)
            out.push_back(t);
    }
    return out;
}

const DebloatSavedTweak* find_debloat_saved(const std::vector<DebloatSavedTweak>& saved,
                                             const std::wstring& id)
{
    for (const DebloatSavedTweak& entry : saved)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

std::vector<DebloatSavedTweak>& upsert_debloat_saved(std::vector<DebloatSavedTweak>& saved,
                                                     const DebloatSavedTweak& entry)
{
    for (DebloatSavedTweak& existing : saved) {
        if (existing.id == entry.id) {
            existing = entry;
            return saved;
        }
    }
    saved.push_back(entry);
    return saved;
}

bool remove_debloat_saved(std::vector<DebloatSavedTweak>& saved, const std::wstring& id)
{
    auto it = std::remove_if(saved.begin(), saved.end(),
                             [&](const DebloatSavedTweak& e) { return e.id == id; });
    if (it == saved.end())
        return false;
    saved.erase(it, saved.end());
    return true;
}

const DebloatSavedOp* find_debloat_saved_op(const DebloatSavedTweak* entry,
                                            const std::wstring& identity)
{
    if (!entry)
        return nullptr;
    for (const DebloatSavedOp& op : entry->ops)
        if (op.identity == identity)
            return &op;
    return nullptr;
}

std::vector<const DebloatTweak*> debloat_restore_defaults_targets(
    const std::vector<DebloatSavedTweak>& saved, const std::vector<bool>& available,
    const std::vector<bool>& at_default)
{
    const std::vector<DebloatTweak>& catalog = debloat_catalog();
    std::vector<const DebloatTweak*> out;
    for (size_t n = catalog.size(); n > 0; --n) {
        const size_t i = n - 1;
        const DebloatTweak& t = catalog[i];
        const bool saved_entry = find_debloat_saved(saved, t.id) != nullptr;
        const bool avail = i >= available.size() || available[i];
        const bool def = i < at_default.size() && at_default[i];
        if (saved_entry || (avail && !def))
            out.push_back(&t);
    }
    return out;
}

std::wstring debloat_state_to_ini(const std::vector<DebloatSavedTweak>& saved)
{
    std::wstring out = L"# LightCleaner debloat originals (v1)\n";
    for (const DebloatSavedTweak& entry : saved) {
        if (entry.id.empty() || entry.ops.empty())
            continue;
        out += L"[tweak:" + entry.id + L"]\n";
        for (const DebloatSavedOp& op : entry.ops) {
            const std::wstring id = escape_deb(op.identity);
            if (op.kind == DebloatOpKind::Registry || op.kind == DebloatOpKind::ServiceStart) {
                const std::wstring field = tune_value_to_field(op.reg_value);
                out += std::wstring(op.kind == DebloatOpKind::ServiceStart ? L"op=s|" : L"op=r|") +
                       id + L"|" + field + L"|" + (op.key_existed ? L"1" : L"0") + L"|" +
                       (op.service_existed ? L"1" : L"0") + L"|" +
                       (op.service_running ? L"1" : L"0") + L"\n";
            } else if (op.kind == DebloatOpKind::ScheduledTask) {
                out += L"op=t|" + id + L"|" + (op.task_existed ? L"1" : L"0") + L"|" +
                       (op.task_enabled ? L"1" : L"0") + L"\n";
            } else if (op.kind == DebloatOpKind::AppxPackage) {
                out += L"op=a|" + id + L"|" + (op.appx_installed ? L"1" : L"0") + L"|" +
                       escape_deb(op.appx_full_name) + L"|" + escape_deb(op.appx_family) + L"|" +
                       escape_deb(op.appx_version) + L"\n";
            } else {
                out += L"op=c|" + id + L"|" + (op.command_installed ? L"1" : L"0") + L"|" +
                       escape_deb(op.command_meta) + L"\n";
            }
        }
    }
    return out;
}

std::vector<DebloatSavedTweak> debloat_state_from_ini(const std::wstring& text)
{
    std::vector<DebloatSavedTweak> out;
    DebloatSavedTweak* current = nullptr;
    size_t pos = 0;
    auto trim_cr = [](std::wstring s) {
        while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n'))
            s.pop_back();
        return s;
    };
    while (pos <= text.size()) {
        const size_t nl = text.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (nl == std::wstring::npos)
            pos = text.size() + 1;
        else
            pos = nl + 1;
        line = trim_cr(line);
        if (line.empty() || line[0] == L'#' || line[0] == L';')
            continue;
        if (line.front() == L'[') {
            current = nullptr;
            if (line.back() == L']' && line.rfind(L"[tweak:", 0) == 0) {
                const std::wstring id = line.substr(7, line.size() - 8);
                if (!id.empty() && !find_debloat_saved(out, id)) {
                    DebloatSavedTweak entry;
                    entry.id = id;
                    out.push_back(entry);
                    current = &out.back();
                }
            }
            continue;
        }
        if (!current || line.rfind(L"op=", 0) != 0)
            continue;
        const std::vector<std::wstring> f = split_pipes_deb(line.substr(3));
        if (f.size() < 4)
            continue;
        DebloatSavedOp op;
        op.identity = unescape_deb(f[1]);
        if (f[0] == L"r" || f[0] == L"s") {
            if (f.size() < 10)
                continue;
            op.kind = f[0] == L"s" ? DebloatOpKind::ServiceStart : DebloatOpKind::Registry;
            const std::wstring field = f[2] + L"|" + f[3] + L"|" + f[4] + L"|" + f[5] + L"|" + f[6];
            if (!tune_value_from_field(field, op.reg_value))
                continue;
            op.key_existed = f[7] != L"0";
            op.service_existed = f[8] != L"0";
            op.service_running = f[9] == L"1";
        } else if (f[0] == L"t") {
            op.kind = DebloatOpKind::ScheduledTask;
            op.task_existed = f[2] != L"0";
            op.task_enabled = f[3] != L"0";
        } else if (f[0] == L"a") {
            if (f.size() < 6)
                continue;
            op.kind = DebloatOpKind::AppxPackage;
            op.appx_installed = f[2] != L"0";
            op.appx_full_name = unescape_deb(f[3]);
            op.appx_family = unescape_deb(f[4]);
            op.appx_version = unescape_deb(f[5]);
        } else if (f[0] == L"c") {
            op.kind = DebloatOpKind::Command;
            op.command_installed = f[2] != L"0";
            op.command_meta = unescape_deb(f[3]);
        } else {
            continue;
        }
        current->ops.push_back(std::move(op));
    }
    out.erase(std::remove_if(out.begin(), out.end(),
                             [](const DebloatSavedTweak& e) { return e.ops.empty(); }),
              out.end());
    return out;
}

namespace {

std::vector<DebloatTweak> build_catalog()
{
    using C = DebloatCategory;
    const TuneValue D0 = tune_dword(0);
    const TuneValue D1 = tune_dword(1);
    const TuneValue D2 = tune_dword(2);
    const TuneValue D3 = tune_dword(3);
    const TuneValue D4 = tune_dword(4);
    const TuneValue Abs = tune_absent();
    std::vector<DebloatTweak> c = {
        // ---------------------------------------------------------- Ads (10)
        { L"ads.content_delivery", C::Ads, L"Turn off content delivery & suggested app installs",
          L"Stops Windows from auto-installing suggested apps and showing promoted content from Microsoft.",
          false, false, false, true, false,
          { R(kCDM, L"ContentDeliveryAllowed", D0, D1),
            R(kCDM, L"SubscribedContentEnabled", D0, Abs),
            R(kCDM, L"OemPreInstalledAppsEnabled", D0, D1),
            R(kCDM, L"PreInstalledAppsEnabled", D0, D1),
            R(kCDM, L"PreInstalledAppsEverEnabled", D0, D1),
            R(kCDM, L"SilentInstalledAppsEnabled", D0, D1) } },
        { L"ads.settings_suggestions", C::Ads, L"Turn off suggested content in Settings",
          L"Removes promoted tips and app suggestions inside the Settings app.",
          false, false, false, true, false,
          { R(kCDM, L"SubscribedContent-338393Enabled", D0, Abs),
            R(kCDM, L"SubscribedContent-353694Enabled", D0, Abs),
            R(kCDM, L"SubscribedContent-353696Enabled", D0, Abs) } },
        { L"ads.start_suggestions", C::Ads, L"Turn off Start menu app suggestions",
          L"Stops Start from showing suggested tips, shortcuts, and promoted Store apps.",
          false, false, true, false, false,
          { R(kCDM, L"SubscribedContent-338388Enabled", D0, Abs),
            R(kExpAdv, L"Start_IrisRecommendations", D0, D1) } },
        { L"ads.start_recommended_files", C::Ads, L"Turn off Start recommended files & history",
          L"Hides recommended/recent files in Start; also clears recent files in File Explorer and jump lists.",
          true, false, true, false, false,
          { R(kExpAdv, L"Start_TrackDocs", D0, D1),
            R(kStart, L"ShowSuggestedFiles", D0, D1) } },
        { L"ads.welcome_experience", C::Ads, L"Turn off welcome & finish-setup prompts",
          L"Stops post-update welcome screens and the finish setting up this device suggestions.",
          false, false, false, true, false,
          { R(kCDM, L"SubscribedContent-310093Enabled", D0, D1),
            R(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\UserProfileEngagement",
              L"ScoobeSystemSettingEnabled", D0, D1) } },
        { L"ads.tips_suggestions", C::Ads, L"Turn off Windows tips & notification suggestions",
          L"Stops tips, soft-landing suggestions, and suggestions in the notification center.",
          false, false, false, true, false,
          { R(kCDM, L"SubscribedContent-338389Enabled", D0, D1),
            R(kCDM, L"SystemPaneSuggestionsEnabled", D0, D1),
            R(kCDM, L"SubscribedContent-353698Enabled", D0, Abs) } },
        { L"ads.lock_screen_tips", C::Ads, L"Turn off lock screen fun facts & tips",
          L"Hides tips and fun-fact overlays; rotating Spotlight wallpaper images stay enabled.",
          false, false, false, true, false,
          { R(kCDM, L"RotatingLockScreenOverlayEnabled", D0, D1) } },
        { L"ads.tailored_experiences", C::Ads, L"Turn off tailored experiences",
          L"Stops Microsoft from using diagnostic data to personalize tips, ads, and recommendations.",
          false, false, false, true, false,
          { R(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Privacy",
              L"TailoredExperiencesWithDiagnosticDataEnabled", D0, D1) } },
        { L"ads.share_suggestions", C::Ads, L"Turn off app suggestions in Share",
          L"Stops the Share dialog from recommending Microsoft Store apps.",
          false, false, false, true, false,
          { R(kCDP, L"EnablePromotionalAppsForShare", D0, D1) } },
        { L"ads.consumer_features_policy", C::Ads, L"Block consumer experiences (Edu/Enterprise policy)",
          L"Applies Microsoft's consumer experiences policy; ADMX notes it only applies to Enterprise/Education.",
          true, true, false, true, false,
          { R(kWcloud, L"DisableWindowsConsumerFeatures", D1, Abs) } },

        // ---------------------------------------------------- Telemetry (8)
        { L"telemetry.advertising_id", C::Telemetry, L"Turn off advertising ID",
          L"Stops apps from using your advertising ID for personalized ads across apps.",
          false, false, false, false, false,
          { R(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", D0, D1) } },
        { L"telemetry.feedback", C::Telemetry, L"Turn off Windows feedback prompts",
          L"Stops Windows from periodically asking you to send feedback.",
          false, false, false, false, false,
          { R(L"HKCU\\Software\\Microsoft\\Siuf\\Rules", L"NumberOfSIUFInPeriod", D0, Abs) } },
        { L"telemetry.inking_typing", C::Telemetry, L"Turn off inking & typing personalization",
          L"Stops typing/handwriting history and contact harvesting; clears local dictionary data.",
          true, false, false, true, false,
          { R(L"HKCU\\Software\\Microsoft\\Personalization\\Settings", L"AcceptedPrivacyPolicy", D0, D1),
            R(L"HKCU\\Software\\Microsoft\\InputPersonalization", L"RestrictImplicitTextCollection", D1, Abs),
            R(L"HKCU\\Software\\Microsoft\\InputPersonalization", L"RestrictImplicitInkCollection", D1, Abs),
            R(L"HKCU\\Software\\Microsoft\\InputPersonalization\\TrainedDataStore", L"HarvestContacts", D0, D1),
            R(L"HKCU\\Software\\Microsoft\\Input\\TIPC", L"Enabled", D0, D1),
            R(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\CPSS\\Store\\InkingAndTypingPersonalization", L"Value", D0, D1),
            R(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\CPSS\\Store\\ImproveInkingAndTyping", L"Value", D0, D1) } },
        { L"telemetry.online_speech", C::Telemetry, L"Turn off online speech recognition",
          L"Disables Microsoft's cloud speech recognition for dictation and voice features.",
          false, false, false, false, false,
          { R(L"HKCU\\Software\\Microsoft\\Speech_OneCore\\Settings\\OnlineSpeechPrivacy", L"HasAccepted", D0, D1) } },
        { L"telemetry.activity_history", C::Telemetry, L"Turn off Activity History publishing",
          L"Stops Windows from publishing or uploading activity history and disables cross-device activity roaming.",
          false, false, false, true, false,
          { R(kSystemPolicy, L"EnableActivityFeed", D0, Abs),
            R(kSystemPolicy, L"PublishUserActivities", D0, Abs),
            R(kSystemPolicy, L"UploadUserActivities", D0, Abs) } },
        { L"telemetry.error_reporting", C::Telemetry, L"Turn off Windows Error Reporting",
          L"Stops Windows from sending crash and error reports to Microsoft; WerSvc stays untouched.",
          false, false, false, false, false,
          { R(kWerPolicy, L"Disabled", D1, Abs) } },
        { L"telemetry.delivery_optimization_p2p", C::Telemetry, L"Stop Delivery Optimization peer uploads",
          L"Keeps updates downloading from Microsoft over HTTP only; stops sharing updates with other PCs.",
          false, false, false, false, false,
          { R(kWdo, L"DODownloadMode", D0, Abs) } },
        { L"telemetry.app_impact", C::Telemetry, L"Turn off Application Impact Telemetry",
          L"Stops the compatibility engine from sending app-usage telemetry (AIT) to Microsoft.",
          true, true, false, false, false,
          { R(L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppCompat", L"AITEnable", D0, Abs) } },

        // ------------------------------------------------------------ AI (7)
        { L"ai.copilot_policy", C::Ai, L"Turn off Windows Copilot (user policy)",
          L"Applies Microsoft's policy to hide and disable the built-in Windows Copilot experience.",
          false, false, true, false, false,
          { R(L"HKCU\\Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", D1, D0) } },
        { L"ai.copilot_entry_points", C::Ai, L"Hide Copilot buttons & nudges",
          L"Removes Copilot taskbar buttons, pinned entry points, and promotional Copilot nudges.",
          false, false, true, false, false,
          { R(kExpAdv, L"ShowCopilotButton", D0, D1),
            R(kExpAdv, L"TaskbarCompanion", D0, D1),
            R(kExpAdv, L"CopilotPWAPin", D0, D1),
            R(kExpAdv, L"ShowCopilotNudges", D0, D1) } },
        { L"ai.recall_snapshots", C::Ai, L"Turn off saving Recall snapshots",
          L"Disables saving screen snapshots for Recall and AI analysis; enabling the policy deletes saved snapshots.",
          true, true, false, false, false,
          { R(kWinai, L"DisableAIDataAnalysis", D1, D0) } },
        { L"ai.recall_component", C::Ai, L"Disable Recall component",
          L"Turns off Recall availability for all users; removes Recall bits and requires a restart.",
          true, true, false, false, true,
          { R(kWinai, L"AllowRecallEnablement", D0, D1) } },
        { L"ai.click_to_do", C::Ai, L"Turn off Click to Do",
          L"Disables the Click to Do AI screen-actions feature (unsupported PCs are unaffected).",
          true, true, false, false, false,
          { R(kWinai, L"DisableClickToDo", D1, D0) } },
        { L"ai.notepad", C::Ai, L"Turn off Notepad AI writing tools",
          L"Disables Rewrite/Summarize AI features in Notepad 11.2503.16.0 and later.",
          true, true, false, false, false,
          { R(L"HKLM\\SOFTWARE\\Policies\\WindowsNotepad", L"DisableAIFeatures", D1, D0) } },
        { L"ai.paint", C::Ai, L"Turn off Paint AI features",
          L"Disables Image Creator, Cocreator, and Generative Fill in Microsoft Paint.",
          true, true, false, false, false,
          { R(kPaintPolicy, L"DisableCocreator", D1, D0),
            R(kPaintPolicy, L"DisableGenerativeFill", D1, D0),
            R(kPaintPolicy, L"DisableImageCreator", D1, D0) } },

        // -------------------------------------------------------- Search (4)
        { L"search.web_results", C::Search, L"Turn off web search & Bing suggestions",
          L"Removes web/Bing results and suggestions from Start, taskbar Search, and Explorer search history.",
          false, false, true, false, false,
          { R(kPolUserExplorer, L"DisableSearchBoxSuggestions", D1, Abs),
            R(kSearch, L"BingSearchEnabled", D0, D1),
            R(kSearchSet, L"IsWebSuggestionsEnabled", D0, D1) } },
        { L"search.highlights", C::Search, L"Turn off Search highlights & suggestions",
          L"Hides Search highlights, Store suggestions in Search, and stops saving local search history.",
          false, false, true, false, false,
          { R(kSearchSet, L"IsDynamicSearchBoxEnabled", D0, D1),
            R(kSearchSet, L"IsStoreSuggestionsEnabled", D0, D1),
            R(kSearchSet, L"IsDeviceSearchHistoryEnabled", D0, D1) } },
        { L"search.cloud_content", C::Search, L"Turn off cloud content search",
          L"Stops Search from showing results from Microsoft/work accounts in the cloud.",
          false, false, false, false, false,
          { R(kSearchSet, L"IsMSACloudSearchEnabled", D0, Abs),
            R(kSearchSet, L"IsAADCloudSearchEnabled", D0, Abs) } },
        { L"search.location", C::Search, L"Stop Search using your location",
          L"Prevents Windows Search and Cortana from using location for search results.",
          false, true, false, false, false,
          { R(kWsearchPolicy, L"AllowSearchToUseLocation", D0, D1) } },

        // --------------------------------------------------------- Shell (5)
        { L"shell.widgets", C::Shell, L"Turn off Widgets",
          L"Hides the Widgets button and disables the Widgets board, weather, and news feed without uninstalling it.",
          false, true, true, false, false,
          { R(L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Dsh", L"AllowNewsAndInterests", D0, D1),
            R(kExpAdv, L"TaskbarDa", D0, D1) } },
        { L"shell.meet_now", C::Shell, L"Remove Meet Now taskbar icon",
          L"Hides the legacy Meet Now button from the notification area on builds that still show it.",
          false, true, true, false, false,
          { R(L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"HideSCAMeetNow", D1, Abs) } },
        { L"shell.start_recent_apps", C::Shell, L"Hide recently added apps in Start",
          L"Hides the Recently added app list from Start; pinned apps are unaffected.",
          false, false, true, false, false,
          { R(kStart, L"ShowRecentList", D0, D1) } },
        { L"shell.start_account_notifications", C::Shell, L"Turn off Start account notifications",
          L"Stops account-related notifications in Start (re-authenticate, backup, subscription prompts).",
          false, false, true, false, false,
          { R(kExpAdv, L"Start_AccountNotifications", D0, D1) } },
        { L"shell.hide_recommended_section", C::Shell, L"Hide Start Recommended section (policy)",
          L"Removes the entire Recommended/Recent section from Start using the documented policy; may affect Spotlight.",
          true, true, true, false, false,
          { R(kPolUserExplorer, L"HideRecommendedSection", D1, Abs),
            R(L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\Explorer", L"HideRecommendedSection", D1, Abs),
            R(L"HKLM\\SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Start", L"HideRecommendedSection", D1, Abs) } },

        // --------------------------------------------------------- Cloud (5)
        { L"cloud.onedrive_disable_sync", C::Cloud, L"Turn off OneDrive integration (policy)",
          L"Blocks OneDrive sync/file access and removes OneDrive from the Explorer navigation pane via policy.",
          true, true, true, false, false,
          { R(kWone, L"DisableFileSyncNGSC", D1, Abs) } },
        { L"cloud.onedrive_kfm_block", C::Cloud, L"Block OneDrive folder backup prompts",
          L"Stops OneDrive from offering to back up Desktop, Documents, and Pictures (Known Folder Move).",
          false, true, false, false, false,
          { R(kKfm, L"KFMBlockOptIn", D1, Abs) } },
        { L"cloud.onedrive_hide_nav", C::Cloud, L"Hide OneDrive from Explorer navigation",
          L"Hides the OneDrive shortcut in Explorer's navigation pane without disabling sync.",
          false, false, true, false, false,
          { R(L"HKCU\\Software\\Classes\\CLSID\\{018D5C66-4533-4307-9B53-224DE2ED1FE6}", L"System.IsPinnedToNameSpaceTree", D0, D1),
            R(L"HKCU\\Software\\Classes\\Wow6432Node\\CLSID\\{018D5C66-4533-4307-9B53-224DE2ED1FE6}", L"System.IsPinnedToNameSpaceTree", D0, D1) } },
        { L"cloud.onedrive_uninstall", C::Cloud, L"Uninstall OneDrive",
          L"Runs the official OneDrive uninstaller; keeps synced files; reinstallable from this app via winget.",
          true, true, false, false, false,
          { CMD(L"onedrive_uninstall") } },
        { L"explorer.quick_access_recommendations", C::Cloud, L"Hide Quick Access cloud files & recommendations",
          L"Removes Office.com/cloud file suggestions and recommendations from File Explorer Quick Access.",
          false, false, true, false, false,
          { R(kExp, L"ShowRecommendations", D0, D1),
            R(kExp, L"ShowCloudFilesInQuickAccess", D0, Abs) } },

        // ------------------------------------------------------- Privacy (5)
        { L"privacy.location", C::Privacy, L"Turn off Location Services",
          L"Disables Windows location and denies location access to apps and system features.",
          true, true, false, false, false,
          { R(kLocPolicy, L"DisableLocation", D1, Abs),
            R(kConsentLoc, L"Value", tune_string(L"Deny"), tune_string(L"Allow")) } },
        { L"privacy.clipboard_sync", C::Privacy, L"Turn off cross-device clipboard sync",
          L"Stops clipboard contents from syncing between devices signed in with the same account.",
          true, true, false, false, false,
          { R(kSystemPolicy, L"AllowCrossDeviceClipboard", D0, D1) } },
        { L"privacy.remote_assistance", C::Privacy, L"Turn off Remote Assistance",
          L"Prevents others from connecting via Windows Remote Assistance invitations; RDP is unaffected.",
          true, true, false, false, false,
          { R(kRemoteAssist, L"fAllowToGetHelp", D0, D1) } },
        { L"privacy.app_launch_tracking", C::Privacy, L"Turn off app launch tracking",
          L"Stops Windows from tracking which apps you launch to personalize Start and Search.",
          false, false, false, false, false,
          { R(kExpAdv, L"Start_TrackProgs", D0, D1) } },
        { L"privacy.language_list", C::Privacy, L"Stop websites accessing your language list",
          L"Prevents websites from reading your Windows language list to infer location/identity.",
          false, false, false, false, false,
          { R(L"HKCU\\Control Panel\\International\\User Profile", L"HttpAcceptLanguageOptOut", D1, D0) } },

        // ---------------------------------------------------------- Apps (23)
        { L"apps.bing_search", C::Apps, L"Remove Bing Search",
          L"Uninstalls the Bing Search app that powers web results in Windows Search and Start.",
          true, false, false, false, false, { AP(L"Microsoft.BingSearch", L"9NZBF4GT040C") } },
        { L"apps.news", C::Apps, L"Remove Microsoft News",
          L"Uninstalls the Microsoft News / MSN headlines app.",
          true, false, false, false, false, { AP(L"Microsoft.BingNews", L"9WZDNCRFHVFW") } },
        { L"apps.weather", C::Apps, L"Remove MSN Weather",
          L"Uninstalls the MSN Weather app; the Weather widget may ask to reinstall it.",
          true, false, false, false, false, { AP(L"Microsoft.BingWeather", L"9WZDNCRFJ3Q2") } },
        { L"apps.solitaire", C::Apps, L"Remove Microsoft Solitaire Collection",
          L"Uninstalls the preinstalled Solitaire game.",
          true, false, false, false, false, { AP(L"Microsoft.MicrosoftSolitaireCollection", L"9WZDNCRFHWD2") } },
        { L"apps.teams", C::Apps, L"Remove Microsoft Teams (personal)",
          L"Uninstalls the personal Microsoft Teams chat app.",
          true, false, false, false, false, { AP(L"MSTeams", L"XP8BT8DW290MPQ") } },
        { L"apps.clipchamp", C::Apps, L"Remove Clipchamp",
          L"Uninstalls the Clipchamp video editor.",
          true, false, false, false, false, { AP(L"Clipchamp.Clipchamp", L"9P1J8S7CCWWT") } },
        { L"apps.power_automate", C::Apps, L"Remove Power Automate",
          L"Uninstalls the Power Automate Desktop app.",
          true, false, false, false, false, { AP(L"Microsoft.PowerAutomateDesktop", L"9NFTCH6J7FHV") } },
        { L"apps.todo", C::Apps, L"Remove Microsoft To Do",
          L"Uninstalls the Microsoft To Do task app.",
          true, false, false, false, false, { AP(L"Microsoft.Todos", L"9NBLGGH5R558") } },
        { L"apps.sticky_notes", C::Apps, L"Remove Sticky Notes",
          L"Uninstalls Microsoft Sticky Notes; existing notes stay in their local data store.",
          true, false, false, false, false, { AP(L"Microsoft.MicrosoftStickyNotes", L"9NBLGGH4QGHW") } },
        { L"apps.people", C::Apps, L"Remove People",
          L"Uninstalls the People contacts app (present on older Windows 11 builds).",
          true, false, false, false, false, { AP(L"Microsoft.People", L"9NBLGGH10PG8") } },
        { L"apps.maps", C::Apps, L"Remove Windows Maps",
          L"Uninstalls the Windows Maps app and its offline map entry point.",
          true, false, false, false, false, { AP(L"Microsoft.WindowsMaps", L"9WZDNCRDTBVB") } },
        { L"apps.get_help", C::Apps, L"Remove Get Help",
          L"Uninstalls the Get Help support app.",
          true, false, false, false, false, { AP(L"Microsoft.GetHelp", L"9PKDZBMV1H3T") } },
        { L"apps.feedback_hub", C::Apps, L"Remove Feedback Hub",
          L"Uninstalls the Windows Feedback Hub app.",
          true, false, false, false, false, { AP(L"Microsoft.WindowsFeedbackHub", L"9NBLGGH4R32N") } },
        { L"apps.office_hub", C::Apps, L"Remove Microsoft 365 (Office Hub)",
          L"Uninstalls the Microsoft 365 / Office Hub app, not desktop Office.",
          true, false, false, false, false, { AP(L"Microsoft.MicrosoftOfficeHub", L"9WZDNCRD29V9") } },
        { L"apps.onenote", C::Apps, L"Remove OneNote",
          L"Uninstalls the OneNote for Windows app; notebooks stay in OneDrive/SharePoint.",
          true, false, false, false, false, { AP(L"Microsoft.Office.OneNote", L"XPFFZHVGQWWLHB") } },
        { L"apps.outlook", C::Apps, L"Remove Outlook for Windows",
          L"Uninstalls the new Outlook app; classic Outlook is unaffected.",
          true, false, false, false, false, { AP(L"Microsoft.OutlookForWindows", L"9NRX63209R7B") } },
        { L"apps.copilot", C::Apps, L"Remove Microsoft Copilot app",
          L"Uninstalls the standalone Microsoft Copilot app (Store/MSIX), not the Windows shell policy.",
          true, false, false, false, false, { AP(L"Microsoft.Copilot", L"XP9CXNGPPJ97XX") } },
        { L"apps.3d_viewer", C::Apps, L"Remove 3D Viewer",
          L"Uninstalls the legacy 3D Viewer app.",
          true, false, false, false, false, { AP(L"Microsoft.Microsoft3DViewer", L"9NBLGGH42THS") } },
        { L"apps.mixed_reality_portal", C::Apps, L"Remove Mixed Reality Portal",
          L"Uninstalls the deprecated Mixed Reality Portal app (absent on most current builds).",
          true, false, false, false, false, { AP(L"Microsoft.MixedReality.Portal", L"9NG1H8B3ZC7M") } },
        { L"apps.xbox", C::Apps, L"Remove Xbox app",
          L"Uninstalls the Xbox app; Game Pass and Xbox sign-in entry points stop working.",
          true, false, false, false, false, { AP(L"Microsoft.GamingApp", L"9MV0B5HZVK9Z") } },
        { L"apps.xbox_game_bar", C::Apps, L"Remove Xbox Game Bar",
          L"Uninstalls Game Bar and its overlay plugin; Win+G overlay and capture stop.",
          true, false, false, false, false, { AP(L"Microsoft.XboxGamingOverlay", L"9NZKPSTSNW4P") } },
        { L"apps.widgets_web_experience", C::Apps, L"Remove Windows Web Experience Pack",
          L"Uninstalls the Widgets platform package; Widgets stops working until reinstalled.",
          true, false, false, false, false, { AP(L"MicrosoftWindows.Client.WebExperience", L"9MSSGKG348SP") } },
        { L"apps.phone_link", C::Apps, L"Remove Phone Link",
          L"Uninstalls the Phone Link app; phone calls, messages, and photo sync stop.",
          true, false, false, false, false, { AP(L"Microsoft.YourPhone", L"9NMPJ99VJBWV") } },

        // --------------------------------------------------------- Tasks (10)
        { L"tasks.compat_appraiser", C::Tasks, L"Disable compatibility appraiser tasks",
          L"Stops compatibility data collection tasks that feed upgrade and telemetry systems.",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Application Experience\\Microsoft Compatibility Appraiser"),
            T(L"\\Microsoft\\Windows\\Application Experience\\ProgramDataUpdater"),
            T(L"\\Microsoft\\Windows\\Application Experience\\Microsoft Compatibility Appraiser Exp") } },
        { L"tasks.ceip", C::Tasks, L"Disable Customer Experience tasks",
          L"Stops CEIP Consolidator, USB CEIP, and Autochk SQM Proxy data collection tasks.",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\Consolidator"),
            T(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\UsbCeip"),
            T(L"\\Microsoft\\Windows\\Autochk\\Proxy") } },
        { L"tasks.feedback", C::Tasks, L"Disable Feedback Hub tasks",
          L"Stops Feedback Hub scenario download and collection tasks.",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Feedback\\Siuf\\DmClient"),
            T(L"\\Microsoft\\Windows\\Feedback\\Siuf\\DmClientOnScenarioDownload") } },
        { L"tasks.startup_inventory", C::Tasks, L"Disable startup tracking & MAR backup tasks",
          L"Stops the StartupAppTask inventory scan and MareBackup data backup task; startup apps still run.",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Application Experience\\StartupAppTask"),
            T(L"\\Microsoft\\Windows\\Application Experience\\MareBackup") } },
        { L"tasks.disk_diagnostic", C::Tasks, L"Disable disk diagnostic collector",
          L"Stops the Disk Diagnostic Data Collector (SMART/disk info sent for CEIP).",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\DiskDiagnostic\\Microsoft-Windows-DiskDiagnosticDataCollector") } },
        { L"tasks.power_efficiency", C::Tasks, L"Disable power efficiency diagnostics",
          L"Stops the periodic power-efficiency analysis and telemetry task; power settings are unaffected.",
          false, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Power Efficiency Diagnostics\\AnalyzeSystem") } },
        { L"tasks.wer_queue", C::Tasks, L"Disable error reporting queue task",
          L"Stops the Windows Error Reporting QueueReporting task; complements the Error Reporting row.",
          true, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Windows Error Reporting\\QueueReporting") } },
        { L"tasks.family_safety", C::Tasks, L"Disable Family Safety monitor task",
          L"Stops the Family Safety monitor task; parental controls stop syncing.",
          true, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\Shell\\FamilySafetyMonitor") } },
        { L"tasks.recall", C::Tasks, L"Disable Recall background tasks",
          L"Disables Recall configuration and pipeline tasks on Copilot+ PCs; absent elsewhere.",
          true, true, false, false, false,
          { T(L"\\Microsoft\\Windows\\WindowsAI\\RecallConfiguration"),
            T(L"\\Microsoft\\Windows\\WindowsAI\\RecallPipeline") } },
        { L"tasks.office_ai", C::Tasks, L"Disable Office Actions Server task",
          L"Stops the Office Actions Server background task used by Office AI actions.",
          true, true, false, false, false,
          { T(L"\\Microsoft\\Office\\Office Actions Server") } },

        // ------------------------------------------------------ Services (10)
        { L"services.retail_demo", C::Services, L"Disable Retail Demo Service",
          L"Disables the retail store demonstration service; harmless on normal PCs.",
          false, true, false, false, false, { S(L"RetailDemo", 4, 3) } },
        { L"services.insider", C::Services, L"Disable Windows Insider Service",
          L"Disables the Windows Insider service; Insider settings become unavailable while applied.",
          false, true, false, false, false, { S(L"wisvc", 4, 3) } },
        { L"services.dmwappush", C::Services, L"Disable WAP Push message routing",
          L"Disables dmwappushservice, which routes device-management WAP push messages.",
          false, true, false, false, false, { S(L"dmwappushservice", 4, 3) } },
        { L"services.maps_broker", C::Services, L"Disable Downloaded Maps Manager",
          L"Stops the background service that updates offline maps; offline map updates stop.",
          true, true, false, false, false, { S(L"MapsBroker", 4, 2) } },
        { L"services.wmp_sharing", C::Services, L"Disable WMP network sharing",
          L"Disables Windows Media Player network sharing (Play To/media streaming); local playback works.",
          true, true, false, false, false, { S(L"WMPNetworkSvc", 4, 3) } },
        { L"services.geolocation", C::Services, L"Disable Geolocation Service",
          L"Disables the location service; location-aware apps and Find My Device stop working.",
          true, true, false, false, false, { S(L"lfsvc", 4, 3) } },
        { L"services.xbox_live", C::Services, L"Disable Xbox Live services",
          L"Disables Xbox Live auth, game save, and networking services; Xbox sign-in and multiplayer stop.",
          true, true, false, false, false,
          { S(L"XblAuthManager", 4, 3), S(L"XblGameSave", 4, 3), S(L"XboxNetApiSvc", 4, 3) } },
        { L"services.pca", C::Services, L"Disable Program Compatibility Assistant",
          L"Disables PcaSvc; compatibility prompts and some automatic app compatibility mitigations stop.",
          true, true, false, false, false, { S(L"PcaSvc", 4, 2) } },
        { L"services.sms_router", C::Services, L"Disable SMS Router service",
          L"Disables SmsRouter used by Phone Link for SMS messaging; Phone Link messaging stops.",
          true, true, false, false, false, { S(L"SmsRouter", 4, 3) } },
        { L"services.ai_fabric", C::Services, L"Disable Windows AI Fabric Service",
          L"Disables WSAIFabricSvc, the Windows AI Fabric background service (absent on older builds).",
          true, true, false, false, false, { S(L"WSAIFabricSvc", 4, 2) } },
    };
    for (DebloatTweak& t : c)
        t.requires_admin = debloat_tweak_requires_admin(t);
    return c;
}

} // namespace

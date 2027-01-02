#include "tune.h"

#include <algorithm>
#include <cwchar>

namespace {

const wchar_t kExplorerKey[] = L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer";
const wchar_t kThumbCacheKey[] =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VolumeCaches\\Thumbnail Cache";
const wchar_t kThumbCacheWowKey[] =
    L"HKLM\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VolumeCaches\\Thumbnail Cache";
const wchar_t kFolderBagsKey[] =
    L"HKCU\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\Bags\\AllFolders\\Shell";
const wchar_t kPriorityKey[] = L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\PriorityControl";
const wchar_t kMultimediaKey[] =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
const wchar_t kExplorerAdvanced[] =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
const wchar_t kExplorerSerialize[] =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize";
const wchar_t kPowerThrottlingKey[] =
    L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling";
const wchar_t kGamesTaskKey[] =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
const wchar_t kDesktopKey[] = L"HKCU\\Control Panel\\Desktop";
const wchar_t kMemoryKey[] =
    L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
const wchar_t kPrefetchKey[] =
    L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters";
const wchar_t kFileSystemKey[] = L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem";
const wchar_t kControlKey[] = L"HKLM\\SYSTEM\\CurrentControlSet\\Control";
const wchar_t kGraphicsKey[] = L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers";
const wchar_t kGameConfigKey[] = L"HKCU\\System\\GameConfigStore";
const wchar_t kGameDvrKey[] = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR";
const wchar_t kGameDvrPolicyKey[] = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR";
const wchar_t kGameBarKey[] = L"HKCU\\Software\\Microsoft\\GameBar";
const wchar_t kMouseKey[] = L"HKCU\\Control Panel\\Mouse";
const wchar_t kBackgroundKey[] =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications";
const wchar_t kSearchPrefsKey[] = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Search";
const wchar_t kAppPrivacyKey[] = L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy";
const wchar_t kDataCollectionKey[] =
    L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection";

std::wstring escape_text(const std::wstring& text)
{
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t ch : text) {
        if (ch == L'%') {
            out += L"%25";
        } else if (ch == L'|') {
            out += L"%7C";
        } else if (ch == L'\n') {
            out += L"%0A";
        } else if (ch == L'\r') {
            out += L"%0D";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::wstring unescape_text(const std::wstring& text)
{
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'%' && i + 2 < text.size()) {
            const wchar_t a = text[i + 1];
            const wchar_t b = text[i + 2];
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

std::wstring hex_encode(const std::vector<unsigned char>& bytes)
{
    static const wchar_t* digits = L"0123456789abcdef";
    std::wstring out;
    out.reserve(bytes.size() * 2);
    for (unsigned char b : bytes) {
        out.push_back(digits[(b >> 4) & 0x0F]);
        out.push_back(digits[b & 0x0F]);
    }
    return out;
}

bool hex_decode(const std::wstring& hex, std::vector<unsigned char>& out)
{
    out.clear();
    if (hex.size() % 2 != 0)
        return false;
    auto nibble = [](wchar_t ch, int& value) -> bool {
        if (ch >= L'0' && ch <= L'9') {
            value = ch - L'0';
            return true;
        }
        if (ch >= L'a' && ch <= L'f') {
            value = ch - L'a' + 10;
            return true;
        }
        if (ch >= L'A' && ch <= L'F') {
            value = ch - L'A' + 10;
            return true;
        }
        return false;
    };
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int hi = 0, lo = 0;
        if (!nibble(hex[i], hi) || !nibble(hex[i + 1], lo))
            return false;
        out.push_back(static_cast<unsigned char>((hi << 4) | lo));
    }
    return true;
}

std::vector<std::wstring> split_pipes(const std::wstring& text)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    for (;;) {
        const size_t pos = text.find(L'|', start);
        if (pos == std::wstring::npos) {
            out.push_back(text.substr(start));
            break;
        }
        out.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

} // namespace

TuneValue tune_absent()
{
    return TuneValue{};
}

TuneValue tune_string(const std::wstring& text)
{
    TuneValue v;
    v.kind = TuneValueKind::String;
    v.text = text;
    return v;
}

TuneValue tune_dword(unsigned long number)
{
    TuneValue v;
    v.kind = TuneValueKind::Dword;
    v.number = number;
    return v;
}

TuneValue tune_qword(unsigned long long number)
{
    TuneValue v;
    v.kind = TuneValueKind::Qword;
    v.number = number;
    return v;
}

TuneValue tune_expand_string(const std::wstring& text)
{
    TuneValue v;
    v.kind = TuneValueKind::ExpandString;
    v.text = text;
    return v;
}

TuneValue tune_multi_string(const std::vector<unsigned char>& bytes)
{
    TuneValue v;
    v.kind = TuneValueKind::MultiString;
    v.bytes = bytes;
    return v;
}

TuneValue tune_binary(const std::vector<unsigned char>& bytes)
{
    TuneValue v;
    v.kind = TuneValueKind::Binary;
    v.bytes = bytes;
    return v;
}

TuneValue tune_none(const std::vector<unsigned char>& bytes)
{
    TuneValue v;
    v.kind = TuneValueKind::None;
    v.bytes = bytes;
    return v;
}

bool tune_values_equal(const TuneValue& a, const TuneValue& b)
{
    if (a.kind != b.kind)
        return false;
    switch (a.kind) {
    case TuneValueKind::Absent: return true;
    case TuneValueKind::String:
    case TuneValueKind::ExpandString: return a.text == b.text;
    case TuneValueKind::Dword:
    case TuneValueKind::Qword: return a.number == b.number;
    case TuneValueKind::MultiString:
    case TuneValueKind::Binary:
    case TuneValueKind::None: return a.bytes == b.bytes;
    }
    return false;
}

std::wstring tune_op_identity(const TuneOp& op)
{
    if (!op.service_name.empty())
        return L"s|" + op.service_name;
    return L"r|" + op.key_path + L"|" + op.value_name;
}

std::wstring tune_value_to_field(const TuneValue& value)
{
    wchar_t kind = L'a';
    switch (value.kind) {
    case TuneValueKind::Absent: kind = L'a'; break;
    case TuneValueKind::String: kind = L's'; break;
    case TuneValueKind::Dword: kind = L'd'; break;
    case TuneValueKind::Qword: kind = L'q'; break;
    case TuneValueKind::ExpandString: kind = L'e'; break;
    case TuneValueKind::MultiString: kind = L'm'; break;
    case TuneValueKind::Binary: kind = L'b'; break;
    case TuneValueKind::None: kind = L'n'; break;
    }
    return std::wstring(1, kind) + L"|" + std::to_wstring(value.number) + L"|" +
           std::to_wstring(value.raw_type) + L"|" + escape_text(value.text) + L"|" +
           hex_encode(value.bytes);
}

bool tune_value_from_field(const std::wstring& field, TuneValue& out)
{
    const std::vector<std::wstring> f = split_pipes(field);
    if (f.size() != 5 || f[0].size() != 1)
        return false;
    out = TuneValue{};
    switch (f[0][0]) {
    case L'a': out.kind = TuneValueKind::Absent; break;
    case L's': out.kind = TuneValueKind::String; break;
    case L'd': out.kind = TuneValueKind::Dword; break;
    case L'q': out.kind = TuneValueKind::Qword; break;
    case L'e': out.kind = TuneValueKind::ExpandString; break;
    case L'm': out.kind = TuneValueKind::MultiString; break;
    case L'b': out.kind = TuneValueKind::Binary; break;
    case L'n': out.kind = TuneValueKind::None; break;
    default: return false;
    }
    out.number = wcstoull(f[1].c_str(), nullptr, 10);
    out.raw_type = static_cast<unsigned long>(wcstoul(f[2].c_str(), nullptr, 10));
    out.text = unescape_text(f[3]);
    if (!hex_decode(f[4], out.bytes))
        return false;
    return true;
}

const std::vector<TuneTweak>& tune_catalog()
{
    static const std::vector<TuneTweak> kCatalog = {
        {
            L"explorer.icon_cache",
            TuneCategory::Explorer,
            L"Expand icon cache",
            L"Raise MaxCachedIcons to 8,192 so Explorer keeps more icons in memory instead of re-reading them from disk. Requires administrator.",
            false,
            true,
            false,
            { { kExplorerKey, L"MaxCachedIcons", tune_string(L"8192"), tune_absent() } },
        },
        {
            L"explorer.thumbnail_cache",
            TuneCategory::Explorer,
            L"Keep thumbnail cache",
            L"Stop Disk Cleanup and automatic maintenance from purging cached thumbnails (Autorun 3 to 0) so previews stay ready. Requires administrator.",
            false,
            true,
            false,
            {
                { kThumbCacheKey, L"Autorun", tune_dword(0), tune_dword(3) },
                { kThumbCacheWowKey, L"Autorun", tune_dword(0), tune_dword(3) },
            },
        },
        {
            L"explorer.menu_delay",
            TuneCategory::Explorer,
            L"Faster menus",
            L"Lower MenuShowDelay from 400 ms to 200 ms. Same visuals, menus appear sooner.",
            false,
            false,
            false,
            { { L"HKCU\\Control Panel\\Desktop", L"MenuShowDelay", tune_string(L"200"),
                tune_string(L"400") } },
        },
        {
            L"explorer.folder_discovery",
            TuneCategory::Explorer,
            L"Skip folder type discovery",
            L"Open folders as General items without scanning every file to guess Pictures/Music templates. May change the default view of media folders.",
            true,
            false,
            true,
            { { kFolderBagsKey, L"FolderType", tune_string(L"NotSpecified"), tune_absent() } },
        },
        {
            L"system.priority",
            TuneCategory::System,
            L"Foreground CPU priority",
            L"Set Win32PrioritySeparation to 38 so foreground apps get longer CPU time slices. Requires administrator.",
            true,
            true,
            false,
            { { kPriorityKey, L"Win32PrioritySeparation", tune_dword(38), tune_dword(2) } },
        },
        {
            L"system.multimedia",
            TuneCategory::System,
            L"Multimedia & network responsiveness",
            L"Reserve less CPU for background MMCSS tasks (SystemResponsiveness 20 to 10) and lift network throttling. Requires administrator.",
            true,
            true,
            false,
            {
                { kMultimediaKey, L"SystemResponsiveness", tune_dword(10), tune_dword(20) },
                { kMultimediaKey, L"NetworkThrottlingIndex", tune_dword(0xFFFFFFFFul), tune_dword(10) },
            },
        },
        {
            L"system.power_throttling",
            TuneCategory::System,
            L"Disable Power Throttling",
            L"Stop Windows from throttling foreground/background work for power savings (PowerThrottlingOff=1). Admin; battery life may drop.",
            true,
            true,
            false,
            { { kPowerThrottlingKey, L"PowerThrottlingOff", tune_dword(1), tune_dword(0) } },
        },
        {
            L"explorer.quick_access",
            TuneCategory::Explorer,
            L"Skip Quick Access loading",
            L"Open Explorer at This PC and stop loading recent/frequent items in Quick Access. Restart Explorer after applying.",
            true,
            false,
            true,
            {
                { kExplorerAdvanced, L"LaunchTo", tune_dword(1), tune_dword(2) },
                { kExplorerAdvanced, L"ShowRecent", tune_dword(0), tune_dword(1) },
                { kExplorerAdvanced, L"ShowFrequent", tune_dword(0), tune_dword(1) },
            },
        },
        {
            L"explorer.sync_notifications",
            TuneCategory::Explorer,
            L"Disable sync provider notifications",
            L"Stop OneDrive/cloud sync providers from injecting shell notifications and extra icon work. Restart Explorer.",
            false,
            false,
            true,
            { { kExplorerAdvanced, L"ShowSyncProviderNotifications", tune_dword(0), tune_dword(1) } },
        },
        {
            L"explorer.home_gallery",
            TuneCategory::Explorer,
            L"Unpin Home and Gallery",
            L"Remove the Home and Gallery pinned entries from Explorer's navigation pane (Windows 11). Restart Explorer.",
            true,
            false,
            true,
            {
                { L"HKCU\\Software\\Classes\\CLSID\\{f874310e-b6b7-47dc-bc84-b9e6b38f5903}",
                  L"System.IsPinnedToNameSpaceTree", tune_dword(0), tune_dword(1) },
                { L"HKCU\\Software\\Classes\\CLSID\\{e88865ea-0e1c-4e20-9aa6-edcd0212c87c}",
                  L"System.IsPinnedToNameSpaceTree", tune_dword(0), tune_dword(1) },
            },
        },
        {
            L"explorer.startup_delay",
            TuneCategory::Explorer,
            L"Remove startup delay",
            L"Set StartupDelayInMSec to 0 so startup apps launch immediately after sign-in instead of waiting for Explorer.",
            false,
            false,
            false,
            { { kExplorerSerialize, L"StartupDelayInMSec", tune_dword(0), tune_dword(10000) } },
        },
        {
            L"gaming.game_mode",
            TuneCategory::Gaming,
            L"Enable Game Mode",
            L"Turn on Windows Game Mode (AutoGameModeEnabled, AllowAutoGameMode) so Windows prioritizes the active game and holds update/restart interruptions while playing.",
            false,
            false,
            false,
            {
                { kGameBarKey, L"AutoGameModeEnabled", tune_dword(1), tune_absent() },
                { kGameBarKey, L"AllowAutoGameMode", tune_dword(1), tune_absent() },
            },
        },
        {
            L"gaming.mouse_acceleration",
            TuneCategory::Gaming,
            L"Disable mouse acceleration",
            L"Turn off Enhance pointer precision (MouseSpeed, MouseThreshold1/2 = 0) so mouse movement stays 1:1 in games.",
            false,
            false,
            false,
            {
                { kMouseKey, L"MouseSpeed", tune_string(L"0"), tune_string(L"1") },
                { kMouseKey, L"MouseThreshold1", tune_string(L"0"), tune_string(L"6") },
                { kMouseKey, L"MouseThreshold2", tune_string(L"0"), tune_string(L"10") },
            },
        },
        {
            L"gaming.mmcss_games",
            TuneCategory::Gaming,
            L"Prioritize games in MMCSS",
            L"Set the Games scheduling task to Priority 6, High category and High GPU/SFIO priority. Admin.",
            true,
            true,
            false,
            {
                { kGamesTaskKey, L"GPU Priority", tune_dword(8), tune_dword(8) },
                { kGamesTaskKey, L"Priority", tune_dword(6), tune_dword(2) },
                { kGamesTaskKey, L"Scheduling Category", tune_string(L"High"), tune_string(L"Medium") },
                { kGamesTaskKey, L"SFIO Priority", tune_string(L"High"), tune_string(L"Normal") },
            },
        },
        {
            L"gaming.game_dvr",
            TuneCategory::Gaming,
            L"Disable Game DVR / App Capture",
            L"Turn off background game recording (GameDVR_Enabled, AppCaptureEnabled, AllowGameDVR=0). Admin; Game Mode stays on.",
            true,
            true,
            false,
            {
                { kGameConfigKey, L"GameDVR_Enabled", tune_dword(0), tune_dword(1) },
                { kGameDvrKey, L"AppCaptureEnabled", tune_dword(0), tune_dword(1) },
                { kGameDvrPolicyKey, L"AllowGameDVR", tune_dword(0), tune_absent() },
            },
        },
        {
            L"gaming.gpu_scheduling",
            TuneCategory::Gaming,
            L"Hardware GPU scheduling",
            L"Enable HAGS (HwSchMode=2) so the GPU manages its own VRAM scheduling. Needs a supported GPU/driver and a Windows restart. Admin.",
            true,
            true,
            false,
            { { kGraphicsKey, L"HwSchMode", tune_dword(2), tune_dword(1) } },
            true,
        },
        {
            L"services.sysmain",
            TuneCategory::Services,
            L"Disable SysMain (Superfetch)",
            L"Set SysMain to Disabled and turn prefetching off (EnablePrefetcher=0). Stops background prefetch disk activity. Admin.",
            true,
            true,
            false,
            {
                { L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SysMain", L"Start", tune_dword(4),
                  tune_dword(2), L"SysMain" },
                { kPrefetchKey, L"EnablePrefetcher", tune_dword(0), tune_dword(3) },
            },
        },
        {
            L"services.search",
            TuneCategory::Services,
            L"Disable Windows Search indexer",
            L"Set the WSearch service to Disabled. Cuts background indexing; Start menu/Explorer file search becomes slower. Admin.",
            true,
            true,
            false,
            { { L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\WSearch", L"Start", tune_dword(4),
                tune_dword(2), L"WSearch" } },
        },
        {
            L"services.telemetry",
            TuneCategory::Services,
            L"Disable telemetry service",
            L"Set DiagTrack to Disabled and AllowTelemetry=0. Reduces background telemetry activity. Admin.",
            true,
            true,
            false,
            {
                { L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\DiagTrack", L"Start", tune_dword(4),
                  tune_dword(2), L"DiagTrack" },
                { kDataCollectionKey, L"AllowTelemetry", tune_dword(0), tune_absent() },
            },
        },
        {
            L"services.delivery_optimization",
            TuneCategory::Services,
            L"Disable Delivery Optimization",
            L"Set the Dosvc service to Disabled so Windows Update P2P uploads/seeding stop. Updates still download from Microsoft. Admin.",
            true,
            true,
            false,
            { { L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\Dosvc", L"Start", tune_dword(4),
                tune_dword(2), L"Dosvc" } },
        },
        {
            L"services.background_apps",
            TuneCategory::Services,
            L"Block background Store apps",
            L"Disable background execution for Store/UWP apps (GlobalUserDisabled=1, BackgroundAppGlobalToggle=0, AppPrivacy policy=2). Admin.",
            true,
            true,
            false,
            {
                { kBackgroundKey, L"GlobalUserDisabled", tune_dword(1), tune_dword(0) },
                { kSearchPrefsKey, L"BackgroundAppGlobalToggle", tune_dword(0), tune_dword(1) },
                { kAppPrivacyKey, L"LetAppsRunInBackground", tune_dword(2), tune_absent() },
            },
        },
        {
            L"memory.kernel_cache",
            TuneCategory::MemoryDisk,
            L"Keep kernel in RAM & large cache",
            L"Set DisablePagingExecutive=1 and LargeSystemCache=1 to keep kernel code and system cache in RAM. Best with 8 GB+ RAM; restart Windows. Admin.",
            true,
            true,
            false,
            {
                { kMemoryKey, L"LargeSystemCache", tune_dword(1), tune_dword(0) },
                { kMemoryKey, L"DisablePagingExecutive", tune_dword(1), tune_dword(0) },
            },
            true,
        },
        {
            L"disk.ntfs_8dot3",
            TuneCategory::MemoryDisk,
            L"Disable 8.3 short names",
            L"Set NtfsDisable8dot3NameCreation=1 so NTFS stops creating 8.3 names for new files (faster large folders). Admin.",
            true,
            true,
            false,
            { { kFileSystemKey, L"NtfsDisable8dot3NameCreation", tune_dword(1), tune_dword(2) } },
        },
        {
            L"memory.svchost_split",
            TuneCategory::MemoryDisk,
            L"Reduce svchost splitting",
            L"Raise SvcHostSplitThresholdInKB above RAM so Windows runs fewer svchost.exe processes. Saves memory; restart Windows. Admin.",
            true,
            true,
            false,
            { { kControlKey, L"SvcHostSplitThresholdInKB", tune_dword(0xFFFFFFFFul),
                tune_dword(3670016) } },
            true,
        },
        {
            L"shutdown.fast",
            TuneCategory::MemoryDisk,
            L"Faster shutdown & hung apps",
            L"Auto-end hung tasks and shorten app/service kill timeouts (AutoEndTasks=1, HungAppTimeout=1000, WaitToKill*=2000). May drop unsaved work. Admin.",
            true,
            true,
            false,
            {
                { kDesktopKey, L"AutoEndTasks", tune_string(L"1"), tune_string(L"0") },
                { kDesktopKey, L"HungAppTimeout", tune_string(L"1000"), tune_string(L"5000") },
                { kDesktopKey, L"WaitToKillAppTimeout", tune_string(L"2000"), tune_string(L"20000") },
                { kControlKey, L"WaitToKillServiceTimeout", tune_string(L"2000"), tune_string(L"5000") },
            },
        },
    };
    return kCatalog;
}

std::vector<const TuneTweak*> tune_standard_preset()
{
    std::vector<const TuneTweak*> out;
    for (const TuneTweak& t : tune_catalog()) {
        if (!t.ops.empty())
            out.push_back(&t);
    }
    return out;
}

std::vector<const TuneTweak*> game_boost_catalog()
{
    static const wchar_t* const kIds[] = {
        L"gaming.game_mode",
        L"gaming.game_dvr",
        L"gaming.mmcss_games",
        L"gaming.mouse_acceleration",
        L"gaming.gpu_scheduling",
        L"system.power_throttling",
        L"system.multimedia",
        L"system.priority",
        L"services.background_apps",
    };
    std::vector<const TuneTweak*> out;
    for (const wchar_t* id : kIds) {
        if (const TuneTweak* t = find_tune(id))
            out.push_back(t);
    }
    return out;
}

const TuneTweak* find_tune(const std::wstring& id)
{
    for (const TuneTweak& t : tune_catalog()) {
        if (t.id == id)
            return &t;
    }
    return nullptr;
}

std::wstring tune_category_label(TuneCategory category)
{
    switch (category) {
    case TuneCategory::Explorer: return L"EXPLORER & SHELL";
    case TuneCategory::System: return L"SYSTEM RESPONSIVENESS";
    case TuneCategory::Gaming: return L"GAMING & MULTIMEDIA";
    case TuneCategory::Services: return L"SERVICES & BACKGROUND";
    case TuneCategory::MemoryDisk: return L"MEMORY, DISK & SHUTDOWN";
    }
    return L"SYSTEM";
}

bool tune_op_is_satisfied(const TuneOp& op, const TuneValue& current)
{
    return tune_values_equal(op.target, current);
}

bool tune_tweak_is_applied(const TuneTweak& tweak, const std::vector<TuneValue>& current_values)
{
    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        const TuneValue current = i < current_values.size() ? current_values[i] : tune_absent();
        if (!tune_op_is_satisfied(tweak.ops[i], current))
            return false;
    }
    return !tweak.ops.empty();
}

bool tune_tweak_is_default(const TuneTweak& tweak, const std::vector<TuneValue>& current_values)
{
    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        const TuneValue current = i < current_values.size() ? current_values[i] : tune_absent();
        if (!tune_values_equal(tweak.ops[i].default_value, current))
            return false;
    }
    return !tweak.ops.empty();
}

bool tune_ops_require_admin(const std::vector<TuneOp>& ops)
{
    for (const TuneOp& op : ops) {
        if (op.key_path.size() >= 4 && _wcsnicmp(op.key_path.c_str(), L"HKLM", 4) == 0)
            return true;
    }
    return false;
}

const TuneSavedTweak* find_saved_tweak(const std::vector<TuneSavedTweak>& saved, const std::wstring& id)
{
    for (const TuneSavedTweak& entry : saved) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

std::vector<TuneSavedTweak>& upsert_saved_tweak(std::vector<TuneSavedTweak>& saved,
                                                const TuneSavedTweak& entry)
{
    for (TuneSavedTweak& existing : saved) {
        if (existing.id == entry.id) {
            existing = entry;
            return saved;
        }
    }
    saved.push_back(entry);
    return saved;
}

bool remove_saved_tweak(std::vector<TuneSavedTweak>& saved, const std::wstring& id)
{
    auto it = std::remove_if(saved.begin(), saved.end(),
                             [&](const TuneSavedTweak& e) { return e.id == id; });
    if (it == saved.end())
        return false;
    saved.erase(it, saved.end());
    return true;
}

std::vector<const TuneTweak*> tune_restore_defaults_targets(
    const std::vector<TuneSavedTweak>& saved, const std::vector<bool>& at_default)
{
    const std::vector<TuneTweak>& catalog = tune_catalog();
    std::vector<const TuneTweak*> out;
    for (size_t n = catalog.size(); n > 0; --n) {
        const size_t i = n - 1;
        const TuneTweak& t = catalog[i];
        const bool saved_entry = find_saved_tweak(saved, t.id) != nullptr;
        const bool def = i < at_default.size() && at_default[i];
        if (saved_entry || !def)
            out.push_back(&t);
    }
    return out;
}

std::wstring tune_state_to_ini(const std::vector<TuneSavedTweak>& saved)
{
    std::wstring out = L"# LightCleaner optimize original values (v2)\n";
    for (const TuneSavedTweak& entry : saved) {
        if (entry.id.empty() || entry.originals.empty())
            continue;
        out += L"[tweak:";
        out += entry.id;
        out += L"]\n";
        const TuneTweak* tweak = find_tune(entry.id);
        for (size_t i = 0; i < entry.originals.size(); ++i) {
            const TuneValue& v = entry.originals[i];
            wchar_t kind = L'a';
            switch (v.kind) {
            case TuneValueKind::Absent: kind = L'a'; break;
            case TuneValueKind::String: kind = L's'; break;
            case TuneValueKind::Dword: kind = L'd'; break;
            case TuneValueKind::Qword: kind = L'q'; break;
            case TuneValueKind::ExpandString: kind = L'e'; break;
            case TuneValueKind::MultiString: kind = L'm'; break;
            case TuneValueKind::Binary: kind = L'b'; break;
            case TuneValueKind::None: kind = L'n'; break;
            }
            const bool key_existed =
                i < entry.keys_existed.size() ? entry.keys_existed[i] : true;
            const bool was_running =
                i < entry.service_running.size() ? entry.service_running[i] : false;
            std::wstring identity;
            if (tweak && i < tweak->ops.size())
                identity = tune_op_identity(tweak->ops[i]);
            out += L"op=" + std::to_wstring(i) + L"|" + std::wstring(1, kind) + L"|" +
                   std::to_wstring(v.number) + L"|" + std::to_wstring(v.raw_type) + L"|" +
                   escape_text(v.text) + L"|" + hex_encode(v.bytes) + L"|" +
                   escape_text(identity) + L"|" + (key_existed ? L"1" : L"0") + L"|" +
                   (was_running ? L"1" : L"0") + L"\n";
        }
    }
    return out;
}

std::vector<TuneSavedTweak> tune_state_from_ini(const std::wstring& text)
{
    std::vector<TuneSavedTweak> out;
    TuneSavedTweak* current = nullptr;
    size_t pos = 0;
    auto trim_cr = [](std::wstring s) {
        while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n'))
            s.pop_back();
        return s;
    };
    auto ensure_sizes = [](TuneSavedTweak& entry, size_t index) {
        if (entry.originals.size() <= index)
            entry.originals.resize(index + 1);
        if (entry.keys_existed.size() <= index) {
            const size_t old = entry.keys_existed.size();
            entry.keys_existed.resize(index + 1, true);
            for (size_t k = old; k < index; ++k)
                entry.keys_existed[k] = true;
        }
        if (entry.service_running.size() <= index)
            entry.service_running.resize(index + 1, false);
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
                if (!id.empty() && !find_saved_tweak(out, id)) {
                    TuneSavedTweak entry;
                    entry.id = id;
                    out.push_back(entry);
                    current = &out.back();
                }
            }
            continue;
        }
        if (!current || line.rfind(L"op=", 0) != 0)
            continue;
        const std::vector<std::wstring> f = split_pipes(line.substr(3));
        if (f.size() == 4) {
            // Legacy v1 line: index|kind|number|text
            const size_t index = static_cast<size_t>(wcstoul(f[0].c_str(), nullptr, 10));
            if (index > 63)
                continue;
            TuneValue v;
            if (f[1] == L"s") {
                v.kind = TuneValueKind::String;
                v.text = unescape_text(f[3]);
            } else if (f[1] == L"d") {
                v.kind = TuneValueKind::Dword;
                v.number = wcstoul(f[2].c_str(), nullptr, 10);
            } else if (f[1] == L"a") {
                v.kind = TuneValueKind::Absent;
            } else {
                continue;
            }
            ensure_sizes(*current, index);
            current->originals[index] = v;
            continue;
        }
        if (f.size() < 9)
            continue;
        size_t index = static_cast<size_t>(wcstoul(f[0].c_str(), nullptr, 10));
        if (index > 63)
            continue;
        TuneValue v;
        switch (f[1].empty() ? L'a' : f[1][0]) {
        case L'a': v.kind = TuneValueKind::Absent; break;
        case L's': v.kind = TuneValueKind::String; break;
        case L'd': v.kind = TuneValueKind::Dword; break;
        case L'q': v.kind = TuneValueKind::Qword; break;
        case L'e': v.kind = TuneValueKind::ExpandString; break;
        case L'm': v.kind = TuneValueKind::MultiString; break;
        case L'b': v.kind = TuneValueKind::Binary; break;
        case L'n': v.kind = TuneValueKind::None; break;
        default: continue;
        }
        v.number = wcstoull(f[2].c_str(), nullptr, 10);
        v.raw_type = static_cast<unsigned long>(wcstoul(f[3].c_str(), nullptr, 10));
        v.text = unescape_text(f[4]);
        if (!hex_decode(f[5], v.bytes))
            continue;
        const std::wstring identity = unescape_text(f[6]);
        if (!identity.empty()) {
            const TuneTweak* tweak = find_tune(current->id);
            if (tweak) {
                for (size_t j = 0; j < tweak->ops.size(); ++j) {
                    if (tune_op_identity(tweak->ops[j]) == identity) {
                        index = j;
                        break;
                    }
                }
            }
        }
        ensure_sizes(*current, index);
        current->originals[index] = v;
        current->keys_existed[index] = f[7] != L"0";
        current->service_running[index] = f[8] == L"1";
    }
    out.erase(std::remove_if(out.begin(), out.end(),
                             [](const TuneSavedTweak& e) { return e.originals.empty(); }),
              out.end());
    return out;
}

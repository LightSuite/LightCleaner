#include "util.h"
#include "scan.h"
#include "fs_clean.h"
#include "process_state.h"
#include "reg_backup.h"
#include "registry.h"

#include "../core/clean_plan.h"
#include "../core/env_expand.h"
#include "../core/exclusions.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

// Notes on design decisions:
// - File names are matched against the FileKey patterns; directories are never
//   emitted as ScanItems. REMOVESELF is implemented by pruning empty directories
//   below each concrete base directory after cleaning (the base itself stays).
// - Rule-level ExcludeKey REG entries are only applied to whole-key/value items
//   at the item level; an ExcludeKey REG matching a child of a whole-key delete
//   is not honored at finer granularity (documented limitation).
// - Registry bytes do not count toward RuleScanResult::bytes (file bytes only).
// - When a rule requires admin and the process is not elevated, scanning returns
//   early (scanned=true, ok=true, zero bytes, "Requires administrator" warning).
//   Individual HKLM registry items of a mixed rule are skipped with a warning.

namespace {

constexpr size_t kMaxItemsPerRule = 200000;
constexpr size_t kMaxExpandedDirs = 512;
constexpr size_t kMaxErrors = 50;
constexpr int kMaxWalkDepth = 64;
constexpr size_t kRecycleBatch = 256;

bool has_wildcard(const std::wstring& s)
{
    return s.find_first_of(L"*?") != std::wstring::npos;
}

// Only env tokens and device prefixes are unresolved here; wildcards are expected.
bool has_unresolved_env(const std::wstring& s)
{
    if (s.find(L'%') != std::wstring::npos) return true;
    if (s.rfind(L"\\\\?\\", 0) == 0 || s.rfind(L"\\\\.\\", 0) == 0) return true;
    return false;
}

std::wstring join_path(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty()) return name;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

HANDLE find_first_entry(const std::wstring& dir, WIN32_FIND_DATAW& fd)
{
    std::wstring spec = join_path(dir, L"*");
    std::wstring lp = to_long_path(spec);
    HANDLE h = FindFirstFileExW(lp.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER) {
        h = FindFirstFileExW(lp.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    }
    return h;
}

void add_warning(RuleScanResult& res, const std::wstring& warning)
{
    if (warning.empty()) return;
    if (std::find(res.warnings.begin(), res.warnings.end(), warning) == res.warnings.end()) {
        res.warnings.push_back(warning);
    }
}

bool is_cancelled(const std::atomic<bool>* cancel)
{
    return cancel && cancel->load();
}

// Expands a canonical directory expression that may contain wildcard path
// segments into concrete existing directories. Never traverses reparse points
// (neither wildcard segments nor plain intermediate directories).
std::vector<std::wstring> expand_dir_pattern(const std::wstring& dir, const std::atomic<bool>* cancel)
{
    std::vector<std::wstring> result;
    if (dir.empty() || has_unresolved_env(dir) || is_cancelled(cancel)) return result;

    std::wstring rest = dir;
    if (rest.rfind(L"\\\\?\\UNC\\", 0) == 0) rest = L"\\\\" + rest.substr(8);
    else if (rest.rfind(L"\\\\?\\", 0) == 0) rest = rest.substr(4);

    std::wstring base;
    size_t pos = 0;
    if (rest.rfind(L"\\\\", 0) == 0) {
        size_t p1 = rest.find(L'\\', 2);
        if (p1 == std::wstring::npos) return result;
        size_t p2 = rest.find(L'\\', p1 + 1);
        if (p2 == std::wstring::npos) {
            base = rest;
            pos = rest.size();
        } else {
            base = rest.substr(0, p2);
            pos = p2;
        }
    } else if (rest.size() >= 2 && rest[1] == L':' && iswalpha(rest[0])) {
        base = rest.substr(0, 2);
        pos = 2;
    } else if (!rest.empty() && (rest[0] == L'\\' || rest[0] == L'/')) {
        base = L"\\";
        pos = 0;
    }

    std::vector<std::wstring> comps;
    while (pos < rest.size()) {
        while (pos < rest.size() && (rest[pos] == L'\\' || rest[pos] == L'/')) ++pos;
        size_t start = pos;
        while (pos < rest.size() && rest[pos] != L'\\' && rest[pos] != L'/') ++pos;
        if (pos > start) comps.push_back(rest.substr(start, pos - start));
    }
    if (comps.size() > 32) return result;

    if (comps.empty()) {
        if (!base.empty() && dir_exists(base) && !is_reparse_point(base)) result.push_back(base);
        return result;
    }

    std::vector<std::wstring> current;
    current.push_back(base);
    for (const auto& comp : comps) {
        if (is_cancelled(cancel)) return result;
        std::vector<std::wstring> next;
        bool wc = has_wildcard(comp);
        for (const auto& parent : current) {
            if (is_cancelled(cancel)) return result;
            if (!wc) {
                std::wstring child = join_path(parent, comp);
                // Plain intermediate segments must not be junctions/symlinks
                // either: the walk never resolves through a reparse point.
                if (dir_exists(child) && !is_reparse_point(child)) next.push_back(child);
            } else {
                if (parent.empty() || !dir_exists(parent)) continue;
                WIN32_FIND_DATAW fd{};
                HANDLE h = find_first_entry(parent, fd);
                if (h == INVALID_HANDLE_VALUE) continue;
                do {
                    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                    if (!wildcard_match(comp, fd.cFileName)) continue;
                    next.push_back(join_path(parent, fd.cFileName));
                    if (next.size() >= kMaxExpandedDirs) break;
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            if (next.size() >= kMaxExpandedDirs) break;
        }
        current.swap(next);
        if (current.empty()) break;
        if (current.size() > kMaxExpandedDirs) current.resize(kMaxExpandedDirs);
    }

    for (const auto& d : current) {
        if (result.size() >= kMaxExpandedDirs) break;
        if (!dir_exists(d)) continue;
        if (is_reparse_point(d)) continue;
        result.push_back(d);
    }
    return result;
}

bool name_matches(const std::vector<std::wstring>& patterns, const std::wstring& name)
{
    for (const auto& p : patterns) {
        if (p.empty()) continue;
        if (wildcard_match(p, name)) return true;
    }
    return false;
}

struct ScanState {
    const Rule& rule;
    const std::vector<std::wstring>& user_exclusions;
    RuleScanResult& res;
    bool capped = false;
    const std::atomic<bool>* cancel = nullptr;
    bool cancelled() const { return cancel && cancel->load(); }
};

void scan_directory(ScanState& st, const std::wstring& dir, const FileKey& fk, int depth)
{
    if (st.capped || st.cancelled() || depth > kMaxWalkDepth) return;

    WIN32_FIND_DATAW fd{};
    HANDLE h = find_first_entry(dir, fd);
    if (h == INVALID_HANDLE_VALUE) return;

    std::vector<std::wstring> subdirs;
    do {
        if (st.capped || st.cancelled()) break;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        const DWORD attrs = fd.dwFileAttributes;
        if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) continue; // never follow links
            if (fk.recurse || fk.remove_self) subdirs.push_back(fd.cFileName);
            continue;
        }
        if (!name_matches(fk.patterns, fd.cFileName)) continue;
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            st.res.skipped++;
            continue;
        }
        std::wstring full = join_path(dir, fd.cFileName);
        if (rule_excludes_path(st.rule, full) || user_excludes_path(st.user_exclusions, full) ||
            user_excludes_path(st.user_exclusions, dir)) {
            st.res.skipped++;
            continue;
        }
        if ((attrs & FILE_ATTRIBUTE_SYSTEM) && !st.rule.allow_system) {
            st.res.skipped++;
            continue;
        }
        if (st.res.items.size() >= kMaxItemsPerRule) {
            st.capped = true;
            break;
        }
        unsigned long long size =
            (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        ScanItem item;
        item.kind = ScanItem::Kind::File;
        item.path = full;
        item.size = size;
        item.selected = true;
        st.res.items.push_back(std::move(item));
        st.res.bytes += size;
        st.res.file_count++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    for (const auto& sub : subdirs) {
        if (st.capped) break;
        scan_directory(st, join_path(dir, sub), fk, depth + 1);
    }
}

// Probe whether a failed delete is due to the file being in use / access denied
// (counted as skipped) rather than a hard failure.
bool deletion_blocked_by_sharing(const std::wstring& path)
{
    std::wstring lp = to_long_path(path);
    HANDLE h = CreateFileW(lp.c_str(), DELETE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return false;
    }
    DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return false;
    return e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_ACCESS_DENIED;
}

void push_error(RuleCleanResult& res, const std::wstring& message)
{
    if (res.errors.size() < kMaxErrors) res.errors.push_back(message);
}

std::wstring sanitize_stem(const std::wstring& stem)
{
    std::wstring out;
    for (wchar_t ch : stem) {
        bool keep = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
                    (ch >= L'0' && ch <= L'9') || ch == L'_' || ch == L'-';
        out.push_back(keep ? ch : L'_');
    }
    if (out.size() > 80) out.resize(80);
    if (out.empty()) return L"key";
    return out;
}

struct PendingRecycle {
    std::wstring path;
    unsigned long long size = 0;
    bool is_dir = false;
};

void flush_recycle(std::vector<PendingRecycle>& batch, RuleCleanResult& res)
{
    if (batch.empty()) return;
    std::vector<std::wstring> paths;
    paths.reserve(batch.size());
    for (const auto& b : batch) paths.push_back(b.path);
    std::wstring recycle_err;
    fs_recycle_paths(nullptr, paths, recycle_err);
    for (const auto& b : batch) {
        if (!file_or_dir_exists(b.path)) {
            res.cleaned++;
            res.bytes += b.size;
            continue;
        }
        // Never escalate a failed Recycle Bin operation to permanent deletion:
        // report the item instead so recoverable data is not silently destroyed.
        if (deletion_blocked_by_sharing(b.path)) {
            res.skipped++;
        } else {
            res.failed++;
            push_error(res, !recycle_err.empty() ? recycle_err
                                                 : (L"Could not move to the Recycle Bin: " + b.path));
        }
    }
    batch.clear();
}

} // namespace

RuleScanResult scan_rule(const Rule& rule, const std::vector<std::wstring>& user_exclusions,
                         const std::atomic<bool>* cancel)
{
    RuleScanResult res;
    const bool elevated = is_user_elevated();

    ScanState st{rule, user_exclusions, res};
    st.cancel = cancel;

    // --- File keys ---------------------------------------------------------
    // Admin gating is per target, not per rule: mixed rules (for example
    // crash dumps in %LocalAppData% plus %WinDir%) still clean their
    // user-writable targets without elevation and skip the machine-wide ones.
    for (const auto& fk : rule.file_keys) {
        if (st.capped || st.cancelled()) break;
        std::wstring expanded = expand_env_vars(fk.dir);
        std::wstring canonical = canonicalize_path(expanded);
        std::vector<std::wstring> dirs = expand_dir_pattern(canonical, cancel);
        for (const auto& dir : dirs) {
            if (st.capped || st.cancelled()) break;
            std::wstring reason = delete_target_block_reason(dir, rule.allow_shallow, rule.allow_system);
            if (!reason.empty()) {
                add_warning(res, L"Blocked target " + dir + L": " + reason);
                res.skipped++;
                continue;
            }
            if (!elevated && path_requires_admin(dir)) {
                add_warning(res, L"Requires administrator");
                res.skipped++;
                continue;
            }
            scan_directory(st, dir, fk, 0);
        }
    }

    // --- Registry keys -----------------------------------------------------
    for (const auto& rk : rule.reg_keys) {
        if (st.capped || st.cancelled()) break;
        std::wstring key_path = rk.path;
        std::wstring value_name = rk.value;
        bool value_only = rk.value_only;
        size_t bar = key_path.find(L'|');
        if (bar != std::wstring::npos) {
            if (!value_only) {
                value_name = key_path.substr(bar + 1);
                value_only = true;
            }
            key_path = key_path.substr(0, bar);
        }
        key_path = trim_ws(key_path);
        if (key_path.empty()) {
            res.skipped++;
            continue;
        }

        std::wstring reason = registry_target_block_reason(key_path);
        if (!reason.empty()) {
            add_warning(res, L"Blocked target " + key_path + L": " + reason);
            res.skipped++;
            continue;
        }
        if (rule_excludes_reg(rule, key_path, value_name, value_only) ||
            user_excludes_reg(user_exclusions, key_path, value_name, value_only)) {
            res.skipped++;
            continue;
        }

        HKEY hive = nullptr;
        std::wstring sub;
        if (!reg_split_path(key_path, &hive, &sub)) {
            res.skipped++;
            continue;
        }
        if (hive != HKEY_CURRENT_USER && !elevated) {
            // HKLM, HKCR, HKU and HKCC writes need administrator rights.
            add_warning(res, L"Requires administrator");
            res.skipped++;
            continue;
        }

        if (value_only) {
            if (!reg_value_exists(key_path, value_name)) continue;
            if (res.items.size() >= kMaxItemsPerRule) {
                st.capped = true;
                break;
            }
            ScanItem item;
            item.kind = ScanItem::Kind::RegValue;
            item.path = key_path;
            item.value = value_name;
            item.size = 0;
            item.selected = true;
            res.items.push_back(std::move(item));
            res.reg_count++;
        } else {
            if (!reg_key_exists(key_path)) continue;
            if (res.items.size() >= kMaxItemsPerRule) {
                st.capped = true;
                break;
            }
            size_t keys = 0;
            size_t values = 0;
            reg_count_tree(key_path, keys, values);
            ScanItem item;
            item.kind = ScanItem::Kind::RegKey;
            item.path = key_path;
            item.size = 0;
            item.selected = true;
            res.items.push_back(std::move(item));
            res.reg_count += std::max<size_t>(1, keys + values);
        }
    }

    if (st.capped) add_warning(res, L"Item limit reached; scan truncated");
    res.scanned = true;
    res.ok = true;
    return res;
}

RuleCleanResult clean_rule(const Rule& rule, const RuleScanResult& scan, bool recycle_files,
                           const std::wstring& backup_dir, std::atomic<size_t>* progress)
{
    RuleCleanResult res;
    const bool elevated = is_user_elevated();

    // Never touch browser profile data while that browser is running: removing
    // its cache/service-worker files under a live process leaves open sites
    // unstyled or broken until a manual reload. Manual cleaning closes the
    // browser first (with confirmation); Boost, schedules and auto-clean simply
    // skip these rules while the browser is open.
    if (rule_blocked_by_running_browser(rule, any_process_running)) {
        for (const auto& item : scan.items)
            if (item.selected) res.skipped++;
        return res;
    }

    const bool use_recycle =
        recycle_files && (rule.risk == RiskClass::Privacy || rule.risk == RiskClass::Aggressive);
    const std::wstring stem_base = sanitize_stem(rule.id);
    int reg_counter = 0;
    std::vector<PendingRecycle> batch;

    for (const auto& item : scan.items) {
        if (!item.selected) continue;
        // Counts every processed item (including skipped/continue paths) when
        // the loop iteration ends, for live UI progress inside large rules.
        struct ItemTick {
            std::atomic<size_t>* counter;
            ~ItemTick()
            {
                if (counter)
                    counter->fetch_add(1, std::memory_order_relaxed);
            }
        } item_tick{progress};

        if (item.kind == ScanItem::Kind::File || item.kind == ScanItem::Kind::Dir) {
            const bool is_dir = item.kind == ScanItem::Kind::Dir;
            // Re-check the wall at clean time: a fabricated/stale ScanItem must
            // not bypass delete_target_block_reason (DEV sandbox + denylist).
            if (!delete_target_block_reason(item.path, rule.allow_shallow, rule.allow_system).empty()) {
                res.skipped++;
                continue;
            }
            if (!elevated && path_requires_admin(item.path)) {
                res.skipped++;
                continue;
            }
            if (use_recycle) {
                PendingRecycle p;
                p.path = item.path;
                p.size = item.size;
                p.is_dir = is_dir;
                batch.push_back(std::move(p));
                if (batch.size() >= kRecycleBatch) flush_recycle(batch, res);
                continue;
            }
            std::wstring err;
            bool ok = is_dir ? fs_remove_empty_dir(item.path, err) : fs_delete_file(item.path, err);
            if (ok) {
                res.cleaned++;
                res.bytes += item.size;
            } else if (deletion_blocked_by_sharing(item.path)) {
                res.skipped++;
            } else {
                res.failed++;
                push_error(res, err.empty() ? (L"Failed to delete " + item.path) : err);
            }
            continue;
        }

        if (item.kind == ScanItem::Kind::RegValue || item.kind == ScanItem::Kind::RegKey) {
            // Re-check the wall at clean time.
            if (!registry_target_block_reason(item.path).empty()) {
                res.skipped++;
                continue;
            }
            if (!elevated && reg_path_requires_admin(item.path)) {
                res.skipped++;
                continue;
            }
        }

        if (item.kind == ScanItem::Kind::RegValue) {
            if (!backup_dir.empty()) {
                std::wstring stem = stem_base + L"_" + std::to_wstring(++reg_counter);
                std::wstring berr;
                std::wstring written =
                    reg_backup_export_value(item.path, item.value, backup_dir, stem, berr);
                if (written.empty()) {
                    res.skipped++;
                    push_error(res, L"Registry backup failed: " +
                                        (berr.empty() ? (stem + L": unknown error") : berr));
                    continue;
                }
            }
            if (reg_delete_value(item.path, item.value)) {
                res.cleaned++;
            } else if (!reg_value_exists(item.path, item.value)) {
                res.cleaned++;
            } else {
                res.failed++;
                push_error(res, L"Failed to delete registry value " + item.path +
                                    (item.value.empty() ? L" (default)" : (L"\\" + item.value)));
            }
            continue;
        }

        if (item.kind == ScanItem::Kind::RegKey) {
            if (!backup_dir.empty()) {
                std::wstring stem = stem_base + L"_" + std::to_wstring(++reg_counter);
                std::wstring berr;
                std::wstring written = reg_backup_export_key(item.path, backup_dir, stem, berr);
                if (written.empty()) {
                    res.skipped++;
                    push_error(res, L"Registry backup failed: " +
                                        (berr.empty() ? (stem + L": unknown error") : berr));
                    continue;
                }
            }
            if (reg_delete_key_tree(item.path)) {
                res.cleaned++;
            } else if (!reg_key_exists(item.path)) {
                res.cleaned++;
            } else {
                res.failed++;
                push_error(res, L"Failed to delete registry key " + item.path);
            }
            continue;
        }
    }
    flush_recycle(batch, res);

    // REMOVESELF: prune empty subdirectories below each concrete base dir.
    // The base directory itself is never removed.
    for (const auto& fk : rule.file_keys) {
        if (!fk.remove_self) continue;
        std::wstring expanded = expand_env_vars(fk.dir);
        std::wstring canonical = canonicalize_path(expanded);
        for (const auto& dir : expand_dir_pattern(canonical, nullptr)) {
            if (!delete_target_block_reason(dir, rule.allow_shallow, rule.allow_system).empty()) {
                continue;
            }
            fs_prune_empty_dirs(dir);
        }
    }
    return res;
}

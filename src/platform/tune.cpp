#include "tune.h"

#include "registry.h"
#include "storage.h"
#include "util.h"

#include <cstring>
#include <winsvc.h>

namespace {

std::wstring join_path(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\' || a.back() == L'/')
        return a + b;
    return a + L"\\" + b;
}

std::wstring state_path()
{
    return join_path(storage_root(), L"tune_state.ini");
}

std::wstring decode_utf16(const std::vector<unsigned char>& data)
{
    const size_t chars = data.size() / sizeof(wchar_t);
    std::wstring out;
    out.reserve(chars);
    for (size_t i = 0; i < chars; ++i) {
        wchar_t ch = 0;
        std::memcpy(&ch, data.data() + i * sizeof(wchar_t), sizeof(wchar_t));
        if (ch == L'\0')
            break;
        out.push_back(ch);
    }
    return out;
}

std::vector<unsigned char> encode_utf16(const std::wstring& text)
{
    std::vector<unsigned char> out((text.size() + 1) * sizeof(wchar_t));
    if (!text.empty())
        std::memcpy(out.data(), text.data(), text.size() * sizeof(wchar_t));
    return out;
}

DWORD kind_to_reg_type(TuneValueKind kind)
{
    switch (kind) {
    case TuneValueKind::String: return REG_SZ;
    case TuneValueKind::ExpandString: return REG_EXPAND_SZ;
    case TuneValueKind::Dword: return REG_DWORD;
    case TuneValueKind::Qword: return REG_QWORD;
    case TuneValueKind::MultiString: return REG_MULTI_SZ;
    case TuneValueKind::Binary: return REG_BINARY;
    case TuneValueKind::None: return REG_NONE;
    case TuneValueKind::Absent: return REG_NONE;
    }
    return REG_NONE;
}

bool value_to_raw(const TuneValue& value, DWORD& type_out, std::vector<unsigned char>& data_out)
{
    data_out.clear();
    if (value.kind == TuneValueKind::Absent)
        return false;
    type_out = value.raw_type ? value.raw_type : kind_to_reg_type(value.kind);
    switch (value.kind) {
    case TuneValueKind::String:
    case TuneValueKind::ExpandString:
        if (!value.bytes.empty())
            data_out = value.bytes;
        else
            data_out = encode_utf16(value.text);
        return true;
    case TuneValueKind::Dword: {
        if (value.bytes.size() == sizeof(DWORD)) {
            data_out = value.bytes;
        } else {
            const DWORD v = static_cast<DWORD>(value.number);
            data_out.resize(sizeof(DWORD));
            std::memcpy(data_out.data(), &v, sizeof(DWORD));
        }
        return true;
    }
    case TuneValueKind::Qword: {
        if (value.bytes.size() == sizeof(unsigned long long)) {
            data_out = value.bytes;
        } else {
            const unsigned long long v = value.number;
            data_out.resize(sizeof(unsigned long long));
            std::memcpy(data_out.data(), &v, sizeof(unsigned long long));
        }
        return true;
    }
    case TuneValueKind::MultiString:
    case TuneValueKind::Binary:
    case TuneValueKind::None:
        data_out = value.bytes;
        return true;
    case TuneValueKind::Absent:
        return false;
    }
    return false;
}

bool service_read_state(const std::wstring& name, bool& exists, DWORD& start_out, bool& running_out)
{
    exists = false;
    start_out = 0;
    running_out = false;
    SC_HANDLE mgr = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!mgr)
        return false;
    SC_HANDLE svc = OpenServiceW(mgr, name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS);
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(mgr);
        return err == ERROR_SERVICE_DOES_NOT_EXIST;
    }
    exists = true;
    std::vector<BYTE> buf(4096);
    DWORD needed = 0;
    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
    bool ok = QueryServiceConfigW(svc, cfg, static_cast<DWORD>(buf.size()), &needed) != FALSE;
    if (!ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER && needed > buf.size()) {
        buf.resize(needed);
        cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
        ok = QueryServiceConfigW(svc, cfg, static_cast<DWORD>(buf.size()), &needed) != FALSE;
    }
    if (ok)
        start_out = cfg->dwStartType;
    SERVICE_STATUS_PROCESS ssp{};
    DWORD ssp_needed = 0;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp),
                             sizeof(ssp), &ssp_needed))
        running_out = ssp.dwCurrentState == SERVICE_RUNNING;
    CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return true;
}

bool service_write_start(const std::wstring& name, DWORD start_type, bool start_if_running,
                         std::wstring& error)
{
    SC_HANDLE mgr = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!mgr) {
        error = L"Could not open Service Control Manager: " + format_win_error(GetLastError());
        return false;
    }
    SC_HANDLE svc = OpenServiceW(mgr, name.c_str(),
                                 SERVICE_CHANGE_CONFIG | SERVICE_STOP | SERVICE_START |
                                     SERVICE_QUERY_STATUS);
    if (!svc) {
        error = L"Could not open service " + name + L": " + format_win_error(GetLastError());
        CloseServiceHandle(mgr);
        return false;
    }
    bool ok = ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, start_type, SERVICE_NO_CHANGE, nullptr,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != FALSE;
    if (!ok)
        error = L"Could not change service " + name + L": " + format_win_error(GetLastError());
    if (ok) {
        if (start_type == SERVICE_DISABLED) {
            SERVICE_STATUS status{};
            if (ControlService(svc, SERVICE_CONTROL_STOP, &status)) {
                for (int i = 0; i < 50; ++i) {
                    SERVICE_STATUS_PROCESS ssp{};
                    DWORD needed = 0;
                    if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
                                              reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed))
                        break;
                    if (ssp.dwCurrentState == SERVICE_STOPPED)
                        break;
                    Sleep(100);
                }
            }
        } else if (start_if_running) {
            StartServiceW(svc, 0, nullptr); // best effort; already-running is success
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return ok;
}

bool needs_admin(const TuneTweak& tweak)
{
    return tweak.requires_admin || tune_ops_require_admin(tweak.ops);
}

} // namespace

bool tune_service_state(const std::wstring& name, bool& exists, unsigned long& start_type,
                        bool& running)
{
    bool ex = false;
    DWORD st = 0;
    bool run = false;
    if (!service_read_state(name, ex, st, run)) {
        exists = false;
        start_type = 0;
        running = false;
        return false;
    }
    exists = ex;
    start_type = st;
    running = run;
    return true;
}

bool tune_write_tune_value(const TuneOp& op, const TuneValue& value,
                           bool start_service_if_was_running, std::wstring& error)
{
    error.clear();
    if (!op.service_name.empty()) {
        if (value.kind != TuneValueKind::Dword) {
            error = L"Invalid service start type.";
            return false;
        }
        return service_write_start(op.service_name, static_cast<DWORD>(value.number),
                                   start_service_if_was_running, error);
    }
    if (value.kind == TuneValueKind::Absent) {
        if (reg_value_exists(op.key_path, op.value_name))
            reg_delete_value(op.key_path, op.value_name);
        if (reg_value_exists(op.key_path, op.value_name)) {
            error = L"Could not remove " + op.value_name + L".";
            return false;
        }
        return true;
    }
    DWORD type = 0;
    std::vector<unsigned char> data;
    if (!value_to_raw(value, type, data)) {
        error = L"Unsupported value type.";
        return false;
    }
    if (!reg_write_raw(op.key_path, op.value_name, type, data)) {
        error = L"Could not write " + op.value_name + L".";
        return false;
    }
    return true;
}

TuneValue tune_read_reg_value(const TuneOp& op)
{
    if (!op.service_name.empty()) {
        bool exists = false;
        unsigned long start = 0;
        bool running = false;
        tune_service_state(op.service_name, exists, start, running);
        return exists ? tune_dword(start) : tune_absent();
    }
    DWORD type = 0;
    std::vector<unsigned char> data;
    bool exists = false;
    if (!reg_read_raw(op.key_path, op.value_name, type, data, exists) || !exists)
        return tune_absent();
    TuneValue v;
    v.raw_type = type;
    v.bytes = data;
    switch (type) {
    case REG_SZ:
        v.kind = TuneValueKind::String;
        v.text = decode_utf16(data);
        break;
    case REG_EXPAND_SZ:
        v.kind = TuneValueKind::ExpandString;
        v.text = decode_utf16(data);
        break;
    case REG_DWORD: {
        v.kind = TuneValueKind::Dword;
        DWORD n = 0;
        if (data.size() >= sizeof(DWORD))
            std::memcpy(&n, data.data(), sizeof(DWORD));
        v.number = n;
        break;
    }
    case REG_QWORD: {
        v.kind = TuneValueKind::Qword;
        unsigned long long n = 0;
        if (data.size() >= sizeof(unsigned long long))
            std::memcpy(&n, data.data(), sizeof(unsigned long long));
        v.number = n;
        break;
    }
    case REG_MULTI_SZ:
        v.kind = TuneValueKind::MultiString;
        break;
    case REG_NONE:
        v.kind = TuneValueKind::None;
        break;
    case REG_BINARY:
    default:
        v.kind = TuneValueKind::Binary;
        break;
    }
    return v;
}

void tune_read_all(const TuneTweak& tweak, std::vector<TuneValue>& out)
{
    out.clear();
    out.reserve(tweak.ops.size());
    for (const TuneOp& op : tweak.ops)
        out.push_back(tune_read_reg_value(op));
}

bool tune_apply(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                bool persist_state)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (needs_admin(tweak) && !is_user_elevated()) {
        error = L"Run LightCleaner as administrator to use this tweak.";
        return false;
    }
    if (tweak.ops.empty()) {
        error = L"Empty tweak.";
        return false;
    }

    std::vector<TuneValue> originals;
    std::vector<bool> keys_existed;
    std::vector<bool> service_running;
    originals.reserve(tweak.ops.size());
    keys_existed.reserve(tweak.ops.size());
    service_running.reserve(tweak.ops.size());
    for (const TuneOp& op : tweak.ops) {
        originals.push_back(tune_read_reg_value(op));
        if (!op.service_name.empty()) {
            bool exists = false;
            unsigned long start = 0;
            bool running = false;
            tune_service_state(op.service_name, exists, start, running);
            keys_existed.push_back(true);
            service_running.push_back(running);
        } else {
            keys_existed.push_back(reg_key_exists(op.key_path));
            service_running.push_back(false);
        }
    }

    const bool existing = find_saved_tweak(saved, tweak.id) != nullptr;
    std::vector<TuneSavedTweak> candidate = saved;
    if (!existing) {
        TuneSavedTweak entry;
        entry.id = tweak.id;
        entry.originals = originals;
        entry.keys_existed = keys_existed;
        entry.service_running = service_running;
        upsert_saved_tweak(candidate, entry);
    }
    // Write-ahead: the restore record must be on disk before any mutation.
    if (persist_state && !tune_state_save(candidate)) {
        error = L"Could not save the restore record; nothing was changed.";
        return false;
    }

    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        if (!tune_write_tune_value(tweak.ops[i], tweak.ops[i].target, false, error)) {
            for (size_t j = 0; j < i; ++j) {
                std::wstring ignored;
                const bool start = !tweak.ops[j].service_name.empty() && service_running[j];
                tune_write_tune_value(tweak.ops[j], originals[j], start, ignored);
                if (tweak.ops[j].service_name.empty() &&
                    originals[j].kind == TuneValueKind::Absent && !keys_existed[j])
                    reg_delete_key_if_empty(tweak.ops[j].key_path);
            }
            if (persist_state)
                tune_state_save(saved);
            return false;
        }
    }
    saved = candidate;
    return true;
}

bool tune_revert(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                 bool persist_state)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (needs_admin(tweak) && !is_user_elevated()) {
        error = L"Run LightCleaner as administrator to use this tweak.";
        return false;
    }
    const TuneSavedTweak* entry = find_saved_tweak(saved, tweak.id);
    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        const TuneOp& op = tweak.ops[i];
        TuneValue original = op.default_value;
        bool existed_key = true;
        bool start_service = false;
        if (entry && i < entry->originals.size())
            original = entry->originals[i];
        if (entry && i < entry->keys_existed.size())
            existed_key = entry->keys_existed[i];
        if (entry && i < entry->service_running.size())
            start_service = entry->service_running[i];
        else if (!op.service_name.empty() && original.kind == TuneValueKind::Dword &&
                 original.number == SERVICE_AUTO_START)
            start_service = true;
        if (!tune_write_tune_value(op, original, start_service, error))
            return false;
        if (op.service_name.empty() && original.kind == TuneValueKind::Absent && !existed_key)
            reg_delete_key_if_empty(op.key_path);
    }
    if (entry) {
        remove_saved_tweak(saved, tweak.id);
        if (persist_state && !tune_state_save(saved)) {
            error = L"Reverted, but could not update the restore record.";
            return false;
        }
    }
    return true;
}

void tune_state_load(std::vector<TuneSavedTweak>& out)
{
    out.clear();
    const std::wstring path = state_path();
    std::wstring text;
    if (read_text_file(path, text)) {
        out = tune_state_from_ini(text);
        if (!out.empty() || text.find(L"[tweak:") == std::wstring::npos)
            return;
    }
    std::wstring backup;
    if (read_text_file(path + L".bak", backup))
        out = tune_state_from_ini(backup);
}

bool tune_state_save(const std::vector<TuneSavedTweak>& saved)
{
    const std::wstring path = state_path();
    std::wstring old;
    if (read_text_file(path, old))
        write_text_file_atomic(path + L".bak", old);
    return write_text_file_atomic(path, tune_state_to_ini(saved));
}

#include "system_tasks.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <taskschd.h>

#include <cstdio>
#include <vector>

#include "util.h"

namespace {

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr()
    {
        if (p)
            p->Release();
    }
    T* operator->() const { return p; }
    T** operator&() { return &p; }
};

struct Bstr {
    BSTR p = nullptr;
    explicit Bstr(const std::wstring& s)
        : p(SysAllocStringLen(s.data(), static_cast<UINT>(s.size())))
    {
    }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr()
    {
        if (p)
            SysFreeString(p);
    }
    operator BSTR() const { return p; }
    bool valid() const { return p != nullptr; }
};

std::wstring hr_text(HRESULT hr)
{
    wchar_t buf[32] = {};
    swprintf(buf, 32, L"0x%08lX", static_cast<unsigned long>(hr));
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        const DWORD code = HRESULT_CODE(hr);
        if (code != 0)
            return format_win_error(code);
    }
    return buf;
}

bool split_task_path(const std::wstring& path, std::wstring& folder, std::wstring& name)
{
    if (path.size() < 2 || path.front() != L'\\')
        return false;
    const size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos || (slash == 0 && path.size() == 1))
        return false;
    name = path.substr(slash + 1);
    if (name.empty())
        return false;
    folder = slash == 0 ? std::wstring(L"\\") : path.substr(0, slash);
    return true;
}

bool connect(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& root, std::wstring& error)
{
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_ITaskService, reinterpret_cast<void**>(&service.p));
    if (FAILED(hr) || !service.p) {
        error = L"Could not connect to Task Scheduler: " + hr_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        error = L"Could not connect to Task Scheduler: " + hr_text(hr);
        return false;
    }
    Bstr root_path(L"\\");
    if (!root_path.valid()) {
        error = L"Out of memory.";
        return false;
    }
    hr = service->GetFolder(root_path, &root.p);
    if (FAILED(hr) || !root.p) {
        error = L"Could not open Task Scheduler root: " + hr_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    return true;
}

bool open_task(const std::wstring& path, ComPtr<ITaskFolder>& folder, ComPtr<IRegisteredTask>& task,
               std::wstring& folder_path, std::wstring& task_name, bool& missing, std::wstring& error)
{
    missing = false;
    if (!split_task_path(path, folder_path, task_name)) {
        error = L"Invalid task path.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root;
    if (!connect(service, root, error))
        return false;
    Bstr folder_bstr(folder_path);
    if (!folder_bstr.valid()) {
        error = L"Out of memory.";
        return false;
    }
    HRESULT hr = root->GetFolder(folder_bstr, &folder.p);
    if (FAILED(hr) || !folder.p) {
        if (HRESULT_FACILITY(hr) == FACILITY_WIN32 &&
            (HRESULT_CODE(hr) == ERROR_FILE_NOT_FOUND || HRESULT_CODE(hr) == ERROR_PATH_NOT_FOUND)) {
            missing = true;
            return true;
        }
        error = L"Could not open task folder: " + hr_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    Bstr name_bstr(task_name);
    if (!name_bstr.valid()) {
        error = L"Out of memory.";
        return false;
    }
    hr = folder->GetTask(name_bstr, &task.p);
    if (FAILED(hr) || !task.p) {
        if (HRESULT_FACILITY(hr) == FACILITY_WIN32 &&
            (HRESULT_CODE(hr) == ERROR_FILE_NOT_FOUND || HRESULT_CODE(hr) == ERROR_PATH_NOT_FOUND)) {
            missing = true;
            return true;
        }
        error = L"Could not open task: " + hr_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    return true;
}

} // namespace

bool system_task_query(const std::wstring& path, SystemTaskInfo& info)
{
    info = SystemTaskInfo{};
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    std::wstring folder_path, task_name, error;
    bool missing = false;
    if (!open_task(path, folder, task, folder_path, task_name, missing, error)) {
        info.exists = false;
        return false;
    }
    if (missing)
        return true;
    info.exists = true;
    VARIANT_BOOL enabled = VARIANT_TRUE;
    if (SUCCEEDED(task->get_Enabled(&enabled)))
        info.enabled = enabled != VARIANT_FALSE;
    return true;
}

bool system_task_set_enabled(const std::wstring& path, bool enabled, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (!is_user_elevated()) {
        error = L"Run LightCleaner as administrator to change scheduled tasks.";
        return false;
    }
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    std::wstring folder_path, task_name;
    bool missing = false;
    if (!open_task(path, folder, task, folder_path, task_name, missing, error))
        return false;
    if (missing) {
        error = L"Task not found: " + path;
        return false;
    }
    const HRESULT hr = task->put_Enabled(enabled ? VARIANT_TRUE : VARIANT_FALSE);
    if (FAILED(hr)) {
        error = L"Could not update task: " + hr_text(hr);
        return false;
    }
    return true;
}

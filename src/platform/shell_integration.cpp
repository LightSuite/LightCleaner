#include "shell_integration.h"

#include <objbase.h>
#include <initguid.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <vector>

#include "util.h"

namespace {

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

std::wstring join_path(const std::wstring& dir, const std::wstring& leaf)
{
    if (dir.empty())
        return leaf;
    if (dir.back() == L'\\')
        return dir + leaf;
    return dir + L"\\" + leaf;
}

} // namespace

std::wstring desktop_shortcut_path()
{
    std::wstring dir = known_folder(FOLDERID_Desktop);
    if (dir.empty())
        dir = desktop_dir();
    return join_path(dir, L"LightCleaner.lnk");
}

std::wstring start_menu_shortcut_path()
{
    std::wstring dir = known_folder(FOLDERID_Programs);
    if (dir.empty())
        dir = start_menu_programs_dir();
    return join_path(dir, L"LightCleaner.lnk");
}

bool create_shell_link(const std::wstring& lnk_path, const std::wstring& target, const std::wstring& args,
                       const std::wstring& working_dir, const std::wstring& description,
                       const std::wstring& icon_path, int icon_index)
{
    if (lc_dev_mode())
        return false;
    if (lnk_path.empty() || target.empty())
        return false;
    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                  reinterpret_cast<void**>(&link));
    if (FAILED(hr) || !link)
        return false;
    link->SetPath(target.c_str());
    if (!args.empty())
        link->SetArguments(args.c_str());
    if (!working_dir.empty())
        link->SetWorkingDirectory(working_dir.c_str());
    if (!description.empty())
        link->SetDescription(description.c_str());
    if (!icon_path.empty())
        link->SetIconLocation(icon_path.c_str(), icon_index);
    IPersistFile* file = nullptr;
    hr = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file));
    bool ok = false;
    if (SUCCEEDED(hr) && file) {
        // Ensure the parent folder exists (Start Menu > Programs does).
        size_t slash = lnk_path.find_last_of(L'\\');
        if (slash != std::wstring::npos)
            ensure_directory(lnk_path.substr(0, slash));
        ok = SUCCEEDED(file->Save(lnk_path.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool delete_shortcut(const std::wstring& lnk_path)
{
    if (lc_dev_mode())
        return false;
    if (lnk_path.empty())
        return true;
    if (DeleteFileW(lnk_path.c_str()))
        return true;
    return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
}

bool desktop_shortcut_exists()
{
    return file_exists(desktop_shortcut_path());
}

bool start_menu_shortcut_exists()
{
    return file_exists(start_menu_shortcut_path());
}

bool create_app_shortcuts()
{
    if (lc_dev_mode())
        return false;
    const std::wstring exe = exe_path();
    if (exe.empty())
        return false;
    const std::wstring dir = exe_dir();
    const bool a = create_shell_link(desktop_shortcut_path(), exe, L"", dir,
                                     L"LightCleaner - safe, fast Windows cleaner", exe, 0);
    const bool b = create_shell_link(start_menu_shortcut_path(), exe, L"", dir,
                                     L"LightCleaner - safe, fast Windows cleaner", exe, 0);
    return a && b;
}

bool remove_app_shortcuts()
{
    if (lc_dev_mode())
        return false;
    const bool a = delete_shortcut(desktop_shortcut_path());
    const bool b = delete_shortcut(start_menu_shortcut_path());
    return a && b;
}

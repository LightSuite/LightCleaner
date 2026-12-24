#include "startup_logic.h"

namespace {

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n'))
        ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n'))
        --b;
    return s.substr(a, b - a);
}

std::wstring lower_copy(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

} // namespace

bool startup_approval_enabled(const std::vector<unsigned char>& bytes)
{
    if (bytes.empty())
        return true;
    if (bytes[0] == 0x03)
        return false;
    return true;
}

std::vector<unsigned char> startup_approval_bytes(bool enabled)
{
    std::vector<unsigned char> bytes(12, 0);
    bytes[0] = enabled ? 0x02 : 0x03;
    return bytes;
}

std::wstring startup_command_exe(const std::wstring& command)
{
    const std::wstring trimmed = trim_copy(command);
    if (trimmed.empty())
        return std::wstring();
    if (trimmed.front() == L'"') {
        const size_t end = trimmed.find(L'"', 1);
        if (end == std::wstring::npos)
            return trim_copy(trimmed.substr(1));
        return trim_copy(trimmed.substr(1, end - 1));
    }
    const size_t sp = trimmed.find_first_of(L" \t");
    if (sp == std::wstring::npos)
        return trimmed;
    return trim_copy(trimmed.substr(0, sp));
}

bool startup_location_is_machine(const std::wstring& location)
{
    const std::wstring low = lower_copy(location);
    return low.find(L"hklm") != std::wstring::npos || low.find(L"common") != std::wstring::npos;
}

int startup_location_order(const std::wstring& location)
{
    const std::wstring low = lower_copy(trim_copy(location));
    if (low.find(L"hkcu") != std::wstring::npos) {
        if (low.find(L"runonce") != std::wstring::npos)
            return 1;
        if (low.find(L"run") != std::wstring::npos)
            return 0;
    }
    if (low.find(L"hklm") != std::wstring::npos) {
        if (low.find(L"runonce") != std::wstring::npos)
            return low.find(L"32") != std::wstring::npos ? 5 : 3;
        if (low.find(L"run") != std::wstring::npos)
            return low.find(L"32") != std::wstring::npos ? 4 : 2;
    }
    if (low.find(L"startup folder") != std::wstring::npos) {
        if (low.find(L"common") != std::wstring::npos)
            return 7;
        return 6;
    }
    if (low.find(L"common") != std::wstring::npos && low.find(L"startup") != std::wstring::npos)
        return 7;
    return 8;
}

std::wstring make_startup_id(const std::wstring& location, const std::wstring& reg_key,
                             const std::wstring& reg_value, const std::wstring& file_path)
{
    const std::wstring parts[4] = {location, reg_key, reg_value, file_path};
    std::wstring id;
    for (const std::wstring& part : parts) {
        if (part.empty())
            continue;
        if (!id.empty())
            id.push_back(L'|');
        id += part;
    }
    return id;
}

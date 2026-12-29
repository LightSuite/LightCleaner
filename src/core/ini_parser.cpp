#include "ini_parser.h"

#include <climits>

namespace {

bool is_trim_char(wchar_t ch)
{
    return ch == L' ' || ch == L'\t';
}

std::wstring trim_ascii(const std::wstring& s)
{
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end && is_trim_char(s[begin]))
        ++begin;
    while (end > begin && is_trim_char(s[end - 1]))
        --end;
    return s.substr(begin, end - begin);
}

wchar_t upper_ascii(wchar_t ch)
{
    if (ch >= L'a' && ch <= L'z')
        return static_cast<wchar_t>(ch - (L'a' - L'A'));
    return ch;
}

std::wstring upper_ascii_str(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s)
        out.push_back(upper_ascii(ch));
    return out;
}

bool starts_with_ci(const std::wstring& text, const wchar_t* prefix)
{
    size_t i = 0;
    for (; prefix[i] != L'\0'; ++i) {
        if (i >= text.size())
            return false;
        wchar_t a = text[i];
        wchar_t b = prefix[i];
        if (a >= L'A' && a <= L'Z')
            a = static_cast<wchar_t>(a + (L'a' - L'A'));
        if (b >= L'A' && b <= L'Z')
            b = static_cast<wchar_t>(b + (L'a' - L'A'));
        if (a != b)
            return false;
    }
    return true;
}

// Parses a decimal integer, tolerating thousands separators and spaces.
int parse_number(const std::wstring& text, size_t start)
{
    long long value = 0;
    bool any = false;
    for (size_t i = start; i < text.size(); ++i) {
        wchar_t ch = text[i];
        if (ch >= L'0' && ch <= L'9') {
            value = value * 10 + (ch - L'0');
            any = true;
            if (value > INT_MAX)
                value = INT_MAX;
        } else if (ch == L',' || ch == L' ' || ch == L'\t') {
            continue;
        } else {
            break;
        }
    }
    if (!any)
        return 0;
    return static_cast<int>(value);
}

} // namespace

void parse_ini_text_stream(const std::wstring& text,
                           const std::function<void(IniEntry&&)>& on_entry,
                           int* version_out,
                           int* declared_entries_out,
                           std::vector<std::wstring>* warnings_out)
{
    int version = 0;
    int declared_entries = 0;
    bool have_section = false;
    IniEntry current;
    auto warn = [&](std::wstring&& message) {
        if (warnings_out)
            warnings_out->push_back(std::move(message));
    };
    auto flush = [&]() {
        if (have_section)
            on_entry(std::move(current));
        current = IniEntry{};
        have_section = false;
    };

    // Parse in place over the caller's text (winapp2.ini is ~1.8 MB): only a
    // BOM offset is skipped, never a full copy.
    std::wstring::size_type start = (!text.empty() && text[0] == 0xFEFF) ? 1 : 0;
    int line_no = 0;
    while (start < text.size()) {
        std::wstring::size_type nl = text.find(L'\n', start);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(start)
                                                       : text.substr(start, nl - start);
        start = (nl == std::wstring::npos) ? text.size() : nl + 1;
        ++line_no;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();

        std::wstring trimmed = trim_ascii(line);
        if (trimmed.empty())
            continue;

        if (trimmed[0] == L';' || trimmed[0] == L'#') {
            if (!have_section) {
                std::wstring body = trim_ascii(trimmed.substr(1));
                if (version == 0 && starts_with_ci(body, L"version:")) {
                    int v = parse_number(body, 8);
                    if (v > 0)
                        version = v;
                } else if (declared_entries == 0 && starts_with_ci(body, L"# of entries:")) {
                    int n = parse_number(body, 13);
                    if (n > 0)
                        declared_entries = n;
                }
            }
            continue;
        }

        if (trimmed[0] == L'[') {
            if (trimmed.back() != L']' || trimmed.size() < 3) {
                warn(L"line " + std::to_wstring(line_no) +
                     L": malformed section header ignored");
                continue;
            }
            std::wstring name = trim_ascii(trimmed.substr(1, trimmed.size() - 2));
            if (name.empty()) {
                warn(L"line " + std::to_wstring(line_no) +
                     L": empty section name ignored");
                continue;
            }
            flush();
            current.name = std::move(name);
            current.line_number = line_no;
            have_section = true;
            continue;
        }

        std::wstring::size_type eq = trimmed.find(L'=');
        if (eq == std::wstring::npos) {
            warn(L"line " + std::to_wstring(line_no) +
                 L": malformed line without '=' ignored");
            continue;
        }
        std::wstring key = trim_ascii(trimmed.substr(0, eq));
        if (key.empty()) {
            warn(L"line " + std::to_wstring(line_no) +
                 L": empty key ignored");
            continue;
        }
        if (!have_section) {
            warn(L"line " + std::to_wstring(line_no) +
                 L": key outside any section ignored");
            continue;
        }
        std::wstring value = trim_ascii(trimmed.substr(eq + 1));
        current.key_values.emplace_back(upper_ascii_str(key), value);
    }
    flush();
    if (version_out)
        *version_out = version;
    if (declared_entries_out)
        *declared_entries_out = declared_entries;
}

IniDocument parse_ini_text(const std::wstring& text)
{
    IniDocument doc;
    parse_ini_text_stream(
        text,
        [&](IniEntry&& entry) { doc.entries.push_back(std::move(entry)); },
        &doc.version, &doc.declared_entries, &doc.warnings);
    return doc;
}

bool ini_name_has_winapp_suffix(const std::wstring& name)
{
    size_t end = name.size();
    while (end > 0 && is_trim_char(name[end - 1]))
        --end;
    if (end >= 2 && name[end - 1] == L'*' && name[end - 2] == L' ')
        return true;
    return false;
}

std::wstring ini_strip_winapp_suffix(const std::wstring& name)
{
    std::wstring s = name;
    while (!s.empty() && is_trim_char(s.back()))
        s.pop_back();
    if (s.size() >= 2 && s[s.size() - 1] == L'*' && s[s.size() - 2] == L' ') {
        s.erase(s.size() - 2);
        while (!s.empty() && is_trim_char(s.back()))
            s.pop_back();
    }
    return s;
}

int ini_key_index(const std::wstring& upper_key, const std::wstring& kind)
{
    std::wstring key = upper_ascii_str(upper_key);
    std::wstring k = upper_ascii_str(kind);
    if (key == k)
        return 0;
    if (key.size() <= k.size())
        return -1;
    if (key.compare(0, k.size(), k) != 0)
        return -1;
    long long value = 0;
    bool any = false;
    for (size_t i = k.size(); i < key.size(); ++i) {
        wchar_t ch = key[i];
        if (ch < L'0' || ch > L'9')
            return -1;
        any = true;
        value = value * 10 + (ch - L'0');
        if (value > INT_MAX)
            return -1;
    }
    if (!any || value < 1)
        return -1;
    return static_cast<int>(value);
}

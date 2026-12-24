#include "report.h"

#include <algorithm>
#include <cwchar>

#include "format.h"

namespace {

std::vector<std::wstring> parse_csv_line(const std::wstring& line)
{
    std::vector<std::wstring> fields;
    std::wstring cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const wchar_t c = line[i];
        if (in_quotes) {
            if (c == L'"') {
                if (i + 1 < line.size() && line[i + 1] == L'"') {
                    cur.push_back(L'"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cur.push_back(c);
            }
        } else if (c == L'"') {
            in_quotes = true;
        } else if (c == L',') {
            fields.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    fields.push_back(cur);
    return fields;
}

bool parse_unsigned_field(const std::wstring& field, unsigned long long& out)
{
    size_t a = 0;
    size_t b = field.size();
    while (a < b && (field[a] == L' ' || field[a] == L'\t'))
        ++a;
    while (b > a && (field[b - 1] == L' ' || field[b - 1] == L'\t'))
        --b;
    if (a == b)
        return false;
    std::wstring trimmed = field.substr(a, b - a);
    for (wchar_t c : trimmed) {
        if (c < L'0' || c > L'9')
            return false;
    }
    wchar_t* end = nullptr;
    const unsigned long long v = std::wcstoull(trimmed.c_str(), &end, 10);
    if (end == trimmed.c_str() || *end != L'\0')
        return false;
    out = v;
    return true;
}

void append_csv_row(std::wstring& out, const std::vector<std::wstring>& fields)
{
    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0)
            out.push_back(L',');
        out += csv_escape(fields[i]);
    }
    out += L"\r\n";
}

} // namespace

std::wstring csv_escape(const std::wstring& value)
{
    if (value.empty())
        return std::wstring();
    bool needs_quotes = false;
    for (wchar_t c : value) {
        if (c == L',' || c == L'"' || c == L'\r' || c == L'\n') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes)
        return value;
    std::wstring out;
    out.reserve(value.size() + 2);
    out.push_back(L'"');
    for (wchar_t c : value) {
        if (c == L'"')
            out.push_back(L'"');
        out.push_back(c);
    }
    out.push_back(L'"');
    return out;
}

std::wstring report_to_text(const CleanReport& r)
{
    std::wstring out;
    out += L"LightCleaner clean log\r\n";
    out += L"Timestamp: " + r.timestamp + L"\r\n";
    out += L"Mode: " + r.mode + L"\r\n";
    out += L"Result: " + report_summary_line(r) + L"\r\n";
    out += L"Total: " + format_bytes(r.bytes) + L" freed  \u00B7  " + format_count(r.cleaned) +
           L" cleaned  \u00B7  " + format_count(r.skipped) + L" skipped  \u00B7  " +
           format_count(r.failed) + L" failed\r\n";
    out += L"\r\n";
    out += L"Rules (sorted by bytes freed, largest first):\r\n";
    std::vector<const CleanReportRule*> rows;
    rows.reserve(r.rules.size());
    for (const CleanReportRule& rule : r.rules)
        rows.push_back(&rule);
    std::stable_sort(rows.begin(), rows.end(), [](const CleanReportRule* a, const CleanReportRule* b) {
        if (a->bytes != b->bytes)
            return a->bytes > b->bytes;
        if (a->cleaned != b->cleaned)
            return a->cleaned > b->cleaned;
        return _wcsicmp(a->name.c_str(), b->name.c_str()) < 0;
    });
    for (size_t i = 0; i < rows.size(); ++i) {
        const CleanReportRule& rule = *rows[i];
        out += std::to_wstring(i + 1) + L". " + rule.name + L"\r\n";
        out += L"   id: " + rule.rule_id + L"\r\n";
        out += L"   freed " + format_bytes(rule.bytes) + L"  \u00B7  cleaned " +
               format_count(rule.cleaned) + L"  \u00B7  skipped " + format_count(rule.skipped) +
               L"  \u00B7  failed " + format_count(rule.failed) + L"\r\n";
        out += L"\r\n";
    }
    return out;
}

std::wstring report_to_csv(const CleanReport& r)
{
    std::wstring out;
    out += L"timestamp,mode,rule_id,rule,bytes,cleaned,skipped,failed,elapsed_ms\r\n";
    for (const CleanReportRule& rule : r.rules) {
        append_csv_row(out,
                       {r.timestamp, r.mode, rule.rule_id, rule.name,
                        std::to_wstring(rule.bytes), std::to_wstring(rule.cleaned),
                        std::to_wstring(rule.skipped), std::to_wstring(rule.failed), L""});
    }
    append_csv_row(out,
                   {r.timestamp, r.mode, L"TOTAL", L"Total", std::to_wstring(r.bytes),
                    std::to_wstring(r.cleaned), std::to_wstring(r.skipped),
                    std::to_wstring(r.failed), std::to_wstring(r.elapsed_ms)});
    return out;
}

std::wstring report_summary_line(const CleanReport& r)
{
    return L"Cleaned " + format_bytes(r.bytes) + L" (" + format_count(r.cleaned) + L" items), skipped " +
           format_count(r.skipped) + L", failed " + format_count(r.failed) + L" in " + format_duration_ms(r.elapsed_ms);
}

bool report_parse_last_totals(const std::wstring& csv, unsigned long long& bytes, size_t& cleaned,
                              size_t& skipped, size_t& failed)
{
    bool found = false;
    size_t pos = 0;
    while (pos <= csv.size()) {
        size_t nl = csv.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? csv.substr(pos) : csv.substr(pos, nl - pos);
        if (nl == std::wstring::npos)
            pos = csv.size() + 1;
        else
            pos = nl + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        if (line.empty())
            continue;
        const std::vector<std::wstring> fields = parse_csv_line(line);
        if (fields.size() < 3 || fields[2] != L"TOTAL")
            continue;
        if (fields.size() < 8)
            return false;
        unsigned long long b = 0;
        unsigned long long c = 0;
        unsigned long long s = 0;
        unsigned long long f = 0;
        if (!parse_unsigned_field(fields[4], b) || !parse_unsigned_field(fields[5], c) ||
            !parse_unsigned_field(fields[6], s) || !parse_unsigned_field(fields[7], f))
            return false;
        bytes = b;
        cleaned = static_cast<size_t>(c);
        skipped = static_cast<size_t>(s);
        failed = static_cast<size_t>(f);
        found = true;
    }
    return found;
}

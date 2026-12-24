#include "format.h"

#include <cstdio>
#include <ctime>
#include <cwchar>

namespace {

std::wstring pad2(long long n)
{
    if (n < 0)
        n = 0;
    if (n < 10)
        return L"0" + std::to_wstring(n);
    return std::to_wstring(n);
}

bool local_tm(long long unix_utc, struct tm& out)
{
    const time_t t = static_cast<time_t>(unix_utc);
    return localtime_s(&out, &t) == 0;
}

} // namespace

std::wstring format_bytes(unsigned long long bytes)
{
    if (bytes == 0)
        return L"0 B";
    if (bytes < 1024)
        return std::to_wstring(bytes) + L" B";

    static const wchar_t* const units[5] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    wchar_t buf[64];
    if (value < 100.0) {
        swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.1f %ls", value, units[unit]);
    } else {
        swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.0f %ls", value, units[unit]);
    }
    return buf;
}

std::wstring format_count(size_t n)
{
    const std::wstring digits = std::to_wstring(static_cast<unsigned long long>(n));
    std::wstring out;
    out.reserve(digits.size() + digits.size() / 3);
    const size_t len = digits.size();
    for (size_t i = 0; i < len; ++i) {
        if (i > 0 && (len - i) % 3 == 0)
            out.push_back(L',');
        out.push_back(digits[i]);
    }
    return out;
}

std::wstring format_duration_ms(long long ms)
{
    if (ms < 0)
        ms = 0;
    if (ms < 1000)
        return std::to_wstring(ms) + L" ms";
    if (ms < 60000) {
        wchar_t buf[64];
        swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.1f s", static_cast<double>(ms) / 1000.0);
        return buf;
    }
    const long long total_seconds = ms / 1000;
    const long long minutes = total_seconds / 60;
    const long long seconds = total_seconds % 60;
    if (minutes < 60)
        return std::to_wstring(minutes) + L"m " + pad2(seconds) + L"s";
    const long long hours = minutes / 60;
    const long long mins = minutes % 60;
    return std::to_wstring(hours) + L"h " + pad2(mins) + L"m";
}

std::wstring format_local_datetime(long long unix_utc)
{
    struct tm tmv;
    if (!local_tm(unix_utc, tmv))
        return std::wstring();
    wchar_t buf[64];
    swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%04d-%02d-%02d %02d:%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
    return buf;
}

std::wstring format_local_date(long long unix_utc)
{
    struct tm tmv;
    if (!local_tm(unix_utc, tmv))
        return std::wstring();
    wchar_t buf[64];
    swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%04d-%02d-%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    return buf;
}

std::wstring format_local_time(long long unix_utc)
{
    struct tm tmv;
    if (!local_tm(unix_utc, tmv))
        return std::wstring();
    wchar_t buf[32];
    swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%02d:%02d", tmv.tm_hour, tmv.tm_min);
    return buf;
}

std::wstring now_local_datetime_string()
{
    const time_t now = std::time(nullptr);
    return format_local_datetime(static_cast<long long>(now));
}

std::wstring timestamp_slug_now()
{
    const time_t now = std::time(nullptr);
    struct tm tmv;
    if (localtime_s(&tmv, &now) != 0)
        return std::wstring();
    wchar_t buf[32];
    swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%04d%02d%02d-%02d%02d%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    return buf;
}

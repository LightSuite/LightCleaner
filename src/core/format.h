#pragma once

#include <string>

// "412 MB", "1.2 GB", "0 B", "12.4 KB" (one decimal under 100 units).
std::wstring format_bytes(unsigned long long bytes);
// "1,203"
std::wstring format_count(size_t n);
// "0.8 s", "12.3 s", "1m 05s"
std::wstring format_duration_ms(long long ms);
// Local time formatting from Unix UTC seconds.
std::wstring format_local_datetime(long long unix_utc); // "2026-12-24 03:00"
std::wstring format_local_date(long long unix_utc);     // "2026-12-24"
std::wstring format_local_time(long long unix_utc);     // "03:00"
std::wstring now_local_datetime_string();
std::wstring timestamp_slug_now(); // "20261224-030000"

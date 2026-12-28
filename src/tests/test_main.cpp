#include <cstdio>
#include <string>

#include "test_util.h"

int g_checks = 0;
int g_failures = 0;

void check_impl(bool cond, const char* expr, const char* file, int line, const std::wstring& detail)
{
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
        if (!detail.empty()) {
            // ASCII-safe detail output.
            std::string ascii;
            for (wchar_t ch : detail)
                ascii.push_back(ch < 128 ? static_cast<char>(ch) : '?');
            std::fprintf(stderr, "     %s\n", ascii.c_str());
        }
    }
}

int main()
{
    test_rules();
    test_data();
    test_platform();
    test_system();
    test_levels();
    test_dev();
    test_tune();
    test_debloat();
    if (g_failures == 0) {
        std::printf("TEST_OK %d checks\n", g_checks);
        return 0;
    }
    std::printf("TEST_FAILED %d of %d checks\n", g_failures, g_checks);
    return 1;
}

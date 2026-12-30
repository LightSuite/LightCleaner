#pragma once

#include <string>

extern int g_checks;
extern int g_failures;

void check_impl(bool cond, const char* expr, const char* file, int line, const std::wstring& detail = L"");
#define CHECK(cond) check_impl((cond), #cond, __FILE__, __LINE__)
#define CHECK_MSG(cond, detail) check_impl((cond), #cond, __FILE__, __LINE__, (detail))

void test_rules();
void test_data();
void test_platform();
void test_system();
void test_levels();
void test_dev();
void test_tune();
void test_debloat();
void test_integrations();

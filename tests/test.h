// Minimal test framework.
#pragma once
#include <cmath>
#include <cstdio>

struct TestCase { const char* name; void (*fn)(); TestCase* next; };
extern TestCase* g_tests;
extern int g_failures, g_checks;
struct TestReg { TestReg(TestCase* t) { t->next = g_tests; g_tests = t; } };

#define TEST(name)                                              \
    static void name();                                         \
    static TestCase name##_case = {#name, name, nullptr};       \
    static TestReg name##_reg(&name##_case);                    \
    static void name()

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) { g_failures++; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_EQ(a, b)                                                               \
    do {                                                                             \
        g_checks++;                                                                  \
        long long _a = (long long)(a), _b = (long long)(b);                          \
        if (_a != _b) { g_failures++; std::printf("  FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                        \
    do {                                                                             \
        g_checks++;                                                                  \
        double _a = (double)(a), _b = (double)(b);                                   \
        if (!(std::fabs(_a - _b) <= (eps))) { g_failures++; std::printf("  FAIL %s:%d: %s ~ %s (%g vs %g)\n", __FILE__, __LINE__, #a, #b, _a, _b); } \
    } while (0)

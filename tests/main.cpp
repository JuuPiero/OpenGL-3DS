#include "test.h"

TestCase* g_tests = nullptr;
int g_failures = 0, g_checks = 0;

int main() {
    int n = 0;
    // registration order is reversed: collect then run in source order
    TestCase* list[512];
    for (TestCase* t = g_tests; t && n < 512; t = t->next) list[n++] = t;
    for (int i = n - 1; i >= 0; i--) {
        int before = g_failures;
        list[i]->fn();
        std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", list[i]->name);
    }
    std::printf("\n%d tests, %d checks, %d failures\n", n, g_checks, g_failures);
    return g_failures ? 1 : 0;
}

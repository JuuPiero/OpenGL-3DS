#include "test.h"
#include <cstdlib>
#include <cstring>

TestCase* g_tests = nullptr;
int g_failures = 0, g_checks = 0;

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool trace = getenv("GL3DS_TEST_TRACE") != nullptr;
    int n = 0;
    // registration order is reversed: collect then run in source order
    TestCase* list[512];
    for (TestCase* t = g_tests; t && n < 512; t = t->next) list[n++] = t;
    for (int i = n - 1; i >= 0; i--) {
        int before = g_failures;
        if (trace) std::printf("... %s\n", list[i]->name);
        list[i]->fn();
        std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", list[i]->name);
    }
    std::printf("\n%d tests, %d checks, %d failures\n", n, g_checks, g_failures);
    return g_failures ? 1 : 0;
}

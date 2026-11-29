// GLSL compiler: shared infrastructure (arena, POD vectors, diagnostics, string interning).
//
// The library has no C++ runtime dependency (no exceptions, no operator new, no STL): every
// compiler object is a POD allocated from an Arena that is freed in one go when a compilation
// ends. Compile errors unwind with longjmp to the entry point (nothing to destroy).
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <csetjmp>

namespace glsl {

struct Arena {
    struct Chunk {
        Chunk* next;
        size_t used, cap;
    };
    Chunk* head = nullptr;
    size_t total = 0;

    void* alloc(size_t n);   // zeroed, 8-byte aligned; aborts the compilation when out of memory
    void freeAll();
    template <class T> T* make() { return (T*)alloc(sizeof(T)); }
    template <class T> T* arr(size_t n) { return (T*)alloc(sizeof(T) * (n ? n : 1)); }
    char* dup(const char* s, size_t n);
};

// Growable array of PODs living in an arena (old storage is abandoned when it grows).
template <class T>
struct Vec {
    T* data = nullptr;
    int n = 0, cap = 0;
    void push(Arena& a, const T& v) {
        if (n == cap) grow(a, n + 1);
        data[n++] = v;
    }
    void grow(Arena& a, int need) {
        int nc = cap ? cap * 2 : 8;
        while (nc < need) nc *= 2;
        T* d = (T*)a.alloc(sizeof(T) * (size_t)nc);
        if (n) memcpy((void*)d, (const void*)data, sizeof(T) * (size_t)n);
        data = d;
        cap = nc;
    }
    T& operator[](int i) { return data[i]; }
    const T& operator[](int i) const { return data[i]; }
    T& back() { return data[n - 1]; }
};

// Text buffer (malloc'd; handed to the caller as the info log).
struct Text {
    char* buf = nullptr;
    int len = 0, cap = 0;
    void put(const char* s, int n);
    void printf(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    void vprintf(const char* fmt, va_list ap);
    char* take();  // returns the malloc'd string ("" allocated if empty), resets the buffer
    void reset() { free(buf); buf = nullptr; len = cap = 0; }
};

struct Diag {
    Text log;
    jmp_buf* jb = nullptr;
    const char* file = nullptr;   // "file:line: error: ..." when set
    int errors = 0;
    void error(int line, const char* fmt, ...) __attribute__((format(printf, 3, 4), noreturn));
    void warn(int line, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
    void verror(int line, const char* fmt, va_list ap) __attribute__((noreturn));
};

// Interned strings: equal names have equal pointers.
struct Strings {
    struct Entry { const char* s; uint32_t h; };
    Entry* tab = nullptr;
    uint32_t cap = 0, count = 0;
    const char* intern(Arena& a, const char* s, size_t n);
    const char* intern(Arena& a, const char* s) { return intern(a, s, strlen(s)); }
};

uint32_t hashBytes(const void* p, size_t n);

// float24 (PICA uniform constant) encoding: 1 sign, 7 exponent (bias 63), 16 mantissa.
uint32_t toFloat24(float f);
float fromFloat24(uint32_t v);

}  // namespace glsl

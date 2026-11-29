#include "common.h"
#include <cstdio>

namespace glsl {

void* Arena::alloc(size_t n) {
    n = (n + 7) & ~(size_t)7;
    if (!head || head->used + n > head->cap) {
        size_t cap = n > 32768 ? n : 32768;
        Chunk* c = (Chunk*)malloc(sizeof(Chunk) + cap);
        if (!c) abort();
        c->next = head;
        c->used = 0;
        c->cap = cap;
        head = c;
        total += cap;
    }
    uint8_t* p = (uint8_t*)(head + 1) + head->used;
    head->used += n;
    memset(p, 0, n);
    return p;
}

void Arena::freeAll() {
    while (head) {
        Chunk* n = head->next;
        free(head);
        head = n;
    }
    total = 0;
}

char* Arena::dup(const char* s, size_t n) {
    char* d = (char*)alloc(n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

void Text::put(const char* s, int n) {
    if (len + n + 1 > cap) {
        int nc = cap ? cap * 2 : 256;
        while (nc < len + n + 1) nc *= 2;
        char* b = (char*)realloc(buf, (size_t)nc);
        if (!b) return;
        buf = b;
        cap = nc;
    }
    memcpy(buf + len, s, (size_t)n);
    len += n;
    buf[len] = 0;
}

void Text::vprintf(const char* fmt, va_list ap) {
    char tmp[512];
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    if (n < 0) return;
    if (n >= (int)sizeof(tmp)) n = (int)sizeof(tmp) - 1;
    put(tmp, n);
}

void Text::printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

char* Text::take() {
    char* r = buf;
    if (!r) {
        r = (char*)malloc(1);
        if (r) r[0] = 0;
    }
    buf = nullptr;
    len = cap = 0;
    return r;
}

void Diag::verror(int line, const char* fmt, va_list ap) {
    if (file) log.printf("%s:%d: error: ", file, line);
    else log.printf("ERROR: 0:%d: ", line);
    log.vprintf(fmt, ap);
    log.put("\n", 1);
    errors++;
    longjmp(*jb, 1);
}

void Diag::error(int line, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    verror(line, fmt, ap);
}

void Diag::warn(int line, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (file) log.printf("%s:%d: warning: ", file, line);
    else log.printf("WARNING: 0:%d: ", line);
    log.vprintf(fmt, ap);
    log.put("\n", 1);
    va_end(ap);
}

uint32_t hashBytes(const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

const char* Strings::intern(Arena& a, const char* s, size_t n) {
    uint32_t h = hashBytes(s, n);
    if (count * 2 >= cap) {
        uint32_t nc = cap ? cap * 2 : 512;
        Entry* t = (Entry*)a.alloc(sizeof(Entry) * nc);
        for (uint32_t i = 0; i < cap; i++) {
            if (!tab[i].s) continue;
            uint32_t j = tab[i].h & (nc - 1);
            while (t[j].s) j = (j + 1) & (nc - 1);
            t[j] = tab[i];
        }
        tab = t;
        cap = nc;
    }
    uint32_t j = h & (cap - 1);
    while (tab[j].s) {
        if (tab[j].h == h && strncmp(tab[j].s, s, n) == 0 && tab[j].s[n] == 0) return tab[j].s;
        j = (j + 1) & (cap - 1);
    }
    tab[j].s = a.dup(s, n);
    tab[j].h = h;
    count++;
    return tab[j].s;
}

uint32_t toFloat24(float f) {
    uint32_t i;
    memcpy(&i, &f, 4);
    uint32_t sign = i >> 31;
    int exp = (int)((i >> 23) & 0xFF);
    uint32_t mant = i & 0x7FFFFF;
    if (exp == 0) return sign << 23;  // zero / denormal
    if (exp == 0xFF) return (sign << 23) | (0x7Fu << 16) | (mant >> 7);
    exp = exp - 127 + 63;
    if (exp <= 0) return sign << 23;
    if (exp >= 0x7F) return (sign << 23) | (0x7Fu << 16);  // infinity
    return (sign << 23) | ((uint32_t)exp << 16) | (mant >> 7);
}

float fromFloat24(uint32_t v) {
    uint32_t sign = (v >> 23) & 1;
    uint32_t exp = (v >> 16) & 0x7F;
    uint32_t mant = v & 0xFFFF;
    uint32_t i;
    if (exp == 0 && mant == 0) i = sign << 31;
    else if (exp == 0x7F) i = (sign << 31) | (0xFFu << 23) | (mant << 7);
    else i = (sign << 31) | ((exp + 127 - 63) << 23) | (mant << 7);
    float f;
    memcpy(&f, &i, 4);
    return f;
}

}  // namespace glsl

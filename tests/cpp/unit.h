// Минимальный фреймворк юнит-тестов на C++ (без сторонних библиотек и без STL).
//
//   TEST("UNIT3-01", "название") { CHECK(cond); CHECK_EQ(a, b); CHECK_STR(s1, s2);
//                                  CHECK_TOKENS(вывод, "токен1", "токен2"); }
//   return unit::summary();
//
// Вывод совпадает по формату с остальными автотестами проекта:
//   [PASS] UNIT3-01 название
//   [FAIL] UNIT3-02 название
//          строка 42: ожидалось ..., получено ...
//   ИТОГО: 10/11 юнит-тестов пройдено
#pragma once
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace unit {

inline int total = 0, passed = 0;
inline bool ok = true;
inline const char* id = "";
inline const char* name = "";
inline char details[4096];
inline size_t dlen = 0;

inline void begin(const char* i, const char* n) {
    id = i; name = n; ok = true; dlen = 0; details[0] = 0;
}

inline void note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
inline void note(const char* fmt, ...) {
    if (dlen >= sizeof details - 1) return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(details + dlen, sizeof details - dlen, fmt, ap);
    va_end(ap);
    if (w > 0) dlen += (size_t)w < sizeof details - dlen ? (size_t)w : sizeof details - 1 - dlen;
}

inline void end() {
    total += 1;
    if (ok) passed += 1;
    printf("[%s] %s %s\n", ok ? "PASS" : "FAIL", id, name);
    if (!ok) printf("%s", details);
    fflush(stdout);
}

// Проверка результата токенизатора ПО ТОКЕНАМ: строка out (токены через пробел, до конца
// строки) разбивается на токены, затем проверяются их количество и каждый токен по отдельности.
// При ошибке пишет, какой именно токен не совпал.
inline void check_tokens(int line, const char* out, const char* const* exp, size_t n) {
    size_t k = 0;
    const char* p = out;
    while (*p == ' ') ++p;
    while (*p && *p != '\n' && *p != '\r') {
        const char* s = p;
        while (*p && *p != ' ' && *p != '\n' && *p != '\r') ++p;
        int len = (int)(p - s);
        if (k < n) {
            if (strlen(exp[k]) != (size_t)len || memcmp(exp[k], s, (size_t)len) != 0) {
                ok = false;
                note("       строка %d: токен %llu: ожидалось «%s», получено «%.*s»\n",
                     line, (unsigned long long)(k + 1), exp[k], len, s);
            }
        } else {
            ok = false;
            note("       строка %d: лишний токен %llu: «%.*s»\n", line, (unsigned long long)(k + 1), len, s);
        }
        ++k;
        while (*p == ' ') ++p;
    }
    if (k != n) {
        ok = false;
        note("       строка %d: число токенов: ожидалось %llu, получено %llu\n",
             line, (unsigned long long)n, (unsigned long long)k);
        for (size_t m = k; m < n; ++m)
            note("         не хватает токена %llu: «%s»\n", (unsigned long long)(m + 1), exp[m]);
    }
}

inline int summary() {
    printf("ИТОГО: %d/%d юнит-тестов пройдено\n", passed, total);
    return passed == total ? 0 : 1;
}

}  // namespace unit

#define TEST(ID, NAME) for (bool unit_once_ = (unit::begin(ID, NAME), true); unit_once_; unit_once_ = false, unit::end())

#define CHECK(cond) do { if (!(cond)) { unit::ok = false; \
    unit::note("       строка %d: не выполнено условие: %s\n", __LINE__, #cond); } } while (0)

#define CHECK_EQ(expected, actual) do { \
    unsigned long long e_ = (unsigned long long)(expected), a_ = (unsigned long long)(actual); \
    if (e_ != a_) { unit::ok = false; \
        unit::note("       строка %d: %s\n         ожидалось: %llu (0x%llX)\n         получено:  %llu (0x%llX)\n", \
                   __LINE__, #actual, e_, e_, a_, a_); } } while (0)

// CHECK_TOKENS(вывод, "токен1", "токен2", ...) — количество токенов и каждый токен по отдельности.
#define CHECK_TOKENS(out, ...) do { \
    const char* const exp_tokens_[] = {__VA_ARGS__}; \
    unit::check_tokens(__LINE__, (out), exp_tokens_, sizeof exp_tokens_ / sizeof exp_tokens_[0]); } while (0)

// CHECK_NO_TOKENS(вывод) — токенов нет вовсе.
#define CHECK_NO_TOKENS(out) unit::check_tokens(__LINE__, (out), nullptr, 0)

#define CHECK_STR(expected, actual) do { \
    const char* e_ = (expected); const char* a_ = (actual); \
    if (strcmp(e_, a_) != 0) { unit::ok = false; \
        unit::note("       строка %d: %s\n         ожидалось: \"%s\"\n         получено:  \"%s\"\n", \
                   __LINE__, #actual, e_, a_); } } while (0)

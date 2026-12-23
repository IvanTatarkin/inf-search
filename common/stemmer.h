// ЛР4. Стеммер для русского языка — алгоритм Портера в редакции Snowball
// (https://snowballstem.org/algorithms/russian/stemmer.html). Без STL.
//
// Вход — нормализованный термин (нижний регистр, ё уже заменена на е) в UTF-8.
// Стеммируются только слова из кириллицы (и дефиса); слова с латиницей, цифрами и т. п.
// возвращаются без изменений.
//
// Области слова:
//   RV — часть после первой гласной;
//   R1 — часть после первой согласной, идущей за гласной; R2 — то же внутри R1.
// Шаги (все окончания ищутся внутри RV, берётся самое длинное подходящее):
//   1. деепричастие (PERFECTIVE GERUND); иначе — возвратное (ся/сь), затем
//      прилагательное(+причастие) или глагол или существительное;
//   2. окончание «и»;
//   3. словообразовательный суффикс «ост/ость» в R2;
//   4. «нн» -> «н», превосходная степень «ейш/ейше», мягкий знак.
#pragma once
#include <cstddef>
#include <cstring>

namespace stem {

// ---- работа со словом в байтах UTF-8 (кириллица — 2 байта на букву) ---------
struct Word {
    char s[512];
    size_t n;            // длина в байтах
    size_t rv, r1, r2;   // начала областей, в байтах
};

inline bool is_cyr_vowel(unsigned cp) {
    // а е и о у ы э ю я
    return cp == 0x430 || cp == 0x435 || cp == 0x438 || cp == 0x43E || cp == 0x443 ||
           cp == 0x44B || cp == 0x44D || cp == 0x44E || cp == 0x44F;
}

// Только строчная кириллица (а-я) и дефис?
inline bool cyrillic_only(const char* s, size_t n, unsigned* cps, size_t* starts, size_t* m) {
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        if (c == '-') { cps[k] = '-'; starts[k] = i; ++k; ++i; continue; }
        if ((c & 0xE0) != 0xC0 || i + 1 >= n) return false;
        unsigned cp = ((c & 0x1Fu) << 6) | ((unsigned char)s[i + 1] & 0x3Fu);
        if (cp < 0x430 || cp > 0x44F) return false;
        cps[k] = cp; starts[k] = i; ++k; i += 2;
    }
    *m = k;
    return k > 0;
}

inline void regions(Word& w, const unsigned* cps, const size_t* starts, size_t m) {
    w.rv = w.r1 = w.r2 = w.n;
    size_t i = 0;
    while (i < m && !is_cyr_vowel(cps[i])) ++i;            // первая гласная
    if (i < m) w.rv = (i + 1 < m) ? starts[i + 1] : w.n;
    // R1: после первой согласной, следующей за гласной
    size_t k = 1;
    while (k < m && !(!is_cyr_vowel(cps[k]) && is_cyr_vowel(cps[k - 1]))) ++k;
    if (k < m) {
        w.r1 = (k + 1 < m) ? starts[k + 1] : w.n;
        size_t j = k + 2;
        while (j < m && !(!is_cyr_vowel(cps[j]) && is_cyr_vowel(cps[j - 1]))) ++j;
        if (j < m) w.r2 = (j + 1 < m) ? starts[j + 1] : w.n;
    }
}

inline bool ends(const Word& w, const char* suf, size_t limit) {
    size_t l = strlen(suf);
    return l <= w.n && w.n - l >= limit && memcmp(w.s + w.n - l, suf, l) == 0;
}

// Самое длинное окончание из списка (внутри области, начинающейся с limit); 0 — нет.
inline size_t longest(const Word& w, const char* const* list, size_t cnt, size_t limit, int* which) {
    size_t best = 0;
    for (size_t k = 0; k < cnt; ++k) {
        size_t l = strlen(list[k]);
        if (l > best && ends(w, list[k], limit)) { best = l; if (which) *which = (int)k; }
    }
    return best;
}

// Окончание из двух групп: для группы 1 перед ним должна стоять «а» или «я» (внутри RV).
// Как в Snowball: берётся самое длинное окончание из обеих групп; если его условие
// не выполняется, совпадения нет (к более короткому окончанию не откатываемся).
inline size_t longest_2groups(const Word& w, const char* const* g1, size_t n1,
                              const char* const* g2, size_t n2) {
    size_t l1 = longest(w, g1, n1, w.rv, nullptr);
    size_t l2 = longest(w, g2, n2, w.rv, nullptr);
    if (l2 >= l1) return l2;
    // группа 1: проверяем «а»/«я» перед окончанием
    size_t p = w.n - l1;
    if (p >= 2 && p - 2 >= w.rv &&
        (memcmp(w.s + p - 2, "а", 2) == 0 || memcmp(w.s + p - 2, "я", 2) == 0))
        return l1;
    return 0;
}

#define STEM_COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const char* const PG1[] = {"в", "вши", "вшись"};
static const char* const PG2[] = {"ив", "ивши", "ившись", "ыв", "ывши", "ывшись"};
static const char* const ADJ[] = {"ее", "ие", "ые", "ое", "ими", "ыми", "ей", "ий", "ый", "ой", "ем", "им",
                                  "ым", "ом", "его", "ого", "ему", "ому", "их", "ых", "ую", "юю", "ая",
                                  "яя", "ою", "ею"};
static const char* const PART1[] = {"ем", "нн", "вш", "ющ", "щ"};
static const char* const PART2[] = {"ивш", "ывш", "ующ"};
static const char* const REFL[] = {"ся", "сь"};
static const char* const VERB1[] = {"ла", "на", "ете", "йте", "ли", "й", "л", "ем", "н", "ло", "но", "ет",
                                    "ют", "ны", "ть", "ешь", "нно"};
static const char* const VERB2[] = {"ила", "ыла", "ена", "ейте", "уйте", "ите", "или", "ыли", "ей", "уй",
                                    "ил", "ыл", "им", "ым", "ен", "ило", "ыло", "ено", "ят", "ует", "уют",
                                    "ит", "ыт", "ены", "ить", "ыть", "ишь", "ую", "ю"};
static const char* const NOUN[] = {"а", "ев", "ов", "ие", "ье", "е", "иями", "ями", "ами", "еи", "ии", "и",
                                   "ией", "ей", "ой", "ий", "й", "иям", "ям", "ием", "ем", "ам", "ом", "о",
                                   "у", "ах", "иях", "ях", "ы", "ь", "ию", "ью", "ю", "ия", "ья", "я"};
static const char* const SUPER[] = {"ейш", "ейше"};
static const char* const DERIV[] = {"ост", "ость"};

inline void cut(Word& w, size_t bytes) { w.n -= bytes; w.s[w.n] = 0; }

inline void step1(Word& w) {
    size_t l = longest_2groups(w, PG1, STEM_COUNT(PG1), PG2, STEM_COUNT(PG2));
    if (l) { cut(w, l); return; }
    l = longest(w, REFL, STEM_COUNT(REFL), w.rv, nullptr);
    if (l) cut(w, l);
    l = longest(w, ADJ, STEM_COUNT(ADJ), w.rv, nullptr);
    if (l) {
        cut(w, l);
        size_t p = longest_2groups(w, PART1, STEM_COUNT(PART1), PART2, STEM_COUNT(PART2));
        if (p) cut(w, p);
        return;
    }
    l = longest_2groups(w, VERB1, STEM_COUNT(VERB1), VERB2, STEM_COUNT(VERB2));
    if (l) { cut(w, l); return; }
    l = longest(w, NOUN, STEM_COUNT(NOUN), w.rv, nullptr);
    if (l) cut(w, l);
}

inline void step2(Word& w) { if (ends(w, "и", w.rv)) cut(w, 2); }

inline void step3(Word& w) {
    size_t l = longest(w, DERIV, STEM_COUNT(DERIV), w.r2, nullptr);
    if (l) cut(w, l);
}

inline void step4(Word& w) {
    size_t sup = longest(w, SUPER, STEM_COUNT(SUPER), w.rv, nullptr);
    if (sup) {
        cut(w, sup);
        if (ends(w, "нн", w.rv)) cut(w, 2);
        return;
    }
    if (ends(w, "нн", w.rv)) { cut(w, 2); return; }
    if (ends(w, "ь", w.rv)) cut(w, 2);
}

// Стеммирует термин in[0..len) и пишет результат в out (не длиннее len байт, без '\0').
// Возвращает длину результата.
inline size_t stem_ru(const char* in, size_t len, char* out) {
    static unsigned cps[256];
    static size_t starts[256];
    size_t m = 0;
    if (len >= sizeof(Word::s) || len / 2 > 255 || !cyrillic_only(in, len, cps, starts, &m)) {
        memcpy(out, in, len);
        return len;
    }
    Word w;
    memcpy(w.s, in, len);
    w.n = len;
    w.s[len] = 0;
    regions(w, cps, starts, m);
    step1(w);
    step2(w);
    step3(w);
    step4(w);
    memcpy(out, w.s, w.n);
    return w.n;
}

}  // namespace stem

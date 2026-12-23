// ЛР8. Булев поиск: разбор запроса и операции над списками документов (без STL).
//
// Синтаксис запроса:
//   пробел или &&  — И;   ||  — ИЛИ;   !  — НЕ;   ( )  — скобки любой вложенности.
//   Пример: (куликовская || ледовое) битва !памятник
// Приоритет: ! выше И, И выше ИЛИ.
//
// Грамматика (рекурсивный спуск, результат вычисляется прямо при разборе):
//   or      := and ( "||" and )*
//   and     := not ( ["&&"] not )*        — соседние операнды без оператора — тоже И
//   not     := "!" not | primary
//   primary := СЛОВО | "(" or ")"
//
// Слово запроса нормализуется теми же правилами, что и корпус (common/text.h): нижний
// регистр, ё -> е, дефисы и т. д. Если из слова получилось несколько терминов
// («1941—1945»), они объединяются по И. Для индекса со стеммингом (ЛР4) каждый термин
// приводится к основе тем же стеммером, что и при индексации.
//
// Отрицание «ленивое»: список хранит флаг neg (= «все документы, КРОМЕ списка»), и
//   A && !B  = A \ B,   !A && !B = !(A ∪ B),   A || !B = !(B \ A),   !A || !B = !(A ∩ B).
// Дополнение до всех документов строится только если весь запрос — отрицание.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

#include "../index/index_format.h"
#include "../common/text.h"
#include "../common/stemmer.h"

namespace bs {

// ---- списки документов ---------------------------------------------------------
struct List {
    uint32_t* d = nullptr;   // doc_id по возрастанию
    uint32_t n = 0;
    bool neg = false;        // true — «все документы, кроме d»
};

inline uint32_t* alloc_u32(size_t n) {
    uint32_t* p = (uint32_t*)malloc((n ? n : 1) * sizeof(uint32_t));
    if (!p) { fprintf(stderr, "out of memory\n"); exit(1); }
    return p;
}
inline void free_list(List& l) { free(l.d); l.d = nullptr; l.n = 0; l.neg = false; }

inline List copy_list(const uint32_t* src, uint32_t n) {
    List r;
    r.d = alloc_u32(n);
    memcpy(r.d, src, (size_t)n * sizeof(uint32_t));
    r.n = n;
    return r;
}

// Пересечение A ∩ B — линейный проход двумя указателями, O(|A| + |B|).
inline List intersect(const List& a, const List& b) {
    List r;
    r.d = alloc_u32(a.n < b.n ? a.n : b.n);
    uint32_t i = 0, j = 0;
    while (i < a.n && j < b.n) {
        if (a.d[i] < b.d[j]) ++i;
        else if (b.d[j] < a.d[i]) ++j;
        else { r.d[r.n++] = a.d[i]; ++i; ++j; }
    }
    return r;
}

// Объединение A ∪ B.
inline List unite(const List& a, const List& b) {
    List r;
    r.d = alloc_u32((size_t)a.n + b.n);
    uint32_t i = 0, j = 0;
    while (i < a.n && j < b.n) {
        if (a.d[i] < b.d[j]) r.d[r.n++] = a.d[i++];
        else if (b.d[j] < a.d[i]) r.d[r.n++] = b.d[j++];
        else { r.d[r.n++] = a.d[i]; ++i; ++j; }
    }
    while (i < a.n) r.d[r.n++] = a.d[i++];
    while (j < b.n) r.d[r.n++] = b.d[j++];
    return r;
}

// Разность A \ B.
inline List subtract(const List& a, const List& b) {
    List r;
    r.d = alloc_u32(a.n);
    uint32_t i = 0, j = 0;
    while (i < a.n) {
        while (j < b.n && b.d[j] < a.d[i]) ++j;
        if (j < b.n && b.d[j] == a.d[i]) { ++i; continue; }
        r.d[r.n++] = a.d[i++];
    }
    return r;
}

// И с учётом ленивого отрицания. Освобождает a и b.
inline List op_and(List a, List b) {
    List r;
    if (!a.neg && !b.neg) r = intersect(a, b);
    else if (!a.neg && b.neg) r = subtract(a, b);          // A && !B = A \ B
    else if (a.neg && !b.neg) r = subtract(b, a);          // !A && B = B \ A
    else { r = unite(a, b); r.neg = true; }                // !A && !B = !(A ∪ B)
    free_list(a); free_list(b);
    return r;
}

// ИЛИ с учётом ленивого отрицания. Освобождает a и b.
inline List op_or(List a, List b) {
    List r;
    if (!a.neg && !b.neg) r = unite(a, b);
    else if (a.neg && b.neg) { r = intersect(a, b); r.neg = true; }   // !A || !B = !(A ∩ B)
    else if (a.neg && !b.neg) { r = subtract(a, b); r.neg = true; }   // !A || B = !(A \ B)
    else { r = subtract(b, a); r.neg = true; }                        // A || !B = !(B \ A)
    free_list(a); free_list(b);
    return r;
}

inline List op_not(List a) { a.neg = !a.neg; return a; }

// Превращает отрицательный список в обычный: «все документы» \ список.
inline List materialize(List a, const uint32_t* all, uint32_t n_all) {
    if (!a.neg) return a;
    List u;
    u.d = (uint32_t*)all;
    u.n = n_all;
    List r = subtract(u, a);
    free_list(a);
    return r;
}

// ---- поисковая машина ---------------------------------------------------------------
struct Engine {
    const idx::Index* ix = nullptr;
    uint32_t* all = nullptr;    // все doc_id — для отрицания
    uint32_t n_all = 0;

    void init(const idx::Index* index) {
        ix = index;
        n_all = ix->n_docs;
        all = alloc_u32(n_all);
        for (uint32_t k = 0; k < n_all; ++k) all[k] = ix->doc_at(k).id;
    }
    bool stemmed() const { return ix->stemmed(); }

    // Список документов термина (уже нормализованного). Нет термина — пустой список.
    List term_list(const char* t, size_t len) const {
        uint32_t df;
        const unsigned char* p;
        if (!ix->find_term(t, len, &df, &p)) return List();
        List r;
        r.d = alloc_u32(df);
        for (uint32_t k = 0; k < df; ++k) r.d[k] = idx::get_u32(p + 4 * (size_t)k);
        r.n = df;
        return r;
    }
};

// Нормализует слово запроса в термины (как корпус) и вызывает emit(term, len) для каждого.
// Возвращает число терминов.
template <class Emit>
inline int normalize_word(const char* w, size_t len, bool stem_terms, Emit emit) {
    static unsigned cps[4096];
    static char buf[4096 * 4], st[4096 * 4];
    if (len > 4096) len = 4096;
    size_t m = text::decode_all((const unsigned char*)w, len, cps);
    size_t i = 0, a, b;
    int count = 0;
    while (text::next_token(cps, m, i, a, b)) {
        size_t bl = 0;
        for (size_t k = a; k < b; ++k) bl += (size_t)text::encode_utf8(text::norm_char(cps[k]), buf + bl);
        if (stem_terms) {
            size_t sl = stem::stem_ru(buf, bl, st);
            emit(st, sl);
        } else {
            emit(buf, bl);
        }
        ++count;
    }
    return count;
}

// Список документов для слова запроса: И всех его терминов.
inline List word_list(const Engine& e, const char* w, size_t len) {
    List acc;
    bool first = true;
    normalize_word(w, len, e.stemmed(), [&](const char* t, size_t tl) {
        List l = e.term_list(t, tl);
        if (first) { acc = l; first = false; }
        else acc = op_and(acc, l);
    });
    return acc;
}

// ---- лексер и парсер ------------------------------------------------------------------
enum Tok { T_END, T_WORD, T_AND, T_OR, T_NOT, T_LP, T_RP };

struct Parser {
    const Engine* e;
    const char* q;
    size_t n, pos = 0;
    Tok tok = T_END;
    const char* word = nullptr;
    size_t wlen = 0;
    bool failed = false;
    char msg[160] = {0};

    static bool word_byte(char c) {
        return c != ' ' && c != '\t' && c != '(' && c != ')' && c != '!' && c != '&' && c != '|'
            && c != '\r' && c != '\n';
    }

    void next() {
        for (;;) {
            while (pos < n && (q[pos] == ' ' || q[pos] == '\t' || q[pos] == '\r' || q[pos] == '\n')) ++pos;
            if (pos >= n) { tok = T_END; return; }
            char c = q[pos];
            if (c == '(') { ++pos; tok = T_LP; return; }
            if (c == ')') { ++pos; tok = T_RP; return; }
            if (c == '!') { ++pos; tok = T_NOT; return; }
            if (c == '&') {
                if (pos + 1 < n && q[pos + 1] == '&') { pos += 2; tok = T_AND; return; }
                ++pos; continue;                          // одиночный & — разделитель
            }
            if (c == '|') {
                if (pos + 1 < n && q[pos + 1] == '|') { pos += 2; tok = T_OR; return; }
                ++pos; continue;                          // одиночный | — разделитель
            }
            size_t s = pos;
            while (pos < n && word_byte(q[pos])) ++pos;
            // слово без терминов (например, «—» или «...») пропускаем
            int cnt = normalize_word(q + s, pos - s, false, [](const char*, size_t) {});
            if (cnt == 0) continue;
            word = q + s;
            wlen = pos - s;
            tok = T_WORD;
            return;
        }
    }

    void fail(const char* m) {
        if (!failed) { failed = true; snprintf(msg, sizeof msg, "%s (байт %u запроса)", m, (unsigned)pos); }
    }

    List parse_or() {
        List l = parse_and();
        while (!failed && tok == T_OR) {
            next();
            List r = parse_and();
            l = op_or(l, r);
        }
        return l;
    }

    List parse_and() {
        List l = parse_not();
        while (!failed && (tok == T_AND || tok == T_NOT || tok == T_LP || tok == T_WORD)) {
            if (tok == T_AND) next();
            List r = parse_not();
            l = op_and(l, r);
        }
        return l;
    }

    List parse_not() {
        if (tok == T_NOT) {
            next();
            return op_not(parse_not());
        }
        return parse_primary();
    }

    List parse_primary() {
        if (tok == T_WORD) {
            List l = word_list(*e, word, wlen);
            next();
            return l;
        }
        if (tok == T_LP) {
            next();
            List l = parse_or();
            if (tok != T_RP) { fail("нет закрывающей скобки «)»"); return l; }
            next();
            return l;
        }
        if (tok == T_RP) fail("ожидался термин перед «)»");
        else if (tok == T_END) fail("запрос оборвался: ожидался термин или «(»");
        else fail("ожидался термин или «(»");
        return List();
    }
};

// Выполняет запрос. true — успех, результат в out (обычный список doc_id по возрастанию);
// false — синтаксическая ошибка, описание в err.
inline bool evaluate(const Engine& e, const char* q, size_t n, List* out, char* err, size_t errlen) {
    Parser p;
    p.e = &e;
    p.q = q;
    p.n = n;
    p.next();
    if (p.tok == T_END) { *out = List(); return true; }       // пустой запрос — ничего не найдено
    List r = p.parse_or();
    if (!p.failed && p.tok != T_END) p.fail(p.tok == T_RP ? "лишняя закрывающая скобка «)»" : "лишние символы");
    if (p.failed) {
        free_list(r);
        snprintf(err, errlen, "%s", p.msg);
        return false;
    }
    *out = materialize(r, e.all, e.n_all);
    return true;
}

}  // namespace bs

// ЛР7. Индексатор: строит булев индекс по токенизированному корпусу (без STL).
//
// Запуск:  indexer <tokens.txt> <docs.tsv> <index.bin> [--stem]
//   tokens.txt — выход токенизатора (ЛР3): «doc_id⇥токен токен …», по строке на документ;
//   docs.tsv   — doc_id, источник, url, заголовок (ЛР1);
//   --stem     — индекс по основам слов (стеммер Портера, ЛР4).
// Формат индекса — index/index_format.h. Статистика — в stderr.
//
// Алгоритм:
//   1. Таблица документов из docs.tsv.
//   2. Однопроходное построение: для каждого токена — запись в хеш-таблице «термин → список
//      doc_id» (открытая адресация, FNV-1a); doc_id добавляется, только если отличается от
//      последнего — списки сразу получаются отсортированными и без повторов.
//   3. (--stem) каждый термин стеммируется, списки терминов с одной основой объединяются.
//   4. Сортировка словаря по байтам (сортировка слиянием) — для двоичного поиска.
//   5. Запись файла.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

#include "index_format.h"
#include "../common/stemmer.h"
#include "../common/timer.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

void* xmalloc(size_t n) {
    void* p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "out of memory\n"); exit(1); }
    return p;
}
void* xrealloc(void* p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) { fprintf(stderr, "out of memory\n"); exit(1); }
    return p;
}

// ---- арена для строк --------------------------------------------------------
struct Arena {
    char* block = nullptr;
    size_t used = 0, cap = 0;
    const char* store(const char* s, size_t len) {
        if (used + len + 1 > cap) {
            cap = (len + 1 > (1u << 20)) ? len + 1 : (1u << 20);
            block = (char*)xmalloc(cap);
            used = 0;
        }
        char* p = block + used;
        memcpy(p, s, len);
        p[len] = 0;
        used += len + 1;
        return p;
    }
};

// ---- термин и его список документов -------------------------------------------
struct Term {
    const char* s;
    uint32_t len, hash;
    uint32_t* docs;     // doc_id по возрастанию, без повторов
    uint32_t n, cap;
};

void push_doc(Term* t, uint32_t doc) {
    if (t->n && t->docs[t->n - 1] == doc) return;          // тот же документ — уже есть
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 4;
        t->docs = (uint32_t*)xrealloc(t->docs, (size_t)t->cap * sizeof(uint32_t));
    }
    t->docs[t->n++] = doc;
}

// Объединение двух отсортированных списков без повторов: dst = dst ∪ src.
void union_into(Term* dst, const uint32_t* src, uint32_t m) {
    uint32_t* out = (uint32_t*)xmalloc(((size_t)dst->n + m) * sizeof(uint32_t));
    uint32_t i = 0, j = 0, k = 0;
    while (i < dst->n && j < m) {
        uint32_t a = dst->docs[i], b = src[j];
        if (a < b) { out[k++] = a; ++i; }
        else if (b < a) { out[k++] = b; ++j; }
        else { out[k++] = a; ++i; ++j; }
    }
    while (i < dst->n) out[k++] = dst->docs[i++];
    while (j < m) out[k++] = src[j++];
    free(dst->docs);
    dst->docs = out;
    dst->n = dst->cap = k;
}

// ---- хеш-таблица «термин → список» ------------------------------------------------
struct TermTable {
    Term* slots = nullptr;
    size_t cap = 0, size = 0;
    Arena arena;

    static uint32_t fnv(const char* s, size_t n) {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < n; ++i) { h ^= (unsigned char)s[i]; h *= 16777619u; }
        return h;
    }
    void init(size_t c) {           // c — степень двойки
        cap = c;
        slots = (Term*)xmalloc(cap * sizeof(Term));
        memset(slots, 0, cap * sizeof(Term));
    }
    void grow() {
        Term* old = slots;
        size_t oldcap = cap;
        init(cap * 2);
        for (size_t i = 0; i < oldcap; ++i) {
            if (!old[i].s) continue;
            size_t j = old[i].hash & (cap - 1);
            while (slots[j].s) j = (j + 1) & (cap - 1);
            slots[j] = old[i];
        }
        free(old);
    }
    // Найти термин или вставить новый (с пустым списком).
    Term* get(const char* s, size_t n) {
        uint32_t h = fnv(s, n);
        size_t j = h & (cap - 1);
        while (slots[j].s) {
            Term& e = slots[j];
            if (e.hash == h && e.len == n && !memcmp(e.s, s, n)) return &e;
            j = (j + 1) & (cap - 1);
        }
        if ((size + 1) * 10 > cap * 7) {             // заполнение не больше 0,7
            grow();
            j = h & (cap - 1);
            while (slots[j].s) j = (j + 1) & (cap - 1);
        }
        Term& e = slots[j];
        e.s = arena.store(s, n);
        e.len = (uint32_t)n;
        e.hash = h;
        e.docs = nullptr;
        e.n = e.cap = 0;
        size += 1;
        return &e;
    }
    void add(const char* s, size_t n, uint32_t doc) { push_doc(get(s, n), doc); }
};

// ---- документы -----------------------------------------------------------------
struct Doc {
    uint32_t id, source;
    const char* title;
    uint32_t title_len;
    const char* url;
    uint32_t url_len;
};

struct DocList {
    Doc* d = nullptr;
    size_t n = 0, cap = 0;
    Arena arena;
    void add(const Doc& x) {
        if (n == cap) { cap = cap ? cap * 2 : 1024; d = (Doc*)xrealloc(d, cap * sizeof(Doc)); }
        d[n++] = x;
    }
};

uint32_t source_code(const char* s, size_t n) {
    if (n == 12 && !memcmp(s, "ru.wikipedia", 12)) return 0;
    if (n == 10 && !memcmp(s, "history.ru", 10)) return 1;
    return 2;
}

// Читает docs.tsv: заголовок, затем «doc_id⇥source⇥url⇥title».
bool read_docs(const char* path, DocList& docs) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    static char line[1 << 16];
    bool header = true;
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (header) { header = false; continue; }
        char* f1 = strchr(line, '\t');
        if (!f1) continue;
        char* f2 = strchr(f1 + 1, '\t');
        if (!f2) continue;
        char* f3 = strchr(f2 + 1, '\t');
        if (!f3) continue;
        Doc d;
        d.id = (uint32_t)strtoul(line, nullptr, 10);
        d.source = source_code(f1 + 1, (size_t)(f2 - f1 - 1));
        d.url_len = (uint32_t)(f3 - f2 - 1);
        d.url = docs.arena.store(f2 + 1, d.url_len);
        d.title_len = (uint32_t)(line + len - f3 - 1);
        d.title = docs.arena.store(f3 + 1, d.title_len);
        docs.add(d);
    }
    fclose(f);
    return true;
}

// ---- построение по tokens.txt -------------------------------------------------------
struct BuildStats {
    unsigned long long docs = 0, tokens = 0, input_bytes = 0;
};

// Строки «doc_id⇥токен токен …». Токены разделены пробелами.
bool build(const char* path, TermTable& t, BuildStats& st) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    static char buf[1 << 20];
    char word[4096];
    size_t wl = 0, got;
    bool in_id = true;
    uint32_t doc = 0;
    bool line_empty = true;
    auto flush = [&]() {
        if (wl) { t.add(word, wl, doc); st.tokens += 1; wl = 0; }
    };
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        st.input_bytes += got;
        for (size_t i = 0; i < got; ++i) {
            char c = buf[i];
            if (in_id) {
                if (c == '\t') { in_id = false; continue; }
                if (c >= '0' && c <= '9') { doc = doc * 10 + (uint32_t)(c - '0'); line_empty = false; continue; }
                if (c == '\n') { if (!line_empty) st.docs += 1; doc = 0; line_empty = true; continue; }
                continue;
            }
            if (c == ' ' || c == '\r') { flush(); continue; }
            if (c == '\n') {
                flush();
                st.docs += 1;
                in_id = true; doc = 0; line_empty = true;
                continue;
            }
            if (wl < sizeof word) word[wl++] = c;
        }
    }
    flush();
    if (!in_id) st.docs += 1;
    fclose(f);
    return true;
}

// ---- стемминг словаря (ЛР4) ----------------------------------------------------------
// Каждый термин стеммируется; списки терминов с одинаковой основой объединяются.
void stem_table(TermTable& in, TermTable& out) {
    out.init(1 << 16);
    char buf[512];
    for (size_t i = 0; i < in.cap; ++i) {
        Term& e = in.slots[i];
        if (!e.s) continue;
        size_t n = e.len < sizeof buf ? stem::stem_ru(e.s, e.len, buf) : 0;
        Term* dst = n ? out.get(buf, n) : out.get(e.s, e.len);
        if (dst->n == 0) {                       // первый термин с этой основой — забираем список
            dst->docs = e.docs; dst->n = e.n; dst->cap = e.cap;
        } else {
            union_into(dst, e.docs, e.n);
            free(e.docs);
        }
        e.docs = nullptr;
    }
}

// ---- сортировка словаря слиянием -------------------------------------------------------
inline bool term_less(const Term* a, const Term* b) {
    return idx::cmp_bytes(a->s, a->len, b->s, b->len) < 0;
}

Term** sort_terms(Term** a, Term** tmp, size_t n) {
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * width) {
            size_t mid = lo + width < n ? lo + width : n;
            size_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) tmp[k++] = term_less(a[j], a[i]) ? a[j++] : a[i++];
            while (i < mid) tmp[k++] = a[i++];
            while (j < hi) tmp[k++] = a[j++];
        }
        Term** t = a; a = tmp; tmp = t;
    }
    return a;
}

// ---- запись файла ----------------------------------------------------------------
struct Writer {
    FILE* f;
    unsigned char buf[1 << 20];
    size_t n = 0;
    uint64_t total = 0;
    void put(const void* p, size_t len) {
        const unsigned char* s = (const unsigned char*)p;
        while (len) {
            size_t k = sizeof buf - n < len ? sizeof buf - n : len;
            memcpy(buf + n, s, k);
            n += k; s += k; len -= k; total += k;
            if (n == sizeof buf) { fwrite(buf, 1, n, f); n = 0; }
        }
    }
    void u32(uint32_t v) { unsigned char b[4]; idx::put_u32(b, v); put(b, 4); }
    void u64(uint64_t v) { unsigned char b[8]; idx::put_u64(b, v); put(b, 8); }
    void flush() { if (n) fwrite(buf, 1, n, f); n = 0; }
};

struct WriteStats { uint64_t total, docs, docstr, dict, post, str; };

// Записывает индекс; docs отсортированы по id, terms — по байтам термина.
bool write_index(const char* path, const Doc* docs, size_t nd, Term* const* terms, size_t nt,
                 uint32_t flags, WriteStats* ws) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    static Writer w;
    w.f = f; w.n = 0; w.total = 0;

    uint64_t docstr_size = 0, post_size = 0, str_size = 0;
    for (size_t i = 0; i < nd; ++i) docstr_size += docs[i].title_len + docs[i].url_len;
    for (size_t i = 0; i < nt; ++i) { post_size += (uint64_t)terms[i]->n * 4; str_size += terms[i]->len; }

    uint64_t docs_off = idx::HEADER_SIZE;
    uint64_t docstr_off = docs_off + nd * idx::DOC_SIZE;
    uint64_t dict_off = docstr_off + docstr_size;
    uint64_t post_off = dict_off + nt * idx::TERM_SIZE;
    uint64_t str_off = post_off + post_size;

    // заголовок
    w.put(idx::MAGIC, 4);
    w.u32(idx::VERSION); w.u32(flags); w.u32((uint32_t)nd); w.u32((uint32_t)nt); w.u32(0);
    w.u64(docs_off); w.u64(docstr_off); w.u64(dict_off); w.u64(post_off); w.u64(str_off);
    // документы
    uint64_t off = 0;
    for (size_t i = 0; i < nd; ++i) {
        w.u32(docs[i].id); w.u32(docs[i].source); w.u64(off);
        w.u32(docs[i].title_len); w.u32(docs[i].url_len);
        off += docs[i].title_len + docs[i].url_len;
    }
    for (size_t i = 0; i < nd; ++i) { w.put(docs[i].title, docs[i].title_len); w.put(docs[i].url, docs[i].url_len); }
    // словарь
    uint64_t poff = 0, soff = 0;
    for (size_t i = 0; i < nt; ++i) {
        w.u64(soff); w.u32(terms[i]->len); w.u32(terms[i]->n); w.u64(poff); w.u64(0);
        soff += terms[i]->len;
        poff += (uint64_t)terms[i]->n * 4;
    }
    // списки документов
    for (size_t i = 0; i < nt; ++i)
        for (uint32_t k = 0; k < terms[i]->n; ++k) w.u32(terms[i]->docs[k]);
    // строки терминов
    for (size_t i = 0; i < nt; ++i) w.put(terms[i]->s, terms[i]->len);
    w.flush();
    bool ok = !ferror(f);
    fclose(f);
    if (ws) *ws = {w.total, nd * idx::DOC_SIZE, docstr_size, nt * idx::TERM_SIZE, post_size, str_size};
    return ok;
}

// Число символов UTF-8 (байты, не являющиеся продолжением 10xxxxxx).
size_t utf8_chars(const char* s, size_t n) {
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) k += ((unsigned char)s[i] & 0xC0) != 0x80;
    return k;
}

// Собрать указатели на термины таблицы и отсортировать по байтам.
Term** sorted_terms(TermTable& t, size_t* n_out) {
    Term** arr = (Term**)xmalloc(t.size * sizeof(Term*));
    Term** tmp = (Term**)xmalloc(t.size * sizeof(Term*));
    size_t k = 0;
    for (size_t i = 0; i < t.cap; ++i) if (t.slots[i].s) arr[k++] = &t.slots[i];
    Term** r = sort_terms(arr, tmp, k);
    free(r == arr ? tmp : arr);
    *n_out = k;
    return r;
}

}  // namespace

#ifndef UNIT_TEST   // юнит-тесты (tests/cpp/test_indexer.cpp) подключают файл без main
int main(int argc, char** argv) {
    const char* paths[3] = {nullptr, nullptr, nullptr};
    int np = 0;
    bool stem_mode = false;
    for (int a = 1; a < argc; ++a) {
        if (!strcmp(argv[a], "--stem")) stem_mode = true;
        else if (np < 3) paths[np++] = argv[a];
    }
    if (np != 3) {
        fprintf(stderr, "usage: indexer <tokens.txt> <docs.tsv> <index.bin> [--stem]\n");
        return 2;
    }
    double t0 = now_sec();

    DocList docs;
    if (!read_docs(paths[1], docs)) { fprintf(stderr, "не удалось прочитать %s\n", paths[1]); return 1; }
    for (size_t i = 1; i < docs.n; ++i)
        if (docs.d[i].id <= docs.d[i - 1].id) { fprintf(stderr, "docs.tsv: doc_id не по возрастанию\n"); return 1; }

    TermTable table;
    table.init(1 << 16);
    BuildStats bs;
    if (!build(paths[0], table, bs)) { fprintf(stderr, "не удалось прочитать %s\n", paths[0]); return 1; }
    double t1 = now_sec();

    TermTable* final_table = &table;
    TermTable stemmed;
    if (stem_mode) { stem_table(table, stemmed); final_table = &stemmed; }
    double t2 = now_sec();

    size_t nt = 0;
    Term** terms = sorted_terms(*final_table, &nt);
    double t3 = now_sec();

    WriteStats ws;
    if (!write_index(paths[2], docs.d, docs.n, terms, nt, stem_mode ? idx::FLAG_STEMMED : 0, &ws)) {
        fprintf(stderr, "ошибка записи %s\n", paths[2]);
        return 1;
    }
    double t4 = now_sec();

    unsigned long long chars = 0, postings = 0;
    for (size_t i = 0; i < nt; ++i) { chars += utf8_chars(terms[i]->s, terms[i]->len); postings += terms[i]->n; }
    double sec = t4 - t0, kb = bs.input_bytes / 1024.0;
    fprintf(stderr, "mode:               %s\n", stem_mode ? "stemmed" : "plain");
    fprintf(stderr, "documents:          %llu\n", (unsigned long long)docs.n);
    fprintf(stderr, "tokens:             %llu\n", bs.tokens);
    fprintf(stderr, "terms:              %llu\n", (unsigned long long)nt);
    fprintf(stderr, "avg term length:    %.3f chars\n", nt ? (double)chars / nt : 0.0);
    fprintf(stderr, "postings:           %llu\n", postings);
    fprintf(stderr, "input:              %.1f KB\n", kb);
    fprintf(stderr, "index size:         %llu bytes\n", (unsigned long long)ws.total);
    fprintf(stderr, "  docs table:       %llu\n", (unsigned long long)ws.docs);
    fprintf(stderr, "  doc strings:      %llu\n", (unsigned long long)ws.docstr);
    fprintf(stderr, "  dictionary:       %llu\n", (unsigned long long)ws.dict);
    fprintf(stderr, "  postings:         %llu\n", (unsigned long long)ws.post);
    fprintf(stderr, "  term strings:     %llu\n", (unsigned long long)ws.str);
    fprintf(stderr, "time:               %.3f s\n", sec);
    fprintf(stderr, "  build:            %.3f s\n", t1 - t0);
    fprintf(stderr, "  stem:             %.3f s\n", t2 - t1);
    fprintf(stderr, "  sort:             %.3f s\n", t3 - t2);
    fprintf(stderr, "  write:            %.3f s\n", t4 - t3);
    fprintf(stderr, "speed:              %.1f docs/s, %.1f KB/s\n", docs.n / sec, kb / sec);
    fprintf(stderr, "per document:       %.1f us\n", sec * 1e6 / (docs.n ? docs.n : 1));
    fprintf(stderr, "per KB:             %.3f us\n", sec * 1e6 / (kb > 0 ? kb : 1));
    return 0;
}
#endif  // UNIT_TEST

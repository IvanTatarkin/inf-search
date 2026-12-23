// ЛР5. Частотный словарь терминов (для закона Ципфа).
//
// Вход (stdin): выход токенизатора — строки "<doc_id>\t<токен> <токен> ..."
// (или просто токены через пробел, без doc_id).
// Выход (stdout): "rank\tfreq\tdf\tterm", по убыванию freq (при равенстве — по term).
//   freq — число вхождений термина в корпус, df — число документов с термином.
// Статистика — в stderr.
//
// Без STL: своя хеш-таблица (открытая адресация, FNV-1a), строки в арене,
// сортировка — своя сортировка слиянием.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

void* xmalloc(size_t n) {
    void* p = malloc(n);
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
            block = (char*)xmalloc(cap);  // старые блоки не освобождаем — живут до конца программы
            used = 0;
        }
        char* p = block + used;
        memcpy(p, s, len);
        p[len] = 0;
        used += len + 1;
        return p;
    }
};

// ---- хеш-таблица ------------------------------------------------------------
struct Entry {
    const char* term;
    unsigned len;
    unsigned hash;
    unsigned long long freq;
    unsigned long long df;
    unsigned long long last_doc;   // для подсчёта df
};

struct Table {
    Entry* slots = nullptr;
    size_t cap = 0, size = 0;
    Arena arena;

    static unsigned fnv(const char* s, size_t n) {
        unsigned h = 2166136261u;
        for (size_t i = 0; i < n; ++i) { h ^= (unsigned char)s[i]; h *= 16777619u; }
        return h;
    }

    void init(size_t c) {
        cap = c;
        slots = (Entry*)xmalloc(cap * sizeof(Entry));
        memset(slots, 0, cap * sizeof(Entry));
    }

    void grow() {
        Entry* old = slots;
        size_t oldcap = cap;
        init(cap * 2);
        for (size_t i = 0; i < oldcap; ++i) {
            if (!old[i].term) continue;
            size_t j = old[i].hash & (cap - 1);
            while (slots[j].term) j = (j + 1) & (cap - 1);
            slots[j] = old[i];
        }
        free(old);
    }

    void add(const char* s, size_t n, unsigned long long doc) {
        unsigned h = fnv(s, n);
        size_t j = h & (cap - 1);
        while (slots[j].term) {
            Entry& e = slots[j];
            if (e.hash == h && e.len == n && !memcmp(e.term, s, n)) {
                e.freq += 1;
                if (e.last_doc != doc) { e.df += 1; e.last_doc = doc; }
                return;
            }
            j = (j + 1) & (cap - 1);
        }
        // Новый термин. Расширяемся, только если он превысит заполнение 0,7
        // (повторы уже известных слов таблицу не растят — найдено юнит-тестом UNIT5-07).
        if ((size + 1) * 10 > cap * 7) {
            grow();
            j = h & (cap - 1);
            while (slots[j].term) j = (j + 1) & (cap - 1);
        }
        Entry& e = slots[j];
        e.term = arena.store(s, n);
        e.len = (unsigned)n;
        e.hash = h;
        e.freq = 1;
        e.df = 1;
        e.last_doc = doc;
        size += 1;
    }
};

// ---- сортировка слиянием ----------------------------------------------------
inline bool before(const Entry* a, const Entry* b) {   // freq по убыванию, затем term
    if (a->freq != b->freq) return a->freq > b->freq;
    return strcmp(a->term, b->term) < 0;
}

// Сортировка слиянием снизу вверх. Каждый проход сливает данные из одного буфера в другой
// («пинг-понг»), поэтому результат может оказаться в любом из двух — функция возвращает тот,
// где он лежит.
Entry** merge_sort(Entry** a, Entry** tmp, size_t n) {
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * width) {
            size_t mid = lo + width < n ? lo + width : n;
            size_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) tmp[k++] = before(a[j], a[i]) ? a[j++] : a[i++];
            while (i < mid) tmp[k++] = a[i++];
            while (j < hi) tmp[k++] = a[j++];
        }
        Entry** t = a; a = tmp; tmp = t;   // результат прохода теперь в a
    }
    return a;
}

}  // namespace

#ifndef UNIT_TEST   // юнит-тесты (tests/cpp/test_termfreq.cpp) подключают файл без main
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);    // без перекодировки \r\n и 0x1A
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    static char inbuf[1 << 20];
    setvbuf(stdin, inbuf, _IOFBF, sizeof inbuf);

    Table t;
    t.init(1 << 16);
    unsigned long long tokens = 0, docs = 0;

    // Читаем большими блоками и разбираем посимвольно. Токены разделены пробелами,
    // документы — переводами строк; если первое поле строки заканчивается табуляцией,
    // это doc_id, и в словарь оно не попадает.
    static char buf[1 << 16];
    char word[4096];
    size_t wl = 0, got;
    bool first_field = true;     // курсор в первом поле строки
    bool line_empty = true;

    auto flush_word = [&]() {
        if (wl) { t.add(word, wl, docs + 1); tokens += 1; wl = 0; }
    };
    while ((got = fread(buf, 1, sizeof buf, stdin)) > 0) {
        for (size_t i = 0; i < got; ++i) {
            char c = buf[i];
            if (c == '\t' && first_field) { wl = 0; first_field = false; continue; }  // это был id
            if (c == ' ' || c == '\r' || c == '\t') { flush_word(); first_field = false; continue; }
            if (c == '\n') {
                flush_word();
                if (!line_empty) docs += 1;
                first_field = true; line_empty = true;
                continue;
            }
            line_empty = false;
            if (wl < sizeof word) word[wl++] = c;
        }
    }
    flush_word();
    if (!line_empty) docs += 1;

    // Собираем указатели и сортируем.
    size_t n = t.size;
    Entry** arr = (Entry**)xmalloc((n ? n : 1) * sizeof(Entry*));
    Entry** tmp = (Entry**)xmalloc((n ? n : 1) * sizeof(Entry*));
    size_t k = 0;
    for (size_t i = 0; i < t.cap; ++i)
        if (t.slots[i].term) arr[k++] = &t.slots[i];

    Entry** sorted = merge_sort(arr, tmp, n);   // результат — в одном из двух буферов

    static char outbuf[1 << 20];
    setvbuf(stdout, outbuf, _IOFBF, sizeof outbuf);
    unsigned long long hapax = 0;
    for (size_t i = 0; i < n; ++i) {
        printf("%zu\t%llu\t%llu\t%s\n", i + 1, sorted[i]->freq, sorted[i]->df, sorted[i]->term);
        if (sorted[i]->freq == 1) hapax += 1;
    }
    fflush(stdout);
    fprintf(stderr, "documents:      %llu\n", docs);
    fprintf(stderr, "tokens:         %llu\n", tokens);
    fprintf(stderr, "distinct terms: %zu\n", n);
    fprintf(stderr, "hapax legomena: %llu (%.1f%%)\n", hapax, n ? 100.0 * hapax / n : 0.0);
    return 0;
}
#endif  // UNIT_TEST

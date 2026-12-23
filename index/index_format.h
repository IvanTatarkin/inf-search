// ЛР7. Бинарный формат булева индекса (без STL). Общий для индексатора и поиска.
//
// Все числа — фиксированной разрядности, порядок байт little-endian (запись и чтение
// побайтно, не зависят от платформы). Смещения — 64-битные, поэтому индекс может быть > 4 ГБ.
//
//   Заголовок (64 байта)
//     0  char[4] magic = "IRBI"      4  u32 version = 1     8  u32 flags (бит 0 — стемминг)
//    12  u32 n_docs                 16  u32 n_terms        20  u32 reserved
//    24  u64 docs_off   — таблица документов
//    32  u64 docstr_off — строки документов (заголовки и URL)
//    40  u64 dict_off   — словарь терминов
//    48  u64 post_off   — списки документов (posting lists)
//    56  u64 str_off    — строки терминов
//
//   Документ (24 байта), по возрастанию doc_id:
//     u32 doc_id, u32 source (0 — ru.wikipedia, 1 — history.ru), u64 смещение строк
//     от docstr_off, u32 длина заголовка, u32 длина URL (URL идёт сразу за заголовком)
//
//   Термин (32 байта), по возрастанию байтов термина — для двоичного поиска:
//     u64 смещение строки от str_off, u32 длина, u32 df (число документов),
//     u64 смещение списка от post_off, u64 reserved (под координаты в следующих ЛР)
//
//   Список документов термина: df × u32 doc_id по возрастанию.
//
// Расширение формата: новая версия поднимает version, новые данные (координаты, веса,
// сжатые списки) ссылаются из reserved-полей и добавляются новыми секциями в конце файла.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

namespace idx {

const char MAGIC[4] = {'I', 'R', 'B', 'I'};
const uint32_t VERSION = 1;
const uint32_t FLAG_STEMMED = 1;
const size_t HEADER_SIZE = 64, DOC_SIZE = 24, TERM_SIZE = 32;

inline void put_u32(unsigned char* p, uint32_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}
inline void put_u64(unsigned char* p, uint64_t v) {
    put_u32(p, (uint32_t)v);
    put_u32(p + 4, (uint32_t)(v >> 32));
}
inline uint32_t get_u32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint64_t get_u64(const unsigned char* p) {
    return (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
}

// Сравнение строк терминов по байтам (как при сортировке словаря).
inline int cmp_bytes(const char* a, size_t la, const char* b, size_t lb) {
    int c = memcmp(a, b, la < lb ? la : lb);
    if (c) return c;
    return la < lb ? -1 : (la > lb ? 1 : 0);
}

// ---- чтение индекса ----------------------------------------------------------
struct DocInfo {
    uint32_t id, source;
    const char* title;
    uint32_t title_len;
    const char* url;
    uint32_t url_len;
};

struct Index {
    unsigned char* data = nullptr;
    uint64_t size = 0;
    uint32_t version = 0, flags = 0, n_docs = 0, n_terms = 0;
    const unsigned char *docs = nullptr, *docstr = nullptr, *dict = nullptr, *post = nullptr, *str = nullptr;

    bool stemmed() const { return (flags & FLAG_STEMMED) != 0; }

    DocInfo doc_at(uint32_t k) const {
        const unsigned char* e = docs + (uint64_t)k * DOC_SIZE;
        DocInfo d;
        d.id = get_u32(e);
        d.source = get_u32(e + 4);
        const char* s = (const char*)(docstr + get_u64(e + 8));
        d.title_len = get_u32(e + 16);
        d.url_len = get_u32(e + 20);
        d.title = s;
        d.url = s + d.title_len;
        return d;
    }

    // Документ по doc_id (двоичный поиск); false — нет такого.
    bool find_doc(uint32_t id, DocInfo* out) const {
        uint32_t lo = 0, hi = n_docs;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            uint32_t v = get_u32(docs + (uint64_t)mid * DOC_SIZE);
            if (v < id) lo = mid + 1; else hi = mid;
        }
        if (lo < n_docs && get_u32(docs + (uint64_t)lo * DOC_SIZE) == id) { *out = doc_at(lo); return true; }
        return false;
    }

    const char* term_at(uint32_t k, uint32_t* len) const {
        const unsigned char* e = dict + (uint64_t)k * TERM_SIZE;
        *len = get_u32(e + 8);
        return (const char*)(str + get_u64(e));
    }

    // Термин (двоичный поиск по словарю). Возвращает df и указатель на список doc_id
    // (df × u32 little-endian) или false, если термина нет.
    bool find_term(const char* t, size_t len, uint32_t* df, const unsigned char** list) const {
        uint32_t lo = 0, hi = n_terms;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2, ml;
            const char* ms = term_at(mid, &ml);
            int c = cmp_bytes(ms, ml, t, len);
            if (c < 0) lo = mid + 1; else hi = mid;
        }
        if (lo >= n_terms) return false;
        uint32_t ml;
        const char* ms = term_at(lo, &ml);
        if (cmp_bytes(ms, ml, t, len) != 0) return false;
        const unsigned char* e = dict + (uint64_t)lo * TERM_SIZE;
        *df = get_u32(e + 12);
        *list = post + get_u64(e + 16);
        return true;
    }
};

// Загружает индекс целиком в память. false и текст ошибки в err — если файл не индекс.
inline bool load(const char* path, Index& ix, char* err, size_t errlen) {
    FILE* f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "не удалось открыть %s", path); return false; }
    fseek(f, 0, SEEK_END);
#ifdef _WIN32
    long long sz = _ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
#else
    long long sz = ftello(f);
    fseeko(f, 0, SEEK_SET);
#endif
    if (sz < (long long)HEADER_SIZE) { fclose(f); snprintf(err, errlen, "файл слишком мал"); return false; }
    ix.data = (unsigned char*)malloc((size_t)sz);
    if (!ix.data) { fclose(f); snprintf(err, errlen, "не хватает памяти"); return false; }
    size_t got = fread(ix.data, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { snprintf(err, errlen, "ошибка чтения"); return false; }
    ix.size = (uint64_t)sz;
    if (memcmp(ix.data, MAGIC, 4) != 0) { snprintf(err, errlen, "это не файл индекса (magic)"); return false; }
    ix.version = get_u32(ix.data + 4);
    if (ix.version != VERSION) { snprintf(err, errlen, "неподдерживаемая версия %u", ix.version); return false; }
    ix.flags = get_u32(ix.data + 8);
    ix.n_docs = get_u32(ix.data + 12);
    ix.n_terms = get_u32(ix.data + 16);
    uint64_t offs[5];
    for (int k = 0; k < 5; ++k) {
        offs[k] = get_u64(ix.data + 24 + 8 * k);
        if (offs[k] > ix.size) { snprintf(err, errlen, "повреждён заголовок"); return false; }
    }
    ix.docs = ix.data + offs[0];
    ix.docstr = ix.data + offs[1];
    ix.dict = ix.data + offs[2];
    ix.post = ix.data + offs[3];
    ix.str = ix.data + offs[4];
    return true;
}

inline void unload(Index& ix) { free(ix.data); ix = Index(); }

}  // namespace idx

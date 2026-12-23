// ЛР8. Булев поиск — утилита командной строки (без STL).
//
// Запуск:  search [--index data/index.bin] [--format full|ids|count] [--limit N]
// Запросы читаются со стандартного ввода, по одному на строку; результаты — в stdout:
//
//   QUERY⇥<запрос>
//   FOUND⇥<число документов>⇥<время, мс>
//   <doc_id>⇥<источник>⇥<заголовок>⇥<url>      — формат full (по умолчанию)
//   <doc_id>                                   — формат ids
//                                              — формат count: только строка FOUND
//   (пустая строка — конец ответа на запрос)
//
// При синтаксической ошибке вместо FOUND печатается «ERROR⇥<описание>».
// --limit N — выводить не больше N документов (0 — все, по умолчанию).
// Если индекс построен со стеммингом (ЛР4), слова запроса тоже приводятся к основам.
// После каждого ответа stdout сбрасывается — веб-интерфейс держит процесс открытым.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "boolean.h"
#include "../common/timer.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char* SOURCES[] = {"ru.wikipedia", "history.ru", "other"};

int main(int argc, char** argv) {
    const char* index_path = "data/index.bin";
    int format = 0;          // 0 full, 1 ids, 2 count
    unsigned long limit = 0;
    for (int a = 1; a < argc; ++a) {
        if (!strcmp(argv[a], "--index") && a + 1 < argc) index_path = argv[++a];
        else if (!strcmp(argv[a], "--limit") && a + 1 < argc) limit = strtoul(argv[++a], nullptr, 10);
        else if (!strcmp(argv[a], "--format") && a + 1 < argc) {
            const char* f = argv[++a];
            if (!strcmp(f, "full")) format = 0;
            else if (!strcmp(f, "ids")) format = 1;
            else if (!strcmp(f, "count")) format = 2;
            else { fprintf(stderr, "неизвестный формат: %s\n", f); return 2; }
        } else {
            fprintf(stderr, "usage: search [--index FILE] [--format full|ids|count] [--limit N] < queries\n");
            return 2;
        }
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    double t0 = now_sec();
    idx::Index ix;
    char err[256];
    if (!idx::load(index_path, ix, err, sizeof err)) {
        fprintf(stderr, "индекс %s: %s\n", index_path, err);
        return 1;
    }
    bs::Engine engine;
    engine.init(&ix);
    fprintf(stderr, "index: %s, %u docs, %u terms, %s, loaded in %.3f s\n", index_path, ix.n_docs, ix.n_terms,
            ix.stemmed() ? "stemmed" : "plain", now_sec() - t0);

    static char line[1 << 16];
    unsigned long long queries = 0;
    double total = 0, worst = 0;
    while (fgets(line, sizeof line, stdin)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        printf("QUERY\t%s\n", line);

        double q0 = now_sec();
        bs::List res;
        bool ok = bs::evaluate(engine, line, n, &res, err, sizeof err);
        double ms = (now_sec() - q0) * 1000.0;
        ++queries;
        total += ms;
        if (ms > worst) worst = ms;

        if (!ok) {
            printf("ERROR\t%s\n\n", err);
            fflush(stdout);
            continue;
        }
        printf("FOUND\t%u\t%.3f\n", res.n, ms);
        uint32_t shown = (limit && limit < res.n) ? (uint32_t)limit : res.n;
        if (format != 2) {
            for (uint32_t k = 0; k < shown; ++k) {
                if (format == 1) { printf("%u\n", res.d[k]); continue; }
                idx::DocInfo d;
                if (!ix.find_doc(res.d[k], &d)) { printf("%u\t?\t?\t?\n", res.d[k]); continue; }
                printf("%u\t%s\t%.*s\t%.*s\n", d.id, SOURCES[d.source < 2 ? d.source : 2],
                       (int)d.title_len, d.title, (int)d.url_len, d.url);
            }
        }
        printf("\n");
        fflush(stdout);
        bs::free_list(res);
    }
    if (queries)
        fprintf(stderr, "queries: %llu, total %.3f ms, avg %.3f ms, max %.3f ms\n",
                queries, total, total / queries, worst);
    return 0;
}

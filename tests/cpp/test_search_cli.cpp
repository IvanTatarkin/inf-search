// Тесты утилиты булева поиска (ЛР8) и поиска по стем-индексу (ЛР4).
// Запуск из корня проекта, после сборки bin/indexer и bin/search.
#include "unit.h"
#include "cli.h"
#include <cstdint>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

static const char* INDEXER = CLI_BIN("indexer");
static const char* SEARCH = CLI_BIN("search");

struct Ans {
    bool error = false;
    int found = -1;
    uint32_t ids[8] = {};
    int n = 0;
};

static Ans ask(const char* args, const char* query) {
    char buf[512];
    size_t n = strlen(query);
    memcpy(buf, query, n);
    buf[n++] = '\n';
    cli::Result r = cli::run(SEARCH, args, buf, n);
    Ans a;
    if (r.code != 0 || !r.out) { a.error = true; cli::free_result(r); return a; }
    const char* p = r.out;
    while (*p) {
        const char* e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len >= 6 && memcmp(p, "ERROR\t", 6) == 0) a.error = true;
        else if (len >= 6 && memcmp(p, "FOUND\t", 6) == 0) a.found = atoi(p + 6);
        else if (len && p[0] >= '0' && p[0] <= '9' && a.n < 8) a.ids[a.n++] = (uint32_t)strtoul(p, nullptr, 10);
        if (!e) break;
        p = e + 1;
    }
    cli::free_result(r);
    return a;
}

static bool ids_are(const Ans& a, uint32_t x) { return a.n == 1 && a.ids[0] == x; }
static bool ids_are(const Ans& a, uint32_t x, uint32_t y) {
    return a.n == 2 && a.ids[0] == x && a.ids[1] == y;
}

int main() {
#ifdef _WIN32
    _mkdir("tests/tmp");
#else
    mkdir("tests/tmp", 0755);
#endif
    FILE* f = fopen("tests/tmp/s_docs.tsv", "wb");
    fputs("doc_id\tsource\turl\ttitle\n"
          "1\tru.wikipedia\thttps://ru.wikipedia.org/wiki/A\tКуликовская битва\n"
          "2\thistory.ru\thttps://history.ru/b\tЛедовое побоище\n"
          "3\tru.wikipedia\thttps://ru.wikipedia.org/wiki/C\tПамятник\n", f);
    fclose(f);
    f = fopen("tests/tmp/s_tokens.txt", "wb");
    fputs("1\tкуликовской битвы\n"
          "2\tледового побоища все\n"
          "3\tпамятник куликовской битве\n", f);
    fclose(f);
    cli::Result b1 = cli::run(INDEXER, "tests/tmp/s_tokens.txt tests/tmp/s_docs.tsv tests/tmp/s_plain.bin", "", 0);
    cli::Result b2 = cli::run(INDEXER, "tests/tmp/s_tokens.txt tests/tmp/s_docs.tsv tests/tmp/s_stem.bin --stem", "", 0);
    if (b1.code != 0 || b2.code != 0) {
        fprintf(stderr, "не собрался тестовый индекс: %d %d\n", b1.code, b2.code);
        return 1;
    }
    cli::free_result(b1);
    cli::free_result(b2);

    const char* plain = "--index tests/tmp/s_plain.bin --format ids";
    const char* stem = "--index tests/tmp/s_stem.bin --format ids";

    TEST("LAB8-01", "пробел между словами — И") {
        Ans a = ask(plain, "куликовской битвы");
        CHECK(!a.error);
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 1));
    }
    TEST("LAB8-02", "&& — тоже И") {
        Ans a = ask(plain, "куликовской && битве");
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 3));
    }
    TEST("LAB8-03", "|| — ИЛИ") {
        Ans a = ask(plain, "ледового || памятник");
        CHECK_EQ(2, a.found);
        CHECK(ids_are(a, 2, 3));
    }
    TEST("LAB8-04", "И выше ИЛИ: ледового || куликовской битвы") {
        Ans a = ask(plain, "ледового || куликовской битвы");
        CHECK_EQ(2, a.found);
        CHECK(ids_are(a, 1, 2));
    }
    TEST("LAB8-05", "скобки меняют приоритет") {
        Ans a = ask(plain, "(ледового || куликовской) битвы");
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 1));
    }
    TEST("LAB8-06", "отрицание снимает документы") {
        Ans a = ask(plain, "куликовской !памятник");
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 1));
    }
    TEST("LAB8-07", "двойное отрицание") {
        Ans a = ask(plain, "!!памятник");
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 3));
    }
    TEST("LAB8-08", "отрицание единственного термина — все остальные документы") {
        Ans a = ask(plain, "!ледового");
        CHECK_EQ(2, a.found);
        CHECK(ids_are(a, 1, 3));
    }
    TEST("LAB8-09", "неизвестный термин — пустая выдача") {
        Ans a = ask(plain, "абракадабра");
        CHECK(!a.error);
        CHECK_EQ(0, a.found);
        CHECK_EQ(0, a.n);
    }
    TEST("LAB8-10", "пустой запрос — пустая выдача, без ошибки") {
        Ans a = ask(plain, "");
        CHECK(!a.error);
        CHECK_EQ(0, a.found);
    }
    TEST("LAB8-11", "незакрытая скобка — ERROR") {
        Ans a = ask(plain, "(куликовской");
        CHECK(a.error);
    }
    TEST("LAB8-12", "лишняя закрывающая скобка — ERROR") {
        Ans a = ask(plain, "куликовской)");
        CHECK(a.error);
    }
    TEST("LAB8-13", "ё в запросе приводится к е") {
        Ans a = ask(plain, "всё");
        CHECK_EQ(1, a.found);
        CHECK(ids_are(a, 2));
    }
    TEST("LAB8-14", "--limit ограничивает выдачу, но не число найденных") {
        Ans a = ask("--index tests/tmp/s_plain.bin --format ids --limit 1", "куликовской");
        CHECK_EQ(2, a.found);
        CHECK_EQ(1, a.n);
        CHECK_EQ(1, a.ids[0]);
    }
    TEST("LAB8-15", "--format full отдаёт источник, заголовок и URL") {
        cli::Result r = cli::run(SEARCH, "--index tests/tmp/s_plain.bin --format full",
                                 "ледового\n", strlen("ледового\n"));
        CHECK_EQ(0, r.code);
        CHECK(r.out && strstr(r.out, "2\thistory.ru\tЛедовое побоище\thttps://history.ru/b"));
        cli::free_result(r);
    }
    TEST("LAB4-03", "другая словоформа находится только по индексу со стеммингом") {
        Ans plain_ans = ask(plain, "куликовская");
        Ans stem_ans = ask(stem, "куликовская");
        CHECK_EQ(0, plain_ans.found);
        CHECK_EQ(2, stem_ans.found);
        CHECK(ids_are(stem_ans, 1, 3));
    }
    TEST("LAB4-04", "стемминг сливает битвы и битве") {
        Ans a = ask(stem, "битва");
        CHECK_EQ(2, a.found);
        CHECK(ids_are(a, 1, 3));
    }
    return unit::summary();
}

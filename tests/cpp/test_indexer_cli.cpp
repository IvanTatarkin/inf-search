// Тесты утилиты индексатора (ЛР7) и режима стемминга (ЛР4).
// Собирают маленький индекс командой bin/indexer и читают его через index_format.h.
// Запуск из корня проекта, после сборки bin/indexer.
#include "unit.h"
#include "cli.h"
#include "../../index/index_format.h"

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

static const char* INDEXER = CLI_BIN("indexer");
static const char* DOCS = "tests/tmp/docs.tsv";
static const char* TOKS = "tests/tmp/tokens.txt";
static const char* PLAIN = "tests/tmp/plain.bin";
static const char* STEM = "tests/tmp/stem.bin";

static void write_file(const char* path, const char* data) {
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "не удалось записать %s\n", path); exit(1); }
    fwrite(data, 1, strlen(data), f);
    fclose(f);
}

static bool term_ids(idx::Index& ix, const char* t, uint32_t* df, uint32_t* ids, uint32_t cap) {
    const unsigned char* list;
    if (!ix.find_term(t, strlen(t), df, &list)) return false;
    uint32_t n = *df < cap ? *df : cap;
    for (uint32_t k = 0; k < n; ++k) ids[k] = idx::get_u32(list + 4 * (size_t)k);
    return true;
}

int main() {
#ifdef _WIN32
    _mkdir("tests/tmp");
#else
    mkdir("tests/tmp", 0755);
#endif
    write_file(DOCS,
               "doc_id\tsource\turl\ttitle\n"
               "1\tru.wikipedia\thttps://ru.wikipedia.org/wiki/A\tКуликовская битва\n"
               "2\thistory.ru\thttps://history.ru/b\tЛедовое побоище\n"
               "3\tru.wikipedia\thttps://ru.wikipedia.org/wiki/C\tПамятник\n");
    // «битвы» дважды в одном документе — в списке документ должен быть один раз.
    write_file(TOKS,
               "1\tкуликовской битвы битвы\n"
               "2\tледового побоища\n"
               "3\tпамятник куликовской битве\n");

    cli::Result built = cli::run(INDEXER, "tests/tmp/tokens.txt tests/tmp/docs.tsv tests/tmp/plain.bin", "", 0);
    idx::Index ix;
    char err[256] = {0};
    bool loaded = built.code == 0 && idx::load(PLAIN, ix, err, sizeof err);

    uint32_t df = 0, ids[4] = {0, 0, 0, 0};
    TEST("LAB7-01", "индекс строится, в заголовке версия и число документов") {
        CHECK_EQ(0, built.code);
        CHECK(loaded);
        CHECK_EQ(1, ix.version);
        CHECK_EQ(3, ix.n_docs);
        CHECK(!ix.stemmed());
    }
    TEST("LAB7-02", "термин находится двоичным поиском, список doc_id по возрастанию") {
        CHECK(loaded);
        CHECK(term_ids(ix, "куликовской", &df, ids, 4));
        CHECK_EQ(2, df);
        CHECK_EQ(1, ids[0]);
        CHECK_EQ(3, ids[1]);
    }
    TEST("LAB7-03", "повтор токена в одном документе не увеличивает df") {
        CHECK(loaded);
        CHECK(term_ids(ix, "битвы", &df, ids, 4));
        CHECK_EQ(1, df);
        CHECK_EQ(1, ids[0]);
    }
    TEST("LAB7-04", "у документа сохраняются источник, заголовок и URL") {
        CHECK(loaded);
        idx::DocInfo d{};
        CHECK(ix.find_doc(2, &d));
        CHECK_EQ(1, d.source);
        CHECK(d.title_len == strlen("Ледовое побоище") && memcmp(d.title, "Ледовое побоище", d.title_len) == 0);
        CHECK(d.url_len == strlen("https://history.ru/b") && memcmp(d.url, "https://history.ru/b", d.url_len) == 0);
    }
    TEST("LAB7-05", "нет файла токенов — ненулевой код возврата") {
        cli::Result r = cli::run(INDEXER, "tests/tmp/no-such-tokens.txt tests/tmp/docs.tsv tests/tmp/nope.bin", "", 0);
        CHECK(r.code != 0);
        cli::free_result(r);
    }
    uint32_t plain_terms = loaded ? ix.n_terms : 0;
    idx::unload(ix);

    cli::Result stemmed = cli::run(INDEXER, "tests/tmp/tokens.txt tests/tmp/docs.tsv tests/tmp/stem.bin --stem", "", 0);
    idx::Index sx;
    bool sloaded = stemmed.code == 0 && idx::load(STEM, sx, err, sizeof err);
    TEST("LAB4-01", "стемминг при индексации сливает словоформы в одну основу") {
        CHECK_EQ(0, stemmed.code);
        CHECK(sloaded);
        CHECK(sx.stemmed());
        const unsigned char* dummy = nullptr;
        CHECK(!sx.find_term("куликовской", strlen("куликовской"), &df, &dummy));
        CHECK(term_ids(sx, "куликовск", &df, ids, 4));
        CHECK_EQ(2, df);
        CHECK_EQ(1, ids[0]);
        CHECK_EQ(3, ids[1]);
        CHECK(term_ids(sx, "битв", &df, ids, 4));
        CHECK_EQ(2, df);
    }
    TEST("LAB4-02", "основ меньше, чем исходных терминов") {
        CHECK(sloaded);
        CHECK(plain_terms == 6);
        CHECK(sx.n_terms < plain_terms);
    }
    idx::unload(sx);
    cli::free_result(built);
    cli::free_result(stemmed);
    return unit::summary();
}

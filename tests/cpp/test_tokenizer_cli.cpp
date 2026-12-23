// Функциональные тесты утилиты токенизатора (ЛР3) на C++.
// Запускают готовую программу bin/tokenizer как утилиту командной строки: подают текст
// на стандартный вход и проверяют результат ПО ТОКЕНАМ — число токенов и каждый токен
// по отдельности; номер документа, статистика и код возврата проверяются отдельно.
// Сборка:  g++ -std=c++17 -O2 -Wall -Wextra -o bin/test_tokenizer_cli tests/cpp/test_tokenizer_cli.cpp
// Запуск — из корня проекта, после сборки bin/tokenizer.
#include "unit.h"
#include "cli.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char* TOKENIZER = CLI_BIN("tokenizer");

// Токенизировать одну строку (без номера документа) и проверить токены по одному.
static void line_case(const char* id, const char* name, const char* input,
                      const char* const* expected, size_t n) {
    size_t len = strlen(input);
    char* buf = (char*)malloc(len + 2);
    memcpy(buf, input, len);
    buf[len] = '\n';
    buf[len + 1] = 0;
    cli::Result r = cli::run(TOKENIZER, "", buf, len + 1);
    TEST(id, name) {
        CHECK_EQ(0, r.code);
        unit::check_tokens(__LINE__, r.out, expected, n);
    }
    cli::free_result(r);
    free(buf);
}

// LINE_CASE("LAB3-01", "название", "вход", "токен1", "токен2", ...)
#define LINE_CASE(ID, NAME, INPUT, ...) do { \
    const char* const exp_[] = {__VA_ARGS__}; \
    line_case(ID, NAME, INPUT, exp_, sizeof exp_ / sizeof exp_[0]); } while (0)

// Строка вывода номер k (с 0) или nullptr, если строк меньше.
static const char* nth_line(const char* out, int k) {
    const char* p = out;
    for (int i = 0; i < k && p; ++i) {
        p = strchr(p, '\n');
        if (p) ++p;
    }
    return (p && *p) ? p : nullptr;
}

static int count_lines(const char* out) {
    int n = 0;
    for (const char* p = out; *p; ++p) n += (*p == '\n');
    return n;
}

// Проверить строку вывода «id⇥токены»: номер документа и токены по одному.
static void check_doc_line(int line, const char* out, int k, const char* id,
                           const char* const* exp, size_t n) {
    const char* l = nth_line(out, k);
    size_t idl = strlen(id);
    if (!l || strncmp(l, id, idl) != 0 || l[idl] != '\t') {
        unit::ok = false;
        unit::note("       строка %d: строка вывода %d должна начинаться с «%s⇥»\n", line, k + 1, id);
        return;
    }
    unit::check_tokens(line, l + idl + 1, exp, n);
}

#define CHECK_DOC(out, k, id, ...) do { \
    const char* const exp_[] = {__VA_ARGS__}; \
    check_doc_line(__LINE__, out, k, id, exp_, sizeof exp_ / sizeof exp_[0]); } while (0)

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // На вход — фраза. Выход режется по пробелам: проверяются число токенов
    // и каждый токен отдельно. Вся строка целиком токеном не считается.
    LINE_CASE("LAB3-01", "простые слова, нижний регистр", "Пётр Первый ПРАВИЛ",
              "петр", "первый", "правил");
    LINE_CASE("LAB3-02", "пунктуация — разделитель", "Москва, Тверь; Новгород.",
              "москва", "тверь", "новгород");
    LINE_CASE("LAB3-03", "дефисные слова", "северо-западный по-видимому",
              "северо-западный", "по-видимому");
    LINE_CASE("LAB3-04", "тире (—) разделяет", "1941—1945 гг.",
              "1941", "1945", "гг");
    LINE_CASE("LAB3-05", "буквенно-цифровые обозначения", "Ту-154 и Т-34",
              "ту-154", "и", "т-34");
    LINE_CASE("LAB3-06", "апостроф внутри слова", "д’Артаньян O'Neill",
              "д'артаньян", "o'neill");
    LINE_CASE("LAB3-07", "десятичные числа и даты", "3,14 и 12.04.1961",
              "3,14", "и", "12.04.1961");
    LINE_CASE("LAB3-08", "точка в конце числа не склеивается", "в 1812. Затем",
              "в", "1812", "затем");
    LINE_CASE("LAB3-09", "ё -> е", "Ёлка, ещё",
              "елка", "еще");
    // \xC2\xAD — мягкий перенос (U+00AD), \xCC\x81 — знак ударения (U+0301), в байтах UTF-8
    LINE_CASE("LAB3-10", "мягкий перенос и знак ударения удаляются", "исто\xC2\xADрия Ро\xCC\x81ссия",
              "история", "россия");
    LINE_CASE("LAB3-11", "латиница и греческий", "Carolus Magnus Ἀλέξανδρος",
              "carolus", "magnus", "ἀλέξανδρος");
    LINE_CASE("LAB3-12", "кавычки и скобки", "«Слово о полку» (XII в.)",
              "слово", "о", "полку", "xii", "в");
    LINE_CASE("LAB3-13", "висячий дефис не входит в токен", "-слово слово- -",
              "слово", "слово");
    line_case("LAB3-14", "пустая строка", "", nullptr, 0);
    line_case("LAB3-15", "только разделители", " ... — !!! ", nullptr, 0);
    LINE_CASE("LAB3-16", "двойной дефис разделяет", "война--мир",
              "война", "мир");

    // ------------------------------------------------- формат, статистика, ключи
    {
        const char* in = "7\tКарл Великий\n8\tКарл\n";
        cli::Result r = cli::run(TOKENIZER, "", in, strlen(in));
        TEST("LAB3-17", "doc_id сохраняется") {
            CHECK_EQ(2, count_lines(r.out));
            CHECK_DOC(r.out, 0, "7", "карл", "великий");
            CHECK_DOC(r.out, 1, "8", "карл");
        }
        TEST("LAB3-18", "статистика: 3 токена, ср. длина (4+7+4)/3 = 5.000") {
            CHECK(strstr(r.err, "tokens:           3\n") != nullptr);
            CHECK(strstr(r.err, "avg token length: 5.000 chars") != nullptr);
        }
        cli::free_result(r);
    }
    {
        const char* in = "1\tа\n2\tб\n3\tв\n";
        cli::Result r = cli::run(TOKENIZER, "--limit 2", in, strlen(in));
        TEST("LAB3-19", "--limit N") {
            CHECK_EQ(2, count_lines(r.out));        // третий документ не обработан
            CHECK_DOC(r.out, 0, "1", "а");
            CHECK_DOC(r.out, 1, "2", "б");
        }
        cli::free_result(r);
    }

    // ------------------------------------------------- граничные случаи
    {
        // «история » × 200 000 в одной строке — 1,6 МБ; каждый из 200 000 токенов должен быть «история»
        const char* word = "история ";
        size_t wl = strlen(word), count = 200000;
        size_t n = 2 + wl * count + 1;
        char* in = (char*)malloc(n + 1);
        memcpy(in, "1\t", 2);
        for (size_t k = 0; k < count; ++k) memcpy(in + 2 + k * wl, word, wl);
        in[n - 1] = '\n';
        in[n] = 0;
        cli::Result r = cli::run(TOKENIZER, "", in, n);
        size_t tokens = 0, wrong = 0;
        const char* body = strchr(r.out, '\t');
        if (body) {
            const char* p = body + 1;
            const size_t tl = strlen("история");
            while (*p && *p != '\n') {
                const char* s = p;
                while (*p && *p != ' ' && *p != '\n') ++p;
                if ((size_t)(p - s) != tl || memcmp(s, "история", tl) != 0) ++wrong;
                ++tokens;
                while (*p == ' ') ++p;
            }
        }
        TEST("LAB3-20", "очень длинная строка (1.6 МБ) обрабатывается целиком") {
            CHECK_EQ(0, r.code);
            CHECK_EQ(200000, tokens);
            CHECK_EQ(0, wrong);                      // каждый токен — «история»
        }
        cli::free_result(r);
        free(in);
    }
    {
        const char in[] = "1\t\xd0\xb0\xff\xd0\xb1 ok\n";   // «а», битый байт 0xFF, «б»
        cli::Result r = cli::run(TOKENIZER, "", in, sizeof in - 1);
        TEST("LAB3-21", "битый UTF-8 — разделитель, без падения") {
            CHECK_EQ(0, r.code);
            CHECK_DOC(r.out, 0, "1", "а", "б", "ok");
        }
        cli::free_result(r);
    }
    return unit::summary();
}

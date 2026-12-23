// Функциональные тесты утилиты частотного словаря (ЛР5) на C++, без STL.
// Запускают готовую программу bin/termfreq как утилиту командной строки и проверяют
// выход: строки «ранг⇥частота⇥df⇥термин» и статистику в stderr.
// Сборка:  g++ -std=c++17 -O2 -Wall -Wextra -o bin/test_termfreq_cli tests/cpp/test_termfreq_cli.cpp
// Запуск — из корня проекта, после сборки bin/termfreq.
#include "unit.h"
#include "cli.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char* TERMFREQ = CLI_BIN("termfreq");

static cli::Result run_tf(const char* input, size_t n) { return cli::run(TERMFREQ, "", input, n); }

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    {
        const char* in = "1\tа б а в а б\n2\tа г\n";
        cli::Result r = run_tf(in, strlen(in));
        TEST("LAB5-01", "частоты, df и сортировка по убыванию") {
            CHECK_EQ(0, r.code);
            CHECK_STR("1\t4\t2\tа\n2\t2\t1\tб\n3\t1\t1\tв\n4\t1\t1\tг\n", r.out);
        }
        TEST("LAB5-02", "статистика: документы/токены/термины") {
            CHECK(strstr(r.err, "documents:      2\n") != nullptr);
            CHECK(strstr(r.err, "tokens:         8\n") != nullptr);
            CHECK(strstr(r.err, "distinct terms: 4\n") != nullptr);
        }
        cli::free_result(r);
    }
    {
        const char* in = "x y\nx\n";
        cli::Result r = run_tf(in, strlen(in));
        TEST("LAB5-03", "вход без doc_id") {
            CHECK_STR("1\t2\t2\tx\n2\t1\t1\ty\n", r.out);
        }
        cli::free_result(r);
    }
    {
        cli::Result r = run_tf("", 0);
        TEST("LAB5-04", "пустой вход") {
            CHECK_EQ(0, r.code);
            CHECK_EQ(0, r.out_len);
        }
        cli::free_result(r);
    }
    {
        // 200 000 токенов: термины w0 … w4999, каждый по 40 раз
        size_t cap = 2 + 200000 * 7 + 2, n = 0;
        char* in = (char*)malloc(cap);
        n += (size_t)snprintf(in, cap, "1\t");
        for (int k = 0; k < 200000; ++k)
            n += (size_t)snprintf(in + n, cap - n, k ? " w%d" : "w%d", k % 5000);
        in[n++] = '\n';
        cli::Result r = run_tf(in, n);

        // разбор строк вывода: ранг ⇥ частота ⇥ df ⇥ термин
        size_t lines = 0;
        bool all40 = true, ordered = true;
        const char* prev = nullptr;
        size_t prev_len = 0;
        for (char* line = r.out; line && *line;) {
            char* nl = strchr(line, '\n');
            if (!nl) break;
            char* t1 = strchr(line, '\t');
            char* t2 = t1 ? strchr(t1 + 1, '\t') : nullptr;
            char* t3 = t2 ? strchr(t2 + 1, '\t') : nullptr;
            if (!t3 || t3 > nl) { all40 = false; break; }
            if (strtoul(t1 + 1, nullptr, 10) != 40) all40 = false;
            const char* term = t3 + 1;
            size_t tl = (size_t)(nl - term);
            if (prev) {   // при равной частоте — по алфавиту (побайтно)
                size_t m = prev_len < tl ? prev_len : tl;
                int c = memcmp(prev, term, m);
                if (c > 0 || (c == 0 && prev_len > tl)) ordered = false;
            }
            prev = term; prev_len = tl;
            ++lines;
            line = nl + 1;
        }
        TEST("LAB5-05", "рост хеш-таблицы: 5000 терминов по 40 вхождений") {
            CHECK_EQ(5000, lines);
            CHECK(all40);
        }
        TEST("LAB5-06", "при равных частотах — лексикографический порядок") {
            CHECK(ordered);
        }
        cli::free_result(r);
        free(in);
    }
    return unit::summary();
}

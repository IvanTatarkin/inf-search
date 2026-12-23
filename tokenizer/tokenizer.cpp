// ЛР3. Токенизатор.
//
// Вход (stdin, UTF-8): по строке на документ. Если в строке есть табуляция, то всё до
// первой табуляции — идентификатор документа, он копируется в выход как есть.
// Выход (stdout): "<doc_id>\t<токен> <токен> ..." (или просто токены, если id нет).
// Статистика — в stderr.
//
// Правила (подробно — в отчёте):
//  1. Токен — максимальная последовательность «словесных» символов: буквы (кириллица,
//     латиница вкл. расширенную, греческий) и цифры.
//  2. Внутри токена допускаются соединители, если с обеих сторон словесные символы:
//       '-'  (дефис)         : северо-западный, ту-154, XVIII-XIX
//       '\'' и '’' (апостроф): д’артаньян, o'neill
//       '.' и ','  между цифрами: 1.5, 3,14, 12.04.1961
//  3. Нормализация: нижний регистр; ё -> е; удаляются мягкий перенос (U+00AD),
//     знак ударения (U+0301) и нулевые пробелы (U+200B..U+200D).
//  4. Всё остальное (пробелы, пунктуация, тире —, кавычки, символы) — разделители.
//
// Ключи:  --no-output      только посчитать статистику (замер скорости)
//         --limit N        обработать первые N документов
//
// По правилам курса STL можно использовать только для токенизации — здесь это std::string.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <chrono>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../common/text.h"   // UTF-8, классы символов, правила выделения токенов

using namespace text;           // decode, is_letter, lower, ... — общие с индексатором и поиском

namespace {

inline void encode(unsigned cp, std::string& out) {
    char buf[4];
    int len = encode_utf8(cp, buf);
    out.append(buf, (size_t)len);
}

// ---- статистика ------------------------------------------------------------
struct Stats {
    unsigned long long docs = 0, tokens = 0, token_chars = 0, input_bytes = 0;
};

// Токенизирует text[0..n) и дописывает токены через пробел в out.
void tokenize(const unsigned char* s, size_t n, std::string& out, Stats& st) {
    // Предварительно декодируем строку в массив кодов: проще смотреть на соседей.
    static unsigned* cps = nullptr;
    static size_t cap = 0;
    if (n + 1 > cap) {
        cap = (n + 1) * 2;
        cps = (unsigned*)realloc(cps, cap * sizeof(unsigned));
        if (!cps) { fprintf(stderr, "out of memory\n"); exit(1); }
    }
    size_t m = decode_all(s, n, cps);   // игнорируемые символы (U+00AD, U+0301…) выброшены

    bool first = true;
    size_t i = 0, start, end;
    while (next_token(cps, m, i, start, end)) {
        if (!first) out.push_back(' ');
        first = false;
        for (size_t k = start; k < end; ++k) encode(norm_char(cps[k]), out);
        st.tokens += 1;
        st.token_chars += (end - start);
    }
}

}  // namespace

#ifndef UNIT_TEST   // юнит-тесты (tests/cpp/test_tokenizer.cpp) подключают файл без main
int main(int argc, char** argv) {
    bool output = true;
    long long limit = -1;
    for (int a = 1; a < argc; ++a) {
        if (!strcmp(argv[a], "--no-output")) output = false;
        else if (!strcmp(argv[a], "--limit") && a + 1 < argc) limit = atoll(argv[++a]);
        else { fprintf(stderr, "usage: tokenizer [--no-output] [--limit N] < in > out\n"); return 2; }
    }

#ifdef _WIN32
    // Двоичный режим: иначе Windows пишет \r\n и считает байт 0x1A концом файла.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    static char inbuf[1 << 20], outbuf[1 << 20];
    setvbuf(stdin, inbuf, _IOFBF, sizeof inbuf);
    setvbuf(stdout, outbuf, _IOFBF, sizeof outbuf);

    Stats st;
    std::string line, out;
    line.reserve(1 << 20);
    out.reserve(1 << 20);
    char chunk[1 << 16];
    auto t0 = std::chrono::steady_clock::now();

    bool eof = false;
    while (!eof && (limit < 0 || (long long)st.docs < limit)) {
        line.clear();
        // читаем строку произвольной длины
        for (;;) {
            if (!fgets(chunk, sizeof chunk, stdin)) { eof = true; break; }
            size_t len = strlen(chunk);
            line.append(chunk, len);
            if (len && chunk[len - 1] == '\n') break;
        }
        if (line.empty()) break;
        st.input_bytes += line.size();
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();

        out.clear();
        size_t body = 0;
        size_t tab = line.find('\t');
        if (tab != std::string::npos) {
            out.append(line, 0, tab + 1);
            body = tab + 1;
        }
        tokenize((const unsigned char*)line.data() + body, line.size() - body, out, st);
        st.docs += 1;
        if (output) {
            out.push_back('\n');
            fwrite(out.data(), 1, out.size(), stdout);
        }
    }
    fflush(stdout);
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double kb = st.input_bytes / 1024.0;
    fprintf(stderr, "documents:        %llu\n", st.docs);
    fprintf(stderr, "tokens:           %llu\n", st.tokens);
    fprintf(stderr, "avg token length: %.3f chars\n", st.tokens ? (double)st.token_chars / st.tokens : 0.0);
    fprintf(stderr, "input:            %.1f KB\n", kb);
    fprintf(stderr, "time:             %.3f s\n", sec);
    fprintf(stderr, "speed:            %.1f KB/s (%.3f us/KB)\n", sec > 0 ? kb / sec : 0.0,
            kb > 0 ? sec * 1e6 / kb : 0.0);
    return 0;
}
#endif  // UNIT_TEST

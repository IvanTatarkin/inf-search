// Запуск утилиты командной строки из теста на C++ (без STL).
//
//   cli::Result r = cli::run(TOKENIZER, "--limit 2", input, strlen(input));
//   r.out / r.out_len — stdout, r.err / r.err_len — stderr, r.code — код возврата
//
// Вход записывается во временный файл и подаётся программе через перенаправление
// «< файл», stdout и stderr перенаправляются в файлы — ровно так, как утилиту запускает
// пользователь. Тесты запускаются из корня проекта.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <sys/wait.h>
#endif

#ifdef _WIN32
#define CLI_BIN(name) "bin\\" name ".exe"
#define CLI_TMP(name) "bin\\" name
#else
#define CLI_BIN(name) "bin/" name
#define CLI_TMP(name) "bin/" name
#endif

namespace cli {

struct Result {
    char* out = nullptr;
    size_t out_len = 0;
    char* err = nullptr;
    size_t err_len = 0;
    int code = -1;
};

inline char* read_all(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) { *len = 0; return (char*)calloc(1, 1); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = (char*)malloc((size_t)n + 1);
    size_t r = fread(buf, 1, (size_t)n, f);
    buf[r] = 0;
    fclose(f);
    *len = r;
    return buf;
}

inline Result run(const char* exe, const char* args, const char* input, size_t input_len) {
    const char* in = CLI_TMP(".cli_in.tmp");
    const char* out = CLI_TMP(".cli_out.tmp");
    const char* err = CLI_TMP(".cli_err.tmp");
    FILE* f = fopen(in, "wb");
    if (f) { fwrite(input, 1, input_len, f); fclose(f); }

    char cmd[1024];
#ifdef _WIN32
    // cmd.exe снимает внешние кавычки, поэтому вся команда берётся в ещё одну пару
    snprintf(cmd, sizeof cmd, "\"\"%s\" %s < \"%s\" > \"%s\" 2> \"%s\"\"", exe, args, in, out, err);
    int code = system(cmd);
#else
    snprintf(cmd, sizeof cmd, "\"%s\" %s < \"%s\" > \"%s\" 2> \"%s\"", exe, args, in, out, err);
    int st = system(cmd);
    int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
#endif
    Result r;
    r.code = code;
    r.out = read_all(out, &r.out_len);
    r.err = read_all(err, &r.err_len);
    // stderr (статистика для человека) под Windows идёт в текстовом режиме с \r\n —
    // приводим к \n. stdout не трогаем: он сравнивается побайтно.
    size_t w = 0;
    for (size_t k = 0; k < r.err_len; ++k)
        if (r.err[k] != '\r') r.err[w++] = r.err[k];
    r.err[w] = 0;
    r.err_len = w;
    remove(in); remove(out); remove(err);
    return r;
}

inline void free_result(Result& r) { free(r.out); free(r.err); r.out = r.err = nullptr; }

// Вывод без завершающих переводов строки — для сравнения однострочных результатов.
inline const char* chomp(Result& r) {
    while (r.out_len && (r.out[r.out_len - 1] == '\n' || r.out[r.out_len - 1] == '\r')) r.out[--r.out_len] = 0;
    return r.out;
}

}  // namespace cli

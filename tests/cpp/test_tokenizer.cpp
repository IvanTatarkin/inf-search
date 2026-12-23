// Юнит-тесты токенизатора (ЛР3): проверяют отдельные функции tokenizer.cpp изнутри.
// Сборка:  g++ -std=c++17 -O2 -Wall -Wextra -o bin/test_tokenizer tests/cpp/test_tokenizer.cpp
#define UNIT_TEST
#include "../../tokenizer/tokenizer.cpp"
#include "unit.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

// декодировать один символ из C-строки, начиная с позиции i
static unsigned dec(const char* s, size_t& i) {
    return decode((const unsigned char*)s, strlen(s), i);
}

// токенизировать строку целиком
static std::string tok(const char* s, Stats* out_stats = nullptr) {
    Stats st;
    std::string out;
    tokenize((const unsigned char*)s, strlen(s), out, st);
    if (out_stats) *out_stats = st;
    return out;
}

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // ---------------------------------------------------------------- UTF-8
    TEST("UNIT3-01", "decode: ASCII-символ — 1 байт") {
        size_t i = 0;
        CHECK_EQ('a', dec("a", i));
        CHECK_EQ(1, i);
    }
    TEST("UNIT3-02", "decode: кириллица «я» (0xD1 0x8F) — 2 байта, код 1103") {
        size_t i = 0;
        CHECK_EQ(1103, dec("\xD1\x8F", i));
        CHECK_EQ(2, i);
    }
    TEST("UNIT3-03", "decode: тире «—» — 3 байта, U+2014") {
        size_t i = 0;
        CHECK_EQ(0x2014, dec("\xE2\x80\x94", i));
        CHECK_EQ(3, i);
    }
    TEST("UNIT3-04", "decode: эмодзи — 4 байта, U+1F600") {
        size_t i = 0;
        CHECK_EQ(0x1F600, dec("\xF0\x9F\x98\x80", i));
        CHECK_EQ(4, i);
    }
    TEST("UNIT3-05", "decode: битое продолжение -> U+FFFD, сдвиг на 1 байт") {
        size_t i = 0;
        CHECK_EQ(0xFFFD, dec("\xD0" "A", i));   // после 0xD0 должен идти байт 10xxxxxx
        CHECK_EQ(1, i);
        CHECK_EQ('A', dec("\xD0" "A", i));      // следующий символ читается нормально
    }
    TEST("UNIT3-06", "decode: обрезанный символ в конце строки -> U+FFFD") {
        size_t i = 0;
        CHECK_EQ(0xFFFD, dec("\xD0", i));
        CHECK_EQ(1, i);
    }
    TEST("UNIT3-07", "decode: одиночный байт продолжения 10xxxxxx -> U+FFFD") {
        size_t i = 0;
        CHECK_EQ(0xFFFD, dec("\x8F", i));
    }
    TEST("UNIT3-08", "encode/decode: обратимость для 1-4-байтовых символов") {
        const unsigned cps[] = {0x41, 0x44F, 0x2014, 0x1F600};
        const size_t lens[] = {1, 2, 3, 4};
        for (int k = 0; k < 4; ++k) {
            std::string s;
            encode(cps[k], s);
            CHECK_EQ(lens[k], s.size());
            size_t i = 0;
            CHECK_EQ(cps[k], decode((const unsigned char*)s.data(), s.size(), i));
        }
    }

    // ------------------------------------------------------ классы символов
    TEST("UNIT3-09", "is_letter: буквы разных алфавитов") {
        CHECK(is_letter('a'));
        CHECK(is_letter('Z'));
        CHECK(is_letter(0x42F));    // Я
        CHECK(is_letter(0x451));    // ё
        CHECK(is_letter(0xE9));     // é
        CHECK(is_letter(0x3B1));    // α
    }
    TEST("UNIT3-10", "is_letter / is_word: не буквы") {
        CHECK(!is_letter('1'));
        CHECK(is_word('1'));        // цифра — словесный символ, но не буква
        CHECK(!is_letter('-'));
        CHECK(!is_letter(' '));
        CHECK(!is_letter(0x2014));  // тире
        CHECK(!is_letter(0xD7));    // знак умножения ×
        CHECK(!is_word(0xAB));      // кавычка «
    }
    TEST("UNIT3-11", "lower: нижний регистр и ё -> е") {
        CHECK_EQ(0x44F, lower(0x42F));   // Я -> я
        CHECK_EQ(0x435, lower(0x401));   // Ё -> е
        CHECK_EQ(0x435, lower(0x451));   // ё -> е
        CHECK_EQ('a', lower('A'));
        CHECK_EQ(0xE9, lower(0xC9));     // É -> é
        CHECK_EQ(0x3C9, lower(0x3A9));   // Ω -> ω
        CHECK_EQ(0x1F00, lower(0x1F08)); // Ἀ -> ἀ
        CHECK_EQ(0x44F, lower(0x44F));   // строчная остаётся
    }
    TEST("UNIT3-12", "соединители и удаляемые символы") {
        CHECK(is_hyphen('-'));
        CHECK(is_hyphen(0x2011));        // неразрывный дефис
        CHECK(!is_hyphen(0x2014));       // тире — не дефис
        CHECK(is_apos('\''));
        CHECK(is_apos(0x2019));          // ’
        CHECK(is_ignorable(0xAD));       // мягкий перенос
        CHECK(is_ignorable(0x301));      // знак ударения
        CHECK(!is_ignorable('a'));
    }

    // ---------------------------------------------------------- tokenize
    // На вход — фраза из нескольких слов. Результат проверяется ПО ТОКЕНАМ:
    // число токенов и каждый токен отдельно, а не вся строка одним куском.
    TEST("UNIT3-13", "tokenize: фраза режется на отдельные токены") {
        CHECK_TOKENS(tok("Пётр Первый ПРАВИЛ.").c_str(),
                     "петр", "первый", "правил");
    }
    TEST("UNIT3-14", "tokenize: пунктуация разделяет слова") {
        CHECK_TOKENS(tok("Москва, Тверь; Новгород.").c_str(),
                     "москва", "тверь", "новгород");
    }
    TEST("UNIT3-15", "tokenize: составные слова через дефис") {
        CHECK_TOKENS(tok("Северо-Западный фронт, Ту-154").c_str(),
                     "северо-западный", "фронт", "ту-154");
    }
    TEST("UNIT3-16", "tokenize: висячие и двойные дефисы, тире") {
        CHECK_TOKENS(tok("-слово слово- война--мир 1941—1945").c_str(),
                     "слово", "слово", "война", "мир", "1941", "1945");
    }
    TEST("UNIT3-17", "tokenize: числа с точкой/запятой и апостроф") {
        CHECK_TOKENS(tok("3,14 и 12.04.1961; в 1812. д’Артаньян").c_str(),
                     "3,14", "и", "12.04.1961", "в", "1812", "д'артаньян");
    }
    TEST("UNIT3-18", "tokenize: мягкий перенос и ударение не разрывают слово") {
        CHECK_TOKENS(tok("исто\u00ADрия Ро\u0301ссия").c_str(),   // \u00AD — мягкий перенос, \u0301 — ударение
                     "история", "россия");
    }
    TEST("UNIT3-19", "tokenize: статистика — число токенов и символов") {
        Stats st;
        tok("Карл Великий, Карл!", &st);
        CHECK_EQ(3, st.tokens);
        CHECK_EQ(15, st.token_chars);    // 4 + 7 + 4 символа (не байт)
    }
    TEST("UNIT3-20", "tokenize: пустая строка и одни разделители") {
        Stats st;
        CHECK_NO_TOKENS(tok("", &st).c_str());
        CHECK_EQ(0, st.tokens);
        CHECK_NO_TOKENS(tok(" ... — !!! «» ", &st).c_str());
        CHECK_EQ(0, st.tokens);
    }
    TEST("UNIT3-21", "tokenize: длинная строка (100 000 слов)") {
        std::string big;
        for (int k = 0; k < 100000; ++k) big += "История ";
        Stats st;
        tok(big.c_str(), &st);
        CHECK_EQ(100000, st.tokens);
        CHECK_EQ(700000, st.token_chars);
    }
    return unit::summary();
}

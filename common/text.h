// Общие функции работы с текстом (без STL): UTF-8, классы символов, нормализация,
// выделение токенов. Используются токенизатором (ЛР3), индексатором и поиском (ЛР7, ЛР8),
// чтобы запрос нормализовался ровно так же, как корпус при индексации.
#pragma once
#include <cstddef>

namespace text {

// ---- UTF-8 ----------------------------------------------------------------
// Декодирует один символ начиная с s[i]; возвращает код и сдвигает i.
// Битые последовательности превращаются в U+FFFD (разделитель).
inline unsigned decode(const unsigned char* s, size_t n, size_t& i) {
    unsigned c = s[i];
    if (c < 0x80) { i += 1; return c; }
    int len; unsigned cp;
    if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
    else { i += 1; return 0xFFFD; }
    if (i + len > n) { i = n; return 0xFFFD; }
    for (int k = 1; k < len; ++k) {
        unsigned cc = s[i + k];
        if ((cc & 0xC0) != 0x80) { i += 1; return 0xFFFD; }
        cp = (cp << 6) | (cc & 0x3F);
    }
    i += len;
    return cp;
}

// Кодирует символ в UTF-8 в out (нужно до 4 байт); возвращает число записанных байт.
inline int encode_utf8(unsigned cp, char* out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// ---- классы символов -------------------------------------------------------
inline bool is_digit(unsigned c) { return c >= '0' && c <= '9'; }

inline bool is_letter(unsigned c) {
    if ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') return true;
    if (c < 0xC0) return false;
    if (c <= 0x24F) return c != 0xD7 && c != 0xF7;      // Latin-1 Supplement / Extended-A,B
    if (c >= 0x370 && c <= 0x3FF) return c != 0x37E && c != 0x387;  // греческий
    if (c >= 0x400 && c <= 0x52F) return !(c >= 0x482 && c <= 0x489); // кириллица
    if (c >= 0x1E00 && c <= 0x1FFF) return true;        // Latin Extended Additional, Greek Ext.
    return false;
}

inline bool is_word(unsigned c) { return is_digit(c) || is_letter(c); }

// Символы, которые просто выбрасываются (не разрывают слово).
inline bool is_ignorable(unsigned c) {
    return c == 0xAD || c == 0x301 || c == 0x300 || (c >= 0x200B && c <= 0x200D) || c == 0xFEFF;
}

inline bool is_hyphen(unsigned c) { return c == '-' || c == 0x2010 || c == 0x2011; }
inline bool is_apos(unsigned c) { return c == '\'' || c == 0x2019 || c == 0x2BC; }

inline unsigned lower(unsigned c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;        // А-Я
    if (c == 0x401 || c == 0x451) return 0x435;          // Ё, ё -> е
    if (c >= 0x400 && c <= 0x40F) return c + 80;         // Ѐ-Џ
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 32;  // греческие
    if (c == 0x386) return 0x3AC;                                // греческие с тоносом
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x1F00 && c <= 0x1F6F && (c & 0x8)) return c - 8;   // политоника: Ἀ -> ἀ
    if (c >= 0x100 && c <= 0x17F && (c & 1) == 0) return c + 1; // Latin Ext-A (пары)
    return c;
}

// Символ токена в нормализованном виде: единый дефис и апостроф, нижний регистр, ё -> е.
inline unsigned norm_char(unsigned c) {
    if (is_hyphen(c)) return '-';
    if (is_apos(c)) return '\'';
    return lower(c);
}

// ---- выделение токенов ------------------------------------------------------
// Декодирует s[0..n) в массив кодов cps (ёмкость >= n), выбрасывая игнорируемые символы.
// Возвращает число кодов.
inline size_t decode_all(const unsigned char* s, size_t n, unsigned* cps) {
    size_t m = 0;
    for (size_t i = 0; i < n;) {
        unsigned c = decode(s, n, i);
        if (!is_ignorable(c)) cps[m++] = c;
    }
    return m;
}

// Находит следующий токен в cps[i..m). Возвращает false, если токенов больше нет;
// иначе [start, end) — границы токена, i сдвигается за токен.
// Правила: токен — буквы и цифры подряд; внутри допускаются дефис, апостроф между
// буквами, точка/запятая между цифрами — только если с обеих сторон словесные символы.
inline bool next_token(const unsigned* cps, size_t m, size_t& i, size_t& start, size_t& end) {
    while (i < m && !is_word(cps[i])) ++i;
    if (i >= m) return false;
    start = i;
    while (i < m) {
        unsigned c = cps[i];
        if (is_word(c)) { ++i; continue; }
        if (i + 1 < m && i > start && is_word(cps[i + 1])) {
            unsigned prev = cps[i - 1], next = cps[i + 1];
            if (is_hyphen(c)) { i += 1; continue; }
            if (is_apos(c) && is_letter(prev) && is_letter(next)) { i += 1; continue; }
            if ((c == '.' || c == ',') && is_digit(prev) && is_digit(next)) { i += 1; continue; }
        }
        break;
    }
    end = i;
    return true;
}

}  // namespace text

// Юнит-тесты частотного словаря (ЛР5): хеш-таблица, арена, рехеширование, сортировка слиянием.
// Сборка:  g++ -std=c++17 -O2 -Wall -Wextra -o bin/test_termfreq tests/cpp/test_termfreq.cpp
// Как и сама программа, тесты обходятся без STL.
#define UNIT_TEST
#include "../../zipf/termfreq.cpp"
#include "unit.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static void add(Table& t, const char* w, unsigned long long doc) { t.add(w, strlen(w), doc); }

// найти термин перебором ячеек (независимо от логики поиска самой таблицы)
static Entry* find(Table& t, const char* w) {
    size_t n = strlen(w);
    for (size_t i = 0; i < t.cap; ++i)
        if (t.slots[i].term && t.slots[i].len == n && !memcmp(t.slots[i].term, w, n)) return &t.slots[i];
    return nullptr;
}

static size_t occupied(Table& t) {
    size_t k = 0;
    for (size_t i = 0; i < t.cap; ++i) k += t.slots[i].term != nullptr;
    return k;
}

static bool is_sorted(Entry** a, size_t n) {
    for (size_t i = 1; i < n; ++i)
        if (before(a[i], a[i - 1])) return false;
    return true;
}

static unsigned rnd_state = 12345;
static unsigned rnd() { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // ------------------------------------------------------------ хеш-функция
    TEST("UNIT5-01", "FNV-1a: эталонные значения") {
        CHECK_EQ(2166136261u, Table::fnv("", 0));          // offset basis
        CHECK_EQ(0xE40C292Cu, Table::fnv("a", 1));
        CHECK_EQ(0xBF9CF968u, Table::fnv("foobar", 6));
    }
    TEST("UNIT5-02", "FNV-1a: похожие слова дают разные хеши") {
        CHECK(Table::fnv("война", strlen("война")) != Table::fnv("войны", strlen("войны")));
        CHECK(Table::fnv("ab", 2) != Table::fnv("ba", 2));
    }

    // ------------------------------------------------------------ хеш-таблица
    TEST("UNIT5-03", "add: повтор слова увеличивает частоту, не создаёт копию") {
        Table t; t.init(16);
        add(t, "в", 1); add(t, "в", 1); add(t, "в", 1);
        CHECK_EQ(1, t.size);
        Entry* e = find(t, "в");
        CHECK(e != nullptr);
        if (e) CHECK_EQ(3, e->freq);
    }
    TEST("UNIT5-04", "add: df считает документы, а не вхождения") {
        Table t; t.init(16);
        add(t, "война", 1); add(t, "война", 1); add(t, "война", 2); add(t, "война", 5);
        Entry* e = find(t, "война");
        CHECK(e != nullptr);
        if (e) { CHECK_EQ(4, e->freq); CHECK_EQ(3, e->df); }
    }
    TEST("UNIT5-05", "add: разные слова — разные записи") {
        Table t; t.init(16);
        add(t, "война", 1); add(t, "мир", 1); add(t, "война", 1); add(t, "войны", 1);
        CHECK_EQ(3, t.size);
        CHECK_EQ(2, find(t, "война") ? find(t, "война")->freq : 0);
        CHECK_EQ(1, find(t, "мир") ? find(t, "мир")->freq : 0);
        CHECK_EQ(1, find(t, "войны") ? find(t, "войны")->freq : 0);
    }
    TEST("UNIT5-06", "арена: таблица хранит копию строки, а не указатель на буфер") {
        Table t; t.init(16);
        char buf[16];
        strcpy(buf, "слово");
        add(t, buf, 1);
        buf[0] = 'X';                                   // портим исходный буфер
        CHECK(find(t, "слово") != nullptr);
        CHECK(find(t, buf) == nullptr);
    }
    TEST("UNIT5-07", "коллизии: в маленькой таблице все слова находятся") {
        Table t; t.init(8);                             // 8 ячеек — коллизии почти неизбежны
        const char* w[] = {"а", "б", "в", "г", "д"};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 5; ++k) add(t, w[k], 1);
        CHECK_EQ(8, t.cap);                             // 5/8 < 0,7 — без расширения
        CHECK_EQ(5, t.size);
        CHECK_EQ(5, occupied(t));
        for (int k = 0; k < 5; ++k) CHECK_EQ(3, find(t, w[k]) ? find(t, w[k])->freq : 0);
    }
    TEST("UNIT5-08", "рост: заполнение не превышает 0,7, размер — степень двойки") {
        Table t; t.init(16);
        char w[32];
        for (int k = 0; k < 1000; ++k) { snprintf(w, sizeof w, "w%d", k); add(t, w, 1); }
        CHECK_EQ(1000, t.size);
        CHECK_EQ(2048, t.cap);                          // 1000 / 0,7 = 1429 -> ближайшая степень двойки 2048
        CHECK((t.cap & (t.cap - 1)) == 0);
        CHECK(t.size * 10 <= t.cap * 7);
        CHECK_EQ(1000, occupied(t));
    }
    TEST("UNIT5-09", "рехеширование сохраняет частоты и df") {
        Table t; t.init(16);
        char w[32];
        for (int r = 1; r <= 3; ++r)                    // 3 прохода, таблица растёт в первом
            for (int k = 0; k < 500; ++k) { snprintf(w, sizeof w, "слово%d", k); add(t, w, r); }
        bool all = true;
        for (int k = 0; k < 500; ++k) {
            snprintf(w, sizeof w, "слово%d", k);
            Entry* e = find(t, w);
            if (!e || e->freq != 3 || e->df != 3) all = false;
        }
        CHECK(all);
        CHECK_EQ(500, t.size);
    }

    // ------------------------------------------------------------ сортировка
    TEST("UNIT5-10", "before: по убыванию частоты, при равенстве — по алфавиту") {
        Entry a{}, b{}, c{};
        a.term = "б"; a.freq = 5;
        b.term = "а"; b.freq = 3;
        c.term = "б"; c.freq = 3;
        CHECK(before(&a, &b));                          // 5 раньше 3
        CHECK(!before(&b, &a));
        CHECK(before(&b, &c));                          // при равной частоте «а» раньше «б»
        CHECK(!before(&b, &b));                         // элемент не раньше самого себя
    }
    TEST("UNIT5-11", "merge_sort: 0 и 1 элемент") {
        Entry e{}; e.term = "x"; e.freq = 1;
        Entry* arr[1] = {&e};
        Entry* tmp[1] = {nullptr};
        Entry** r0 = merge_sort(arr, tmp, 0);
        CHECK(r0 == arr);
        Entry** r1 = merge_sort(arr, tmp, 1);
        CHECK(r1 == arr);
        CHECK(r1[0] == &e);
    }
    TEST("UNIT5-12", "merge_sort: результат в нужном буфере (нечётное и чётное число проходов)") {
        Entry e[5] = {};
        const char* names[5] = {"д", "в", "а", "г", "б"};
        unsigned long long fr[5] = {1, 3, 3, 7, 2};
        for (int k = 0; k < 5; ++k) { e[k].term = names[k]; e[k].freq = fr[k]; }
        Entry* arr[5]; Entry* tmp[5];
        for (int k = 0; k < 5; ++k) arr[k] = &e[k];
        Entry** r = merge_sort(arr, tmp, 5);            // 5 элементов -> 3 прохода -> результат в tmp
        CHECK(r == tmp);
        CHECK(is_sorted(r, 5));
        CHECK_STR("г", r[0]->term);                     // 7
        CHECK_STR("а", r[1]->term);                     // 3, «а» < «в»
        CHECK_STR("в", r[2]->term);
        CHECK_STR("б", r[3]->term);                     // 2
        CHECK_STR("д", r[4]->term);                     // 1
        Entry* arr4[4]; Entry* tmp4[4];
        for (int k = 0; k < 4; ++k) arr4[k] = &e[k];
        Entry** r4 = merge_sort(arr4, tmp4, 4);         // 4 элемента -> 2 прохода -> результат в arr
        CHECK(r4 == arr4);
        CHECK(is_sorted(r4, 4));
    }
    TEST("UNIT5-13", "merge_sort: 10 000 случайных записей — упорядочены, ничего не потеряно") {
        const size_t n = 10000;
        static Entry e[n];
        static Entry* arr[n];
        static Entry* tmp[n];
        static char names[n][12];
        unsigned long long sum = 0;
        for (size_t k = 0; k < n; ++k) {
            snprintf(names[k], sizeof names[k], "t%u", rnd() % 100000);
            e[k].term = names[k];
            e[k].freq = rnd() % 50;
            sum += e[k].freq;
            arr[k] = &e[k];
        }
        Entry** r = merge_sort(arr, tmp, n);
        CHECK(is_sorted(r, n));
        unsigned long long sum2 = 0;
        for (size_t k = 0; k < n; ++k) sum2 += r[k]->freq;
        CHECK_EQ(sum, sum2);
    }
    return unit::summary();
}

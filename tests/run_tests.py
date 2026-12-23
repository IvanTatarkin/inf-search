"""Автотесты. Запуск из корня проекта:  python tests/run_tests.py

* ЛР1 (парсеры) и ЛР2 (робот) написаны на Python — их тесты здесь же, на Python.
* ЛР3, ЛР4, ЛР5, ЛР7 и ЛР8 написаны на C++ — их тесты тоже на C++
  (tests/cpp/*.cpp: тесты утилит через командную строку и юнит-тесты функций). Этот скрипт
  только запускает собранные тестовые программы и собирает их результаты в общий журнал.

Каждый тест-кейс печатается отдельной строкой вида
  [PASS] LAB2-07 URL статьи Википедии по заголовку
  [FAIL] ...  + ожидаемое / полученное
Итог — в последней строке; полный журнал — tests/results.txt. Код возврата 0, если всё прошло.
"""
import os
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
os.chdir(ROOT)

import crawler   # noqa: E402
import parsers   # noqa: E402

EXE = ".exe" if os.name == "nt" else ""

results = []


def case(cid, name, expected, got):
    ok = expected == got
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {cid} {name}")
    if not ok:
        print(f"       ожидалось: {expected!r}\n       получено:  {got!r}")


# =========================================================== ЛР2: робот ====
def test_crawler():
    print("\n=== ЛР2. Поисковый робот ===")
    n = crawler.normalize_url
    case("LAB2-01", "схема и хост в нижний регистр, без www",
         "https://history.ru/encyclopedia/x", n("HTTPS://WWW.History.RU/encyclopedia/x"))
    case("LAB2-02", "удаление фрагмента и завершающего /",
         "https://history.ru/read/articles", n("https://history.ru/read/articles/#top"))
    case("LAB2-03", "удаление порта по умолчанию", "https://history.ru/a", n("https://history.ru:443/a"))
    case("LAB2-04", "сортировка параметров запроса", "http://a.ru/p?a=1&b=2", n("http://a.ru/p?b=2&a=1"))
    case("LAB2-05", "единое percent-кодирование кириллицы",
         n("https://ru.wikipedia.org/wiki/%D0%A0%D1%83%D1%81%D1%8C"), n("https://ru.wikipedia.org/wiki/Русь"))
    case("LAB2-06", "двойные слэши в пути", "https://a.ru/x/y", n("https://a.ru//x///y"))
    case("LAB2-07", "URL статьи Википедии по заголовку",
         n("https://ru.wikipedia.org/wiki/Куликовская_битва"), crawler.wiki_url("Куликовская битва"))

    # Тестовая база ir_test в том же кластере (primary + реплика); пересоздаётся при каждом прогоне.
    import yaml
    import db as dbmod
    cfg_db = yaml.safe_load(open(os.path.join(ROOT, "config.yaml"), encoding="utf-8"))["db"]
    admin = dbmod.connect(cfg_db["dsn"].replace("dbname=ir", "dbname=postgres"))
    admin.execute("DROP DATABASE IF EXISTS ir_test WITH (FORCE)")
    admin.execute("CREATE DATABASE ir_test")
    admin.close()
    test_dsn = cfg_db["dsn"].replace("dbname=ir", "dbname=ir_test")
    test_replica = cfg_db["replica_dsn"].replace("dbname=ir", "dbname=ir_test")
    if True:
        con = crawler.connect(test_dsn)
        con.executescript(crawler.SCHEMA)
        con.execute("INSERT INTO frontier(url,source,seq) VALUES('https://history.ru/a','history.ru',1)")
        con.execute("INSERT INTO frontier(url,source,seq) VALUES('https://history.ru/b','history.ru',2)")
        html = "<html><div class='hstrf-editor'><h1 class='editor-main-image__title'>Т</h1><p>Текст</p></div></html>"
        crawler.save_document(con, "https://history.ru/a", "history.ru", "Т", html, content_hash="h1")
        row = con.execute("SELECT source, raw, raw_size, fetched_at FROM documents").fetchone()
        case("LAB2-08", "документ сохраняется: источник, сырой текст (zlib), дата обкачки",
             ("history.ru", html, len(html.encode()), True),
             (row[0], zlib.decompress(row[1]).decode(), row[2], row[3] > 1_600_000_000))
        pending = [r[0] for r in con.execute(
            "SELECT url FROM frontier WHERE status=0 ORDER BY seq")]
        case("LAB2-09", "после сохранения документ снят с очереди (продолжение с места остановки)",
             ["https://history.ru/b"], pending)
        con.close()

        # перезапуск: открываем ту же базу заново — очередь на месте
        con = crawler.connect(test_dsn)
        pending = [r[0] for r in con.execute("SELECT url FROM frontier WHERE status=0 ORDER BY seq")]
        case("LAB2-10", "очередь переживает перезапуск робота", ["https://history.ru/b"], pending)
        crawler.set_state(con, "historyru_seeded", 1)
        case("LAB2-11", "флаг «очередь уже заполнена» хранится в базе", "1", crawler.get_state(con, "historyru_seeded"))

        # переобкачка: неизменившийся документ не перезаписывается, изменившийся — да
        class FakeResp:
            def __init__(self, code, text):
                self.status_code, self.text, self.headers, self.encoding = code, text, {}, "utf-8"

        class FakeHttp:
            def __init__(self, resp): self.resp = resp
            def get(self, url, **kw): return self.resp

        cfg = {"logic": {"user_agent": "t", "delay": 0}, "sources": {"historyru": {"name": "history.ru"}}}
        src = crawler.HistoryRuSource(cfg, con)
        con.row_factory = "dict"
        old = dict(con.execute("SELECT * FROM documents").fetchone())
        con.row_factory = None
        old["content_hash"] = crawler.text_hash("history.ru", html)
        src.http = FakeHttp(FakeResp(200, html))
        case("LAB2-12", "переобкачка: текст не изменился -> not_modified", "not_modified",
             src.fetch_one("https://history.ru/a", old))
        src.http = FakeHttp(FakeResp(304, ""))
        case("LAB2-13", "переобкачка: ответ 304 -> not_modified", "not_modified",
             src.fetch_one("https://history.ru/a", old))
        new_html = html.replace("Текст", "Новый текст")
        src.http = FakeHttp(FakeResp(200, new_html))
        res = src.fetch_one("https://history.ru/a", old)
        stored = zlib.decompress(con.execute("SELECT raw FROM documents").fetchone()[0]).decode()
        case("LAB2-14", "переобкачка: текст изменился -> документ обновлён", ("saved", new_html), (res, stored))

        # ---- распределённая БД: потоковая репликация primary -> replica
        # Репликация асинхронная: только что созданная база ir_test появляется на реплике
        # с небольшой задержкой — ждём до 5 с.
        rep = None
        for _ in range(50):
            try:
                rep = dbmod.connect(test_replica)
                break
            except Exception:   # noqa: BLE001 — база ещё не доехала до реплики
                time.sleep(0.1)
        if rep is None:
            rep = dbmod.connect(test_replica)
        got = None
        for _ in range(50):                      # асинхронная репликация: ждём до 5 с
            row = rep.execute("SELECT raw FROM documents WHERE url='https://history.ru/a'").fetchone()
            if row and zlib.decompress(row[0]).decode() == new_html:
                got = new_html
                break
            time.sleep(0.1)
        case("LAB2-15", "запись на основном узле появляется на реплике", new_html, got)
        case("LAB2-16", "реплика работает в режиме только чтения (hot standby)", True,
             rep.execute("SELECT pg_is_in_recovery()").fetchone()[0])
        try:
            rep.execute("INSERT INTO state(key,value) VALUES('x','y')")
            refused = False
        except Exception as e:   # noqa: BLE001
            refused = "read-only" in str(e)
        case("LAB2-17", "запись на реплику отклоняется", True, refused)
        st = con.execute("SELECT state FROM pg_stat_replication").fetchall()
        case("LAB2-18", "основной узел передаёт WAL реплике (streaming)", [("streaming",)], st)
        rep.close()
        con.close()


# ======================================================== ЛР1: парсеры ====
def test_parsers():
    print("\n=== ЛР1. Выделение текста ===")
    w = parsers.wiki_to_text
    case("LAB1-01", "вики: ссылки [[a|b]] и [[a]]", "Битва при Калке и Русь",
         w("[[Битва на реке Калке|Битва при Калке]] и [[Русь]]"))
    case("LAB1-02", "вики: жирный и курсив", "Пётр I — царь", w("'''Пётр I''' — ''царь''"))
    case("LAB1-03", "вики: шаблоны удаляются, в т.ч. вложенные", "Текст.",
         w("{{Карточка|имя={{lang-la|X}}|a=b}}Текст."))
    case("LAB1-04", "вики: lang-шаблон оставляет текст", "лат. Seneca", w("лат. {{lang-la|Seneca}}"))
    case("LAB1-05", "вики: сноски <ref> удаляются", "Факт.",
         w("Факт.<ref name=\"a\">Источник {{cite|x}}</ref><ref name=\"b\"/>"))
    case("LAB1-06", "вики: файлы и категории удаляются", "Текст",
         w("[[Файл:Map.png|thumb|Карта [[Русь|Руси]]]]Текст[[Категория:История]]"))
    case("LAB1-07", "вики: таблицы удаляются", "До\nПосле", w("До\n{| class=wikitable\n|-\n| a || b\n|}\nПосле"))
    case("LAB1-08", "вики: заголовки, хвостовые разделы отрезаются", "Начало\nИстория\nТекст",
         w("Начало\n== История ==\nТекст\n== Примечания ==\n{{примечания}}\n== Ссылки ==\n* x"))
    case("LAB1-09", "вики: внешние ссылки", "см. сайт РИО", w("см. [https://historyrf.ru сайт РИО]"))
    case("LAB1-10", "вики: комментарии и HTML-сущности", "A — B", w("A<!-- скрыто -->&nbsp;&mdash; B"))
    case("LAB1-11", "вики: маркеры списков", "один\nдва", w("* один\n# два"))

    page = ("<html><head><title>Стр | История.РФ</title><style>.a{}</style></head><body>"
            "<nav>Меню</nav><div class='hstrf-editor'><div><h1 class='editor-main-image__title'>СЕНЕКА</h1>"
            "<p class='editor-main-image__announce'>Анонс</p></div>"
            "<p>Римский <strong>философ</strong>.</p><script>var x=1</script><p>Второй&nbsp;абзац</p>"
            "</div><footer>Подвал</footer></body></html>")
    title, text = parsers.historyru_to_text(page)
    case("LAB1-12", "html: заголовок статьи", "СЕНЕКА", title)
    case("LAB1-13", "html: только тело статьи, без меню/скриптов/анонса", "СЕНЕКА\nРимский философ.\nВторой абзац", text)
    title, text = parsers.historyru_to_text("<html><head><title>Пусто | x</title></head><body>Нет статьи</body></html>")
    case("LAB1-14", "html: страница без статьи -> пустой текст, заголовок из <title>", ("Пусто", ""), (title, text))
    _, text = parsers.historyru_to_text("<div class='hstrf-editor'><p>На чтение: 5 минут</p><p>Текст</p></div>")
    case("LAB1-15", "html: служебная строка «На чтение» удаляется", "Текст", text)
    _, text = parsers.historyru_to_text("<div class='hstrf-editor'><p>Текст см. https://a.ru/x-y-z</p>"
                                        "<p>Пройти тест по теме</p><p>Источник обложки: https://b.ru/1-2</p></div>")
    case("LAB1-16", "html: URL и строки «Источник обложки», «Пройти тест» удаляются", "Текст см.", text)


class Tee:
    """Дублирует вывод в консоль и в tests/results.txt."""
    def __init__(self, path):
        self.f = open(path, "w", encoding="utf-8", newline="\n")
        self.out = sys.stdout
    def write(self, s):
        self.out.write(s); self.f.write(s)
    def flush(self):
        self.out.flush(); self.f.flush()


# ===================================================== тесты на C++ (ЛР3, ЛР5) ====
CPP_TESTS = [
    ("ЛР3. Токенизация — тесты утилиты на C++", "test_tokenizer_cli"),
    ("ЛР3. Токенизация — юнит-тесты на C++", "test_tokenizer"),
    ("ЛР4. Стемминг — юнит-тесты на C++", "test_stemmer"),
    ("ЛР5. Частотный словарь — тесты утилиты на C++", "test_termfreq_cli"),
    ("ЛР5. Частотный словарь — юнит-тесты на C++", "test_termfreq"),
    ("ЛР7. Булев индекс и стемминг индекса — тесты утилиты на C++", "test_indexer_cli"),
    ("ЛР8. Булев поиск — тесты утилиты на C++", "test_search_cli"),
]


def test_cpp():
    """Тесты на C++ (tests/cpp/*.cpp) здесь только запускаются, а их результаты
    попадают в общий журнал tests/results.txt."""
    for title, exe_name in CPP_TESTS:
        print(f"\n=== {title} ({exe_name}) ===")
        exe = os.path.join(ROOT, "bin", exe_name + EXE)
        if not os.path.exists(exe):
            print(f"[FAIL] нет {exe} — тесты не собраны (build_and_test)")
            results.append(False)
            continue
        p = subprocess.run([exe], capture_output=True)
        for line in p.stdout.decode("utf-8").splitlines():
            if line.startswith("ИТОГО"):
                continue
            print(line)
            if line.startswith("[PASS]"):
                results.append(True)
            elif line.startswith("[FAIL]"):
                results.append(False)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stdout = Tee(os.path.join(ROOT, "tests", "results.txt"))
    import datetime
    print(f"Прогон автотестов: {datetime.datetime.now():%Y-%m-%d %H:%M:%S}, Python {sys.version.split()[0]}")
    test_crawler()
    test_parsers()
    test_cpp()
    passed = sum(results)
    print(f"\nИТОГО: {passed}/{len(results)} тестов пройдено" + ("" if passed == len(results) else " — ЕСТЬ ОШИБКИ"))
    sys.exit(0 if passed == len(results) else 1)


if __name__ == "__main__":
    main()

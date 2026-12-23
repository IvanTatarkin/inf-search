# Информационный поиск (МАИ) — ЛР1, ЛР2, ЛР3, ЛР5. Корпус «История»

Репозиторий: https://github.com/IvanTatarkin/inf-search

| ЛР | Тема | Оценка | Файлы |
|----|------|--------|-------|
| 1 | Добыча корпуса документов | 3 | `parsers.py`, `extract_corpus.py` |
| 2 | Поисковый робот | 3 | `crawler.py`, `config.yaml` |
| 3 | Токенизация | 3 | `tokenizer/tokenizer.cpp` |
| 4 | Стемминг | 3 | `common/stemmer.h` |
| 5 | Закон Ципфа | 3 | `zipf/termfreq.cpp`, `zipf/zipf_plot.py` |
| 7 | Булев индекс | 3 | `index/indexer.cpp`, `index/index_format.h` |
| 8 | Булев поиск | 3 | `search/search.cpp`, `search/boolean.h`, `search/web.py` |

Источники корпуса (ровно два):
1. **ru.wikipedia.org**: статьи в вики-разметке, полученные через MediaWiki API (обход дерева исторических категорий).
2. **history.ru** («История.РФ»): HTML-страницы без вики-разметки (разделы «Статьи», «Биографии», «Российская историческая энциклопедия»).

## Требования

- Python 3.10+ и пакеты: `pip install -r requirements.txt`
- Компилятор C++17: под Windows MinGW-w64 (`winget install BrechtSanders.WinLibs.POSIX.UCRT`), под Linux g++
- PostgreSQL 17: бинарники из zip-архива EDB (`postgresql-17.7-1-windows-x64-binaries.zip`), распакованные в `%LOCALAPPDATA%\Programs\pg17` (или путь в переменной `PGBIN`)
- Для PDF-версий отчётов нужен MS Word (`reports/to_pdf.ps1`)

## Распределённая БД

PostgreSQL из двух узлов с потоковой репликацией:
- основной узел `127.0.0.1:5440` — запись (робот);
- реплика `127.0.0.1:5441` — только чтение (выгрузка корпуса, отчёты).

```
powershell -ExecutionPolicy Bypass -File pgcluster\start_cluster.ps1   # первый раз создаёт оба узла
powershell -ExecutionPolicy Bypass -File pgcluster\stop_cluster.ps1
python pgcluster/migrate_sqlite.py      # разовый перенос корпуса из прежней SQLite (data/crawl.db)
```

Данные узлов лежат в `data/pg/`.

## Порядок запуска

```
# 0. Поднять распределённую БД
powershell -ExecutionPolicy Bypass -File pgcluster\start_cluster.ps1

# 1. Сборка C++ и автотесты (с нуля; поднимает кластер, если он не запущен)
powershell -ExecutionPolicy Bypass -File build_and_test.ps1      # Windows
sh build_and_test.sh                                             # Linux

# 2. Обкачка корпуса (ЛР2). Можно прервать Ctrl+C: повторный запуск продолжит с того же места
python crawler.py config.yaml

# 3. Выделение текста, токенизация, частотный словарь, графики (ЛР1, ЛР3, ЛР5)
python analyze.py

# 4. Отчёты .docx (+ PDF через Word)
python reports/make_reports.py
powershell -ExecutionPolicy Bypass -File reports/to_pdf.ps1
```

Утилиты командной строки (stdin → stdout, UTF-8):

```
bin/tokenizer [--no-output] [--limit N] < data/corpus.txt > data/tokens.txt
bin/termfreq < data/tokens.txt > data/freq.tsv
bin/indexer data/tokens.txt data/docs.tsv data/index.bin
bin/indexer data/tokens.txt data/docs.tsv data/index_stem.bin --stem
bin/search --index data/index.bin < queries.txt
py search/web.py --port 8080
```

## Результаты

- `data/pg/primary`, `data/pg/replica`: узлы распределённой БД (PostgreSQL; «сырые» документы сжаты zlib)
- `data/crawl.db`: первая версия базы (SQLite), из неё корпус перенесён в PostgreSQL
- `data/corpus.txt`, `data/docs.tsv`: выделенный текст и метаданные документов
- `data/stats.json`, `data/results.json`: статистика для отчётов
- `data/samples/`: примеры «сырых» документов и выделенного текста
- `tests/results.txt`: журнал прогона автотестов
- `reports/Отчёт_ЛР_1_2_3_4_5_7_8.docx` / `.pdf`: **единый отчёт** по лабораторным на «удовлетворительно» (ЛР1, 2, 3, 4, 5, 7, 8); на титульном листе впишите ФИО, группу и преподавателя
- `reports/separate/`: те же отчёты по отдельности (`python reports/make_reports.py separate`)

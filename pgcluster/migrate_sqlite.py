"""Перенос корпуса из прежней базы SQLite (data/crawl.db) в распределённую PostgreSQL.

Запуск из корня проекта:  python pgcluster/migrate_sqlite.py
Документы переносятся в порядке вставки (rowid -> id), поэтому выгрузка корпуса даёт те же doc_id.
"""
import os
import sqlite3
import sys
import time

import yaml

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
os.chdir(ROOT)
import db  # noqa: E402

cfg = yaml.safe_load(open("config.yaml", encoding="utf-8"))["db"]
src = sqlite3.connect(f"file:{cfg['sqlite_path']}?mode=ro", uri=True)
pg = db.connect(cfg["dsn"])
pg.executescript(db.SCHEMA)
pg.executescript("TRUNCATE documents, frontier, wiki_cats, state RESTART IDENTITY")

t0 = time.time()
tables = {
    "documents": ("url, source, title, raw, raw_size, fetched_at, version, etag, last_modified, content_hash", "rowid"),
    "frontier": ("url, source, seq, status, extra", "seq"),
    "wiki_cats": ("title, depth, done", "rowid"),
    "state": ("key, value", "key"),
}
for table, (cols, order) in tables.items():
    n = 0
    with pg.c.cursor() as cur, cur.copy(f"COPY {table} ({cols}) FROM STDIN") as cp:
        for row in src.execute(f"SELECT {cols} FROM {table} ORDER BY {order}"):
            cp.write_row(row)
            n += 1
    print(f"{table:<10} {n:>7} строк  ({time.time() - t0:.0f} с)", flush=True)
pg.executescript("ANALYZE")
print("готово")

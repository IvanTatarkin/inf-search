"""Демонстрация для защиты ЛР2: состояние робота и распределённой БД.

Запуск из корня проекта:  py demo/status.py [config.yaml]
Показывает: оба узла PostgreSQL, состояние репликации, число документов на каждом узле,
очередь обкачки по статусам и пример сохранённого документа со всеми полями.
"""
import datetime
import os
import sys
import zlib

import yaml

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
os.chdir(ROOT)
sys.stdout.reconfigure(encoding="utf-8")
import db  # noqa: E402

cfg_path = sys.argv[1] if len(sys.argv) > 1 else "config.yaml"
cfg = yaml.safe_load(open(cfg_path, encoding="utf-8"))["db"]
prim, rep = db.connect(cfg["dsn"]), db.connect(cfg["replica_dsn"])

print("== Узлы распределённой БД")
for name, c in (("основной узел (primary)", prim), ("реплика (hot standby)", rep)):
    port = c.execute("SHOW port").fetchone()[0]
    ro = c.execute("SELECT pg_is_in_recovery()").fetchone()[0]
    n = c.execute("SELECT count(*) FROM documents").fetchone()[0]
    print(f"  {name:<26} порт {port}  только чтение: {'да' if ro else 'нет'}  документов: {n}")

print("\n== Репликация (pg_stat_replication на основном узле)")
for app, addr, state, sync, lag in prim.execute(
        "SELECT application_name, client_addr, state, sync_state, "
        "pg_wal_lsn_diff(sent_lsn, replay_lsn) FROM pg_stat_replication"):
    print(f"  {app} {addr}: {state}, {sync}, отставание {int(lag or 0)} байт")

print("\n== Документы по источникам")
for src, n, raw, stored in prim.execute(
        "SELECT source, count(*), sum(raw_size), sum(length(raw)) FROM documents GROUP BY 1 ORDER BY 1"):
    print(f"  {src:<14} {n:>6} док.  сырые {raw / 2**20:8.1f} МБ  в базе (zlib) {stored / 2**20:7.1f} МБ")

print("\n== Очередь обкачки (frontier): 0 — ждёт, 1 — скачан, 2 — ошибка/пустой")
for src, st, n in prim.execute("SELECT source, status, count(*) FROM frontier GROUP BY 1, 2 ORDER BY 1, 2"):
    print(f"  {src:<14} статус {st}: {n}")

row = prim.execute("SELECT url, source, title, raw, raw_size, fetched_at, version, content_hash "
                   "FROM documents ORDER BY (source = 'ru.wikipedia') DESC, id LIMIT 1").fetchone()
if row:
    url, src, title, raw, size, ts, ver, h = row
    print("\n== Пример документа (таблица documents)")
    print(f"  url:          {url}")
    print(f"  source:       {src}")
    print(f"  title:        {title}")
    print(f"  fetched_at:   {ts}  ({datetime.datetime.fromtimestamp(ts):%Y-%m-%d %H:%M:%S})")
    print(f"  version:      {ver}")
    print(f"  content_hash: {h}")
    print(f"  raw:          {len(raw)} байт в базе (zlib), {size} байт исходно; начало:")
    print("    " + zlib.decompress(raw).decode("utf-8")[:160].replace("\n", " ") + " …")

"""Доступ к распределённой БД: PostgreSQL 17, основной узел (primary) + потоковая реплика.

* Узлы запускаются скриптом pgcluster/start_cluster.ps1 (primary :5440, реплика :5441).
* Запись (робот) идёт на primary — db.dsn в config.yaml.
* Чтение больших объёмов (выгрузка корпуса, отчёты) — с реплики — db.replica_dsn.
* Primary передаёт реплике журнал WAL (streaming replication), реплика в режиме hot standby
  принимает только чтение; при отказе primary её можно повысить (pg_ctl promote).

Тонкая обёртка повторяет интерфейс sqlite3, которым пользуется робот: execute(sql, params)
с плейсхолдерами '?', fetchone/fetchall/rowcount, executemany, executescript.
"""
import re

import psycopg
from psycopg.rows import dict_row, tuple_row

SCHEMA = """
CREATE TABLE IF NOT EXISTS documents (
    id            BIGSERIAL,
    url           TEXT PRIMARY KEY,   -- нормализованный URL
    source        TEXT NOT NULL,      -- название источника
    title         TEXT,
    raw           BYTEA NOT NULL,     -- zlib(«сырой» документ, UTF-8)
    raw_size      INTEGER NOT NULL,   -- размер несжатого документа, байт
    fetched_at    BIGINT NOT NULL,    -- дата обкачки, Unix timestamp
    version       TEXT,               -- revid (Википедия)
    etag          TEXT,
    last_modified TEXT,
    content_hash  TEXT                -- sha1 выделенного текста
);
CREATE INDEX IF NOT EXISTS documents_source ON documents(source, id);
CREATE TABLE IF NOT EXISTS frontier (
    url     TEXT PRIMARY KEY,
    source  TEXT NOT NULL,
    seq     BIGINT NOT NULL,
    status  INTEGER NOT NULL DEFAULT 0,   -- 0 — ждёт, 1 — обкачан, 2 — ошибка/отброшен
    extra   TEXT                          -- pageid для Википедии
);
CREATE INDEX IF NOT EXISTS frontier_pending ON frontier(source, status, seq);
CREATE TABLE IF NOT EXISTS wiki_cats (
    id    BIGSERIAL,
    title TEXT PRIMARY KEY, depth INTEGER NOT NULL, done INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE IF NOT EXISTS state (key TEXT PRIMARY KEY, value TEXT);
"""

_IGNORE = re.compile(r"^\s*INSERT\s+OR\s+IGNORE\s+INTO", re.I)


def _translate(sql):
    """Диалект SQLite -> PostgreSQL для тех конструкций, что использует робот."""
    if _IGNORE.match(sql):
        sql = _IGNORE.sub("INSERT INTO", sql) + " ON CONFLICT DO NOTHING"
    return sql.replace("?", "%s")


class Conn:
    def __init__(self, dsn):
        self.c = psycopg.connect(dsn, autocommit=True)   # BEGIN/COMMIT — явно, как в sqlite3
        self.row_factory = None                           # truthy -> строки-словари

    def _cur(self):
        return self.c.cursor(row_factory=dict_row if self.row_factory else tuple_row)

    def execute(self, sql, params=None):
        cur = self._cur()
        cur.execute(_translate(sql), params if params else None)
        return cur

    def executemany(self, sql, seq):
        seq = list(seq)
        cur = self._cur()
        if seq:
            cur.executemany(_translate(sql), seq)
        return cur

    def executescript(self, script):
        self.c.execute(script)

    def stream(self, sql, params=None):
        """Построчное чтение большой выборки без загрузки её целиком в память."""
        cur = self._cur()
        yield from cur.stream(_translate(sql), params if params else None)

    def close(self):
        self.c.close()


def connect(dsn):
    return Conn(dsn)

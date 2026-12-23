"""ЛР2. Поисковый робот.

Запуск:  python crawler.py config.yaml

* База — распределённая PostgreSQL: запись на основной узел, потоковая репликация на
  реплику (db.py, секция db конфига). Таблица documents хранит нормализованный url,
  «сырой» документ (сжат zlib), название источника, время обкачки (Unix timestamp).
* Очередь обкачки (frontier) и состояние обхода категорий лежат в той же базе, поэтому
  робота можно прервать в любой момент (Ctrl+C) — при перезапуске он продолжит
  с первого необкачанного документа.
* Документы старше logic.recrawl_after_days переобкачиваются, но в базе обновляются
  только если изменились (для Википедии — по номеру ревизии, для HTML — по ETag /
  Last-Modified и хэшу выделенного текста).
* Каждый источник обкачивается в своём потоке, задержка logic.delay — между запросами
  к одному источнику.
"""
import hashlib
import json
import sys
import threading
import time
import zlib
from urllib.parse import quote, unquote, urlsplit, urlunsplit, parse_qsl, urlencode

import requests
import yaml

import db
import parsers

SCHEMA = db.SCHEMA

stop_event = threading.Event()


def log(src, msg):
    print(f"[{time.strftime('%H:%M:%S')}] [{src}] {msg}", flush=True)


# ------------------------------------------------------------- URL utils ---

def normalize_url(url):
    """Нормализация URL: схема и хост в нижнем регистре, без фрагмента и порта
    по умолчанию, единое percent-кодирование, отсортированные параметры,
    без завершающего '/' (кроме корня)."""
    parts = urlsplit(url.strip())
    scheme = (parts.scheme or "http").lower()
    host = (parts.hostname or "").lower()
    if host.startswith("www."):
        host = host[4:]
    port = parts.port
    if port and not ((scheme == "http" and port == 80) or (scheme == "https" and port == 443)):
        host = f"{host}:{port}"
    path = quote(unquote(parts.path or "/"), safe="/:@!$&'()*+,;=-._~")
    while "//" in path:
        path = path.replace("//", "/")
    if len(path) > 1 and path.endswith("/"):
        path = path.rstrip("/")
    query = urlencode(sorted(parse_qsl(parts.query, keep_blank_values=True)))
    return urlunsplit((scheme, host, path, query, ""))


def wiki_url(title):
    return normalize_url("https://ru.wikipedia.org/wiki/" + title.replace(" ", "_"))


# ------------------------------------------------------------------- DB ---

def connect(dsn):
    """Соединение с основным узлом PostgreSQL (запись)."""
    return db.connect(dsn)


def get_state(con, key, default=None):
    row = con.execute("SELECT value FROM state WHERE key=?", (key,)).fetchone()
    return row[0] if row else default


def set_state(con, key, value):
    con.execute("INSERT INTO state(key,value) VALUES(?,?) "
                "ON CONFLICT(key) DO UPDATE SET value=excluded.value", (key, str(value)))


def next_seq(con):
    return (con.execute("SELECT COALESCE(MAX(seq),0) FROM frontier").fetchone()[0]) + 1


def doc_count(con, source):
    return con.execute("SELECT COUNT(*) FROM documents WHERE source=?", (source,)).fetchone()[0]


def save_document(con, url, source, title, raw_text, version=None, etag=None,
                  last_modified=None, content_hash=None):
    data = raw_text.encode("utf-8")
    con.execute("BEGIN")
    con.execute(
        """INSERT INTO documents(url,source,title,raw,raw_size,fetched_at,version,etag,last_modified,content_hash)
           VALUES(?,?,?,?,?,?,?,?,?,?)
           ON CONFLICT(url) DO UPDATE SET title=excluded.title, raw=excluded.raw, raw_size=excluded.raw_size,
             fetched_at=excluded.fetched_at, version=excluded.version, etag=excluded.etag,
             last_modified=excluded.last_modified, content_hash=excluded.content_hash""",
        (url, source, title, zlib.compress(data, 6), len(data), int(time.time()),
         version, etag, last_modified, content_hash))
    con.execute("UPDATE frontier SET status=1 WHERE url=?", (url,))
    con.execute("COMMIT")


def text_hash(source, raw, title=None):
    _, text = parsers.extract(source, raw, title)
    return hashlib.sha1(text.encode("utf-8")).hexdigest()


# ---------------------------------------------------------------- HTTP ---

class Http:
    def __init__(self, cfg, src, delay=None):
        self.s = requests.Session()
        self.s.headers["User-Agent"] = cfg["logic"]["user_agent"]
        self.s.headers["Accept-Encoding"] = "gzip, deflate"
        self.delay = float(delay if delay is not None else cfg["logic"]["delay"])
        self.timeout = cfg["logic"].get("timeout", 30)
        self.retries = cfg["logic"].get("retries", 3)
        self.src = src
        self._last = 0.0

    def get(self, url, **kw):
        for attempt in range(1, self.retries + 1):
            wait = self._last + self.delay - time.time()
            if wait > 0:
                stop_event.wait(wait)
            if stop_event.is_set():
                raise KeyboardInterrupt
            self._last = time.time()
            pause = min(60, 2 ** attempt)
            try:
                r = self.s.get(url, timeout=self.timeout, **kw)
                if r.status_code in (429, 500, 502, 503, 504):
                    ra = r.headers.get("Retry-After", "")
                    if ra.isdigit():
                        pause = int(ra) + 1      # сервер сам говорит, сколько ждать
                    raise requests.HTTPError(f"HTTP {r.status_code}")
                return r
            except requests.RequestException as e:
                log(self.src, f"ошибка {url} (попытка {attempt}): {e}; пауза {pause} с")
                stop_event.wait(pause)
        return None


# ----------------------------------------------------------- Wikipedia ---

class WikiSource:
    def __init__(self, cfg, con):
        self.c = cfg["sources"]["wikipedia"]
        self.name = self.c["name"]
        self.con = con
        self.http = Http(cfg, self.name, self.c.get("delay"))
        self.api = self.c["api"]

    def api_get(self, **params):
        params.update(action="query", format="json", formatversion="2")
        r = self.http.get(self.api, params=params)
        if r is None or r.status_code != 200:
            return None
        return r.json()

    def seed(self):
        """Обход дерева категорий в ширину; состояние обхода хранится в wiki_cats."""
        con = self.con
        if get_state(con, "wiki_seeded") == "1":
            return
        for cat in self.c["seed_categories"]:
            con.execute("INSERT OR IGNORE INTO wiki_cats(title,depth) VALUES(?,0)", (cat,))
        target = int(self.c["max_docs"] * 1.05)
        while not stop_event.is_set():
            pending = con.execute("SELECT COUNT(*) FROM frontier WHERE source=?", (self.name,)).fetchone()[0]
            if pending >= target:
                break
            row = con.execute("SELECT title, depth FROM wiki_cats WHERE done=0 ORDER BY depth, id LIMIT 1").fetchone()
            if not row:
                break
            cat, depth = row
            cont, added, failed = None, 0, False
            while True:
                params = dict(generator="categorymembers", gcmtitle=cat, gcmtype="page|subcat",
                              gcmlimit="max", prop="info")
                if cont:
                    params["gcmcontinue"] = cont
                data = self.api_get(**params)
                if data is None:
                    failed = True
                    break
                seq = next_seq(con)
                con.execute("BEGIN")
                for p in data.get("query", {}).get("pages", []):
                    if p.get("ns") == 0 and p.get("length", 0) >= self.c["min_bytes"]:
                        cur = con.execute("INSERT OR IGNORE INTO frontier(url,source,seq,extra) VALUES(?,?,?,?)",
                                          (wiki_url(p["title"]), self.name, seq, str(p["pageid"])))
                        added += cur.rowcount
                        seq += 1
                    elif p.get("ns") == 14 and depth < self.c["max_depth"]:
                        con.execute("INSERT OR IGNORE INTO wiki_cats(title,depth) VALUES(?,?)", (p["title"], depth + 1))
                con.execute("COMMIT")
                cont = data.get("continue", {}).get("gcmcontinue")
                if not cont:
                    break
            if failed:      # категорию не помечаем обработанной — повторим позже
                log(self.name, f"категория «{cat}»: ошибка API, повтор через минуту")
                stop_event.wait(60)
                continue
            con.execute("UPDATE wiki_cats SET done=1 WHERE title=?", (cat,))
            log(self.name, f"категория «{cat}» (глубина {depth}): +{added} статей, в очереди {pending + added}")
        else:
            return
        set_state(con, "wiki_seeded", 1)

    def fetch_pages(self, pageids):
        data = self.api_get(pageids="|".join(pageids), prop="revisions",
                            rvprop="ids|content", rvslots="main")
        if data is None:
            return []
        out = []
        for p in data.get("query", {}).get("pages", []):
            if p.get("missing") or not p.get("revisions"):
                continue
            rev = p["revisions"][0]
            content = rev["slots"]["main"].get("content", "")
            out.append((str(p["pageid"]), p["title"], str(rev["revid"]), content))
        return out

    def crawl(self):
        con, b = self.con, int(self.c["batch"])
        while not stop_event.is_set():
            have = doc_count(con, self.name)
            if have >= self.c["max_docs"]:
                break
            rows = con.execute("SELECT url, extra FROM frontier WHERE source=? AND status=0 ORDER BY seq LIMIT ?",
                               (self.name, min(b, self.c["max_docs"] - have))).fetchall()
            if not rows:
                break
            by_id = {extra: url for url, extra in rows}
            got = self.fetch_pages(list(by_id))
            for pageid, title, revid, content in got:
                url = by_id.pop(pageid)
                save_document(con, url, self.name, title, content, version=revid,
                              content_hash=text_hash(self.name, content, title))
            for url in by_id.values():   # удалены / недоступны
                con.execute("UPDATE frontier SET status=2 WHERE url=?", (url,))
            have += len(got)
            if have % 1000 < len(got):
                log(self.name, f"обкачано {have}")
        log(self.name, f"обкачка завершена: {doc_count(con, self.name)} документов")

    def recrawl(self, older_than):
        """Переобкачка: сравниваем lastrevid; содержимое качаем только у изменившихся."""
        con, b = self.con, int(self.c["batch"])
        rows = con.execute("SELECT f.extra, d.url, d.version FROM documents d JOIN frontier f ON f.url=d.url "
                           "WHERE d.source=? AND d.fetched_at<?", (self.name, older_than)).fetchall()
        changed = 0
        for i in range(0, len(rows), b):
            if stop_event.is_set():
                return
            chunk = rows[i:i + b]
            data = self.api_get(pageids="|".join(r[0] for r in chunk), prop="info")
            if data is None:
                continue
            last = {str(p["pageid"]): str(p.get("lastrevid")) for p in data["query"]["pages"]}
            stale = [r for r in chunk if last.get(r[0]) and last[r[0]] != r[2]]
            same = [r for r in chunk if r not in stale]
            con.executemany("UPDATE documents SET fetched_at=? WHERE url=?", [(int(time.time()), r[1]) for r in same])
            if stale:
                for pageid, title, revid, content in self.fetch_pages([r[0] for r in stale]):
                    url = next(r[1] for r in stale if r[0] == pageid)
                    save_document(con, url, self.name, title, content, version=revid,
                                  content_hash=text_hash(self.name, content, title))
                    changed += 1
        log(self.name, f"переобкачка: проверено {len(rows)}, обновлено {changed}")


# ---------------------------------------------------------- history.ru ---

class HistoryRuSource:
    def __init__(self, cfg, con):
        self.c = cfg["sources"]["historyru"]
        self.name = self.c["name"]
        self.con = con
        self.http = Http(cfg, self.name)

    def seed(self):
        con = self.con
        if get_state(con, "historyru_seeded") == "1":
            return
        urls = []
        for sm in self.c["sitemaps"]:
            r = self.http.get(sm)
            if r is None or r.status_code != 200:
                log(self.name, f"не удалось скачать {sm}")
                return
            import re
            urls += re.findall(r"<loc>\s*([^<\s]+)\s*</loc>", r.text)
        seq = next_seq(con)
        con.execute("BEGIN")
        n = 0
        for prefix in self.c["include_prefixes"]:       # приоритет — порядок префиксов
            for u in urls:
                if u.startswith(prefix):
                    cur = con.execute("INSERT OR IGNORE INTO frontier(url,source,seq) VALUES(?,?,?)",
                                      (normalize_url(u), self.name, seq))
                    n += cur.rowcount
                    seq += 1
        set_state(con, "historyru_seeded", 1)
        con.execute("COMMIT")
        log(self.name, f"из sitemap в очередь добавлено {n} URL")

    def fetch_one(self, url, old=None):
        headers = {}
        if old:
            if old["etag"]:
                headers["If-None-Match"] = old["etag"]
            if old["last_modified"]:
                headers["If-Modified-Since"] = old["last_modified"]
        r = self.http.get(url, headers=headers)
        if r is None:
            return "error"
        if r.status_code == 304:
            return "not_modified"
        if r.status_code != 200:
            return f"http_{r.status_code}"
        r.encoding = r.encoding or "utf-8"
        raw = r.text
        title, text = parsers.historyru_to_text(raw)
        h = hashlib.sha1(text.encode("utf-8")).hexdigest()
        if old and old["content_hash"] == h:
            return "not_modified"
        save_document(self.con, url, self.name, title, raw, etag=r.headers.get("ETag"),
                      last_modified=r.headers.get("Last-Modified"), content_hash=h)
        return "saved"

    def crawl(self):
        con = self.con
        have = doc_count(con, self.name)
        while not stop_event.is_set() and have < self.c["max_docs"]:
            row = con.execute("SELECT url FROM frontier WHERE source=? AND status=0 ORDER BY seq LIMIT 1",
                              (self.name,)).fetchone()
            if not row:
                break
            res = self.fetch_one(row[0])
            if res == "saved":
                have += 1
                if have % 500 == 0:
                    log(self.name, f"обкачано {have}")
            else:
                con.execute("UPDATE frontier SET status=2 WHERE url=?", (row[0],))
                log(self.name, f"{row[0]}: {res}")
        log(self.name, f"обкачка завершена: {doc_count(con, self.name)} документов")

    def recrawl(self, older_than):
        con = self.con
        con.row_factory = "dict"
        rows = con.execute("SELECT url, etag, last_modified, content_hash FROM documents "
                           "WHERE source=? AND fetched_at<?", (self.name, older_than)).fetchall()
        con.row_factory = None
        changed = 0
        for old in rows:
            if stop_event.is_set():
                return
            res = self.fetch_one(old["url"], old)
            if res == "saved":
                changed += 1
            elif res == "not_modified":
                con.execute("UPDATE documents SET fetched_at=? WHERE url=?", (int(time.time()), old["url"]))
        log(self.name, f"переобкачка: проверено {len(rows)}, обновлено {changed}")


# ---------------------------------------------------------------- main ---

def run_source(cls, cfg):
    con = connect(cfg["db"]["dsn"])
    src = cls(cfg, con)
    try:
        src.seed()
        src.crawl()
        older = int(time.time() - float(cfg["logic"]["recrawl_after_days"]) * 86400)
        src.recrawl(older)
    except KeyboardInterrupt:
        pass
    except Exception as e:  # noqa: BLE001 — поток не должен падать молча
        log(src.name, f"АВАРИЯ: {e!r}")
        raise
    finally:
        con.close()


def main():
    if len(sys.argv) != 2:
        print("usage: python crawler.py config.yaml", file=sys.stderr)
        sys.exit(2)
    with open(sys.argv[1], encoding="utf-8") as f:
        cfg = yaml.safe_load(f)
    con = connect(cfg["db"]["dsn"])
    con.executescript(SCHEMA)
    con.close()

    threads = []
    for key, cls in (("wikipedia", WikiSource), ("historyru", HistoryRuSource)):
        if cfg["sources"].get(key, {}).get("enabled"):
            t = threading.Thread(target=run_source, args=(cls, cfg), name=key, daemon=True)
            t.start()
            threads.append(t)
    try:
        while any(t.is_alive() for t in threads):
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("остановка… (состояние сохранено, при перезапуске обкачка продолжится)", flush=True)
        stop_event.set()
        for t in threads:
            t.join(timeout=60)


if __name__ == "__main__":
    main()

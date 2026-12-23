"""ЛР8 (и ЛР4). Веб-интерфейс булева поиска.

Запуск из корня проекта:  py search/web.py [--port 8080]
Открыть в браузере:       http://127.0.0.1:8080/

Поиск выполняет C++-утилита bin/search: веб-сервер держит два её процесса открытыми
(обычный индекс data/index.bin и индекс со стеммингом data/index_stem.bin), отправляет
запрос строкой на stdin и читает ответ до пустой строки. Python здесь только «обвязка»:
форма, постраничная выдача (по 50 результатов) и HTML.
"""
import argparse
import html
import os
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, quote, unquote, urlparse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, "bin", "search" + (".exe" if os.name == "nt" else ""))
PAGE = 50


class Engine:
    """Процесс bin/search с загруженным индексом."""

    def __init__(self, index):
        self.index = index
        self.p = subprocess.Popen([EXE, "--index", index, "--format", "full"], cwd=ROOT,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.cache = {}

    def query(self, q):
        if q in self.cache:
            return self.cache[q]
        self.p.stdin.write((q.replace("\n", " ") + "\n").encode("utf-8"))
        self.p.stdin.flush()
        found, ms, error, docs = 0, 0.0, None, []
        while True:
            line = self.p.stdout.readline().decode("utf-8").rstrip("\r\n")
            if line == "":
                break
            parts = line.split("\t")
            if parts[0] == "QUERY":
                continue
            if parts[0] == "FOUND":
                found, ms = int(parts[1]), float(parts[2])
            elif parts[0] == "ERROR":
                error = parts[1]
            elif len(parts) >= 4:
                docs.append((parts[0], parts[1], parts[2], parts[3]))
        res = {"found": found, "ms": ms, "error": error, "docs": docs}
        if len(self.cache) > 200:
            self.cache.clear()
        self.cache[q] = res
        return res


ENGINES = {}

STYLE = """
:root { --bg:#F3F5F7; --surface:#fff; --ink:#16202B; --muted:#586474; --line:#D8DEE5; --accent:#1C6870;
        --accent-soft:#E1EEEF; --bad:#9B2C2C; color-scheme: light dark; }
@media (prefers-color-scheme: dark) { :root { --bg:#0E1319; --surface:#151C24; --ink:#E2E7ED; --muted:#94A1B1;
        --line:#27323E; --accent:#5EB5BE; --accent-soft:#15313A; --bad:#F08A8A; } }
* { box-sizing: border-box; }
body { margin:0; background:var(--bg); color:var(--ink); font:16px/1.55 "Segoe UI", system-ui, sans-serif; }
main { max-width: 860px; margin: 0 auto; padding: 28px 16px 60px; }
h1 { font-size: 24px; margin: 0 0 4px; }
.sub { color: var(--muted); margin: 0 0 18px; font-size: 14px; }
form { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; }
input[type=text] { flex: 1; min-width: 240px; font: inherit; padding: 9px 12px; border: 1px solid var(--line);
                   border-radius: 8px; background: var(--surface); color: var(--ink); }
button { font: inherit; font-weight: 600; padding: 9px 16px; border: 0; border-radius: 8px;
         background: var(--accent); color: #fff; cursor: pointer; }
label { font-size: 14px; color: var(--muted); display: inline-flex; gap: 6px; align-items: center; }
.help { font-size: 13px; color: var(--muted); margin: 10px 0 22px; }
code { font-family: Consolas, monospace; background: var(--accent-soft); padding: 1px 5px; border-radius: 4px; }
.meta { margin: 0 0 12px; color: var(--muted); }
.meta b { color: var(--ink); }
.err { color: var(--bad); font-weight: 600; }
ol { padding-left: 0; list-style: none; margin: 0; display: grid; gap: 10px; }
li { background: var(--surface); border: 1px solid var(--line); border-radius: 10px; padding: 10px 14px; }
li a { color: var(--accent); font-weight: 600; text-decoration: none; }
li a:hover { text-decoration: underline; }
.u { font-size: 12.5px; color: var(--muted); word-break: break-all; }
.src { font-size: 11px; font-weight: 700; text-transform: uppercase; letter-spacing: .05em; color: var(--muted); }
.pages { display: flex; gap: 6px; flex-wrap: wrap; margin-top: 18px; }
.pages a, .pages span { padding: 5px 10px; border-radius: 6px; border: 1px solid var(--line); text-decoration: none;
                        color: var(--ink); font-size: 14px; }
.pages span { background: var(--accent); color: #fff; border-color: var(--accent); }
"""


def render(q, stem, page, res):
    e = html.escape
    out = [f"<!doctype html><html lang=ru><head><meta charset=utf-8>"
           f"<meta name=viewport content='width=device-width, initial-scale=1'>"
           f"<title>Поиск по корпусу «История»</title><style>{STYLE}</style></head><body><main>"
           f"<h1>Поиск по корпусу «История»</h1>"
           f"<p class=sub>Булев поиск · 32 828 документов: ru.wikipedia и history.ru</p>"
           f"<form method=get action=/search><input type=text name=q value=\"{e(q)}\" autofocus "
           f"placeholder='например: (куликовская || ледовое) битва !памятник'>"
           f"<label><input type=checkbox name=stem value=1 {'checked' if stem else ''}> стемминг</label>"
           f"<button>Найти</button></form>"
           f"<p class=help>Синтаксис: пробел или <code>&amp;&amp;</code> — И, <code>||</code> — ИЛИ, "
           f"<code>!</code> — НЕ, скобки <code>( )</code>. Стемминг — поиск без учёта словоформ (ЛР4).</p>"]
    if res is not None:
        if res["error"]:
            out.append(f"<p class='meta err'>Ошибка в запросе: {e(res['error'])}</p>")
        else:
            n = res["found"]
            out.append(f"<p class=meta>Найдено: <b>{n}</b> · время поиска {res['ms']:.3f} мс"
                       f"{' · со стеммингом' if stem else ''}</p>")
            docs = res["docs"][page * PAGE:(page + 1) * PAGE]
            out.append(f"<ol start={page * PAGE + 1}>")
            for doc_id, src, title, url in docs:
                out.append(f"<li><div class=src>{e(src)} · документ {e(doc_id)}</div>"
                           f"<a href=\"{e(url)}\" target=_blank rel=noopener>{e(title or '(без заголовка)')}</a>"
                           f"<div class=u>{e(unquote(url))}</div></li>")
            out.append("</ol>")
            pages = (n + PAGE - 1) // PAGE
            if pages > 1:
                out.append("<div class=pages>")
                lo, hi = max(0, page - 5), min(pages, page + 6)
                for p in range(lo, hi):
                    if p == page:
                        out.append(f"<span>{p + 1}</span>")
                    else:
                        out.append(f"<a href=\"/search?q={quote(q)}&page={p + 1}{'&stem=1' if stem else ''}\">{p + 1}</a>")
                if hi < pages:
                    out.append(f"<a href=\"/search?q={quote(q)}&page={pages}{'&stem=1' if stem else ''}\">… {pages}</a>")
                out.append("</div>")
    out.append("</main></body></html>")
    return "".join(out).encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        u = urlparse(self.path)
        if u.path not in ("/", "/search"):
            self.send_error(404)
            return
        params = parse_qs(u.query)
        q = params.get("q", [""])[0].strip()
        stem = params.get("stem", ["0"])[0] == "1"
        try:
            page = max(0, int(params.get("page", ["1"])[0]) - 1)
        except ValueError:
            page = 0
        res = ENGINES["stem" if stem else "plain"].query(q) if q else None
        body = render(q, stem, page, res)
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, fmt, *args):
        sys.stderr.write("%s\n" % (fmt % args))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8080)
    args = ap.parse_args()
    ENGINES["plain"] = Engine("data/index.bin")
    ENGINES["stem"] = Engine("data/index_stem.bin")
    srv = HTTPServer(("127.0.0.1", args.port), Handler)
    print(f"Поиск запущен: http://127.0.0.1:{args.port}/  (Ctrl+C — остановить)", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()

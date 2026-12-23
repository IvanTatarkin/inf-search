"""ЛР1. Выделение текста из «сырых» документов двух источников.

* ru.wikipedia  — исходник статьи в вики-разметке (wikitext);
* history.ru    — HTML-страница (Vue SSR), текст статьи в <div class="hstrf-editor">.
"""
import html
import re
from html.parser import HTMLParser

# ---------------------------------------------------------------- wikitext ---

# Секции в конце статьи, которые не являются её текстом.
_TAIL_SECTIONS = ("примечания", "литература", "ссылки", "см. также", "источники",
                  "комментарии", "библиография", "сноски")

# Теги, содержимое которых выбрасываем целиком.
_DROP_TAGS = ("ref", "gallery", "math", "timeline", "syntaxhighlight", "source",
              "score", "imagemap", "mapframe", "graph", "templatedata", "chem", "hiero")

# Шаблоны, у которых в текст попадает первый / второй параметр.
_TPL_FIRST = {"нп", "нп1", "нп2", "нп3", "нп4", "нп5", "iw", "не переведено", "s",
              "comment", "abbr", "num", "nobr", "nowrap", "lang", "sfn-text",
              "термин", "кавычки", "из", "статья", "уточнение"}
_TPL_SECOND = ("lang-",)  # {{lang-la|Lucius}} -> Lucius

_FILE_NS = ("файл:", "file:", "изображение:", "image:", "медиа:", "media:")
_DROP_LINK_NS = ("категория:", "category:") + _FILE_NS


def _strip_balanced(text, open_s, close_s, repl=None):
    """Удаляет (или заменяет через repl(inner)) сбалансированные конструкции
    open_s ... close_s с учётом вложенности."""
    out = []
    i, n = 0, len(text)
    lo, lc = len(open_s), len(close_s)
    while i < n:
        j = text.find(open_s, i)
        if j < 0:
            out.append(text[i:])
            break
        out.append(text[i:j])
        depth, k = 1, j + lo
        while k < n and depth:
            if text.startswith(open_s, k):
                depth += 1
                k += lo
            elif text.startswith(close_s, k):
                depth -= 1
                k += lc
            else:
                k += 1
        inner = text[j + lo:k - lc] if depth == 0 else text[j + lo:]
        if repl is not None:
            out.append(repl(inner))
        i = k
    return "".join(out)


def _split_params(inner):
    """Делит содержимое шаблона по '|' верхнего уровня."""
    parts, depth, cur = [], 0, []
    i = 0
    while i < len(inner):
        two = inner[i:i + 2]
        if two in ("{{", "[["):
            depth += 1; cur.append(two); i += 2; continue
        if two in ("}}", "]]"):
            depth -= 1; cur.append(two); i += 2; continue
        if inner[i] == "|" and depth == 0:
            parts.append("".join(cur)); cur = []; i += 1; continue
        cur.append(inner[i]); i += 1
    parts.append("".join(cur))
    return parts


def _template(inner):
    parts = _split_params(inner)
    name = parts[0].strip().lower()
    positional = [p for p in parts[1:] if "=" not in p.split("[[")[0]]
    if name in _TPL_FIRST and positional:
        return positional[0]
    if name.startswith(_TPL_SECOND) and len(positional) >= 1:
        return positional[-1] if len(positional) == 1 else positional[0]
    return " "


def _link(inner):
    low = inner.lstrip(":").lower()
    if low.startswith(_DROP_LINK_NS):
        return " "
    if re.match(r"^[a-z\-]{2,12}:", low):          # интервики [[en:...]]
        return " "
    parts = _split_params(inner)
    return parts[-1] if len(parts) > 1 else parts[0].lstrip(":")


def wiki_to_text(wikitext):
    t = wikitext
    t = re.sub(r"<!--.*?-->", " ", t, flags=re.S)
    for tag in _DROP_TAGS:
        t = re.sub(rf"<{tag}\b[^>]*/>", " ", t, flags=re.I)
        t = re.sub(rf"<{tag}\b[^>]*>.*?</{tag}\s*>", " ", t, flags=re.I | re.S)
    t = re.sub(r"<nowiki>(.*?)</nowiki>", r"\1", t, flags=re.S)
    # шаблоны: сначала самые вложенные — обрабатываем рекурсивно через repl
    for _ in range(3):
        if "{{" not in t:
            break
        t = _strip_balanced(t, "{{", "}}", lambda s: _template(_strip_balanced(s, "{{", "}}", _template)))
    t = _strip_balanced(t, "{|", "|}")                 # таблицы
    t = _strip_balanced(t, "[[", "]]", lambda s: _link(_strip_balanced(s, "[[", "]]", _link)))
    t = re.sub(r"\[(?:https?:)?//[^\s\]]+\s+([^\]]*)\]", r"\1", t)   # [http://x текст]
    t = re.sub(r"\[(?:https?:)?//[^\]]*\]", " ", t)
    t = re.sub(r"https?://\S+", " ", t)
    t = re.sub(r"__[A-ZА-ЯЁ_]+__", " ", t)
    t = re.sub(r"'{2,5}", "", t)
    t = re.sub(r"<[^>]+>", " ", t)
    t = html.unescape(t)

    lines, out = t.split("\n"), []
    for line in lines:
        s = line.strip()
        m = re.match(r"^(=+)\s*(.*?)\s*\1$", s)
        if m:
            head = m.group(2).strip().lower()
            if head in _TAIL_SECTIONS:
                break                                  # дальше только служебные разделы
            out.append(m.group(2).strip())
            continue
        s = re.sub(r"^[*#:;]+\s*", "", s)
        if s.startswith(("|", "!")):                   # обломки таблиц
            continue
        out.append(s)
    text = "\n".join(out)
    text = re.sub(r"[ \t ]+", " ", text)
    text = re.sub(r" +([,.;:)])", r"\1", text)
    text = re.sub(r"\(\s*[,;]?\s*\)", "", text)
    text = re.sub(r"\n\s*\n+", "\n", text)
    return text.strip()


# -------------------------------------------------------------------- HTML ---

_BLOCK = {"p", "div", "br", "h1", "h2", "h3", "h4", "h5", "h6", "li", "tr",
          "blockquote", "section", "article", "figcaption", "table"}
_SKIP = {"script", "style", "noscript", "svg", "template", "button", "iframe"}
# Анонс дублирует первый абзац статьи — пропускаем.
_SKIP_CLASSES = {"editor-main-image__announce"}
_VOID = {"br", "img", "hr", "input", "meta", "link", "source", "wbr", "area", "col", "embed"}


class _HistoryRuParser(HTMLParser):
    """Собирает текст из <div class="hstrf-editor"> и заголовок статьи."""

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.capture_depth = 0     # >0 — внутри контейнера статьи (глубина вложенности)
        self.skip_depth = 0
        self.in_title = False
        self.title = []
        self.page_title = []
        self.in_page_title = False
        self.chunks = []

    def handle_starttag(self, tag, attrs):
        if tag in _VOID:
            if tag == "br" and self.capture_depth:
                self.chunks.append("\n")
            return
        cls = dict(attrs).get("class") or ""
        if tag == "title":
            self.in_page_title = True
        if self.capture_depth:
            self.capture_depth += 1
            if self.skip_depth:
                self.skip_depth += 1
            elif tag in _SKIP or _SKIP_CLASSES & set(cls.split()):
                self.skip_depth = 1
            if tag == "h1" and "editor-main-image__title" in cls.split():
                self.in_title = True
            if tag in _BLOCK:
                self.chunks.append("\n")
        elif tag == "div" and "hstrf-editor" in cls.split() and not self.chunks:
            self.capture_depth = 1

    def handle_endtag(self, tag):
        if tag in _VOID:
            return
        if tag == "title":
            self.in_page_title = False
        if self.capture_depth:
            if self.skip_depth:
                self.skip_depth -= 1
            if tag == "h1":
                self.in_title = False
            if tag in _BLOCK:
                self.chunks.append("\n")
            self.capture_depth -= 1

    def handle_data(self, data):
        if self.in_page_title:
            self.page_title.append(data)
        if self.capture_depth and not self.skip_depth:
            if self.in_title:
                self.title.append(data)
            self.chunks.append(data)


# Служебные строки внутри контейнера статьи (время чтения, кнопка теста, источник обложки).
_SERVICE_LINE = re.compile(r"^\s*(На чтение:\s*\d+\s*мин|Пройти тест по теме\s*$|Источник обложки:)")


def historyru_to_text(raw_html):
    p = _HistoryRuParser()
    p.feed(raw_html)
    p.close()
    title = " ".join("".join(p.title).split())
    if not title:
        title = "".join(p.page_title).split("|")[0].strip()
    text = "".join(p.chunks)
    text = re.sub(r"[ \t ​]+", " ", text)
    text = re.sub(r"https?://\S+", " ", text)
    text = "\n".join(s.strip() for s in text.split("\n") if not _SERVICE_LINE.match(s))
    text = re.sub(r"\n{2,}", "\n", text).strip()
    return title, text


# ------------------------------------------------------------------ общий ---

def extract(source, raw, title=None):
    """Возвращает (title, text) для документа источника source."""
    if source == "ru.wikipedia":
        return title or "", wiki_to_text(raw)
    if source == "history.ru":
        return historyru_to_text(raw)
    raise ValueError(f"unknown source {source!r}")

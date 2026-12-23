"""ЛР1. Выделение текста из базы робота и статистика корпуса.

Запуск:  python extract_corpus.py [config.yaml] [out_dir]

Создаёт:
  out_dir/corpus.txt  — один документ на строку: "<doc_id>\\t<текст>" (переводы строк -> пробелы),
                        вход для токенизатора (ЛР3);
  out_dir/docs.tsv    — doc_id, источник, url, заголовок;
  out_dir/stats.json  — статистика корпуса (используется в отчёте);
  out_dir/samples/    — по 2 примера «сырого» документа и выделенного текста на источник.
"""
import json
import os
import re
import sys
import time
import zlib

import yaml

import db
import parsers


def markup_stats(source, raw):
    if source == "ru.wikipedia":
        return {
            "templates": raw.count("{{"),
            "links": raw.count("[["),
            "refs": len(re.findall(r"<ref[\s>]", raw)),
            "categories": len(re.findall(r"\[\[Категория:", raw)),
            "headings": len(re.findall(r"^==", raw, flags=re.M)),
            "tables": raw.count("{|"),
        }
    return {
        "tags": raw.count("<"),
        "style_bytes": sum(len(m) for m in re.findall(r"<style.*?</style>", raw, flags=re.S)),
        "script_bytes": sum(len(m) for m in re.findall(r"<script.*?</script>", raw, flags=re.S)),
        "links": raw.count("<a "),
        "images": raw.count("<img"),
    }


def main():
    cfg_path = sys.argv[1] if len(sys.argv) > 1 else "config.yaml"
    out = sys.argv[2] if len(sys.argv) > 2 else "data"
    with open(cfg_path, encoding="utf-8") as f:
        cfg = yaml.safe_load(f)
    os.makedirs(os.path.join(out, "samples"), exist_ok=True)

    con = db.connect(cfg["db"]["replica_dsn"])     # массовое чтение — с реплики
    t0 = time.time()
    st = {}
    doc_id = 0
    with open(os.path.join(out, "corpus.txt"), "w", encoding="utf-8", newline="\n") as fc, \
         open(os.path.join(out, "docs.tsv"), "w", encoding="utf-8", newline="\n") as fd:
        fd.write("doc_id\tsource\turl\ttitle\n")
        for url, source, title, raw_z, raw_size, db_size in con.stream(
                "SELECT url, source, title, raw, raw_size, length(raw) FROM documents ORDER BY source DESC, id"):
            raw = zlib.decompress(raw_z).decode("utf-8")
            title2, text = parsers.extract(source, raw, title)
            s = st.setdefault(source, {"docs": 0, "raw_bytes": 0, "stored_bytes": 0, "text_bytes": 0,
                                       "words": 0, "empty": 0, "markup": {}, "min_words": 10 ** 9,
                                       "max_words": 0})
            words = len(text.split())
            if words < 20:          # пустые / служебные страницы в корпус не берём
                s["empty"] += 1
                continue
            doc_id += 1
            tb = len(text.encode("utf-8"))
            s["docs"] += 1
            s["raw_bytes"] += raw_size
            s["stored_bytes"] += db_size
            s["text_bytes"] += tb
            s["words"] += words
            s["min_words"] = min(s["min_words"], words)
            s["max_words"] = max(s["max_words"], words)
            for k, v in markup_stats(source, raw).items():
                s["markup"][k] = s["markup"].get(k, 0) + v
            one_line = " ".join(text.split())
            fc.write(f"{doc_id}\t{one_line}\n")
            fd.write(f"{doc_id}\t{source}\t{url}\t{(title2 or '').replace(chr(9), ' ')}\n")
            if s["docs"] in (1, 50):
                tag = "wiki" if source == "ru.wikipedia" else "historyru"
                ext = "wiki" if tag == "wiki" else "html"
                with open(os.path.join(out, "samples", f"{tag}_{s['docs']}_raw.{ext}"), "w", encoding="utf-8") as f:
                    f.write(raw)
                with open(os.path.join(out, "samples", f"{tag}_{s['docs']}_text.txt"), "w", encoding="utf-8") as f:
                    f.write(f"{title2}\n{url}\n\n{text}\n")

    total = {"docs": 0, "raw_bytes": 0, "stored_bytes": 0, "text_bytes": 0, "words": 0}
    for s in st.values():
        n = max(s["docs"], 1)
        s["avg_raw_bytes"] = s["raw_bytes"] / n
        s["avg_text_bytes"] = s["text_bytes"] / n
        s["avg_words"] = s["words"] / n
        s["text_share"] = s["text_bytes"] / max(s["raw_bytes"], 1)
        s["markup_avg"] = {k: v / n for k, v in s.pop("markup").items()}
        for k in total:
            total[k] += s[k]
    n = max(total["docs"], 1)
    total.update(avg_raw_bytes=total["raw_bytes"] / n, avg_text_bytes=total["text_bytes"] / n,
                 avg_words=total["words"] / n, text_share=total["text_bytes"] / max(total["raw_bytes"], 1))
    result = {"sources": st, "total": total, "seconds": round(time.time() - t0, 1)}
    with open(os.path.join(out, "stats.json"), "w", encoding="utf-8") as f:
        json.dump(result, f, ensure_ascii=False, indent=2)

    mb = lambda b: f"{b / 2 ** 20:,.1f} МБ".replace(",", " ")
    kb = lambda b: f"{b / 2 ** 10:,.1f} КБ".replace(",", " ")
    print(f"{'источник':<14}{'докум.':>8}{'сырые':>12}{'в БД (zlib)':>13}{'текст':>11}"
          f"{'ср. сырой':>11}{'ср. текст':>11}{'ср. слов':>9}")
    for name, s in list(st.items()) + [("ВСЕГО", total)]:
        print(f"{name:<14}{s['docs']:>8}{mb(s['raw_bytes']):>12}{mb(s['stored_bytes']):>13}{mb(s['text_bytes']):>11}"
              f"{kb(s['avg_raw_bytes']):>11}{kb(s['avg_text_bytes']):>11}{s['avg_words']:>9.0f}")
    print(f"готово за {result['seconds']} с")


if __name__ == "__main__":
    main()

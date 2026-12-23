"""Сводка для отчётов ЛР4, ЛР7, ЛР8: размеры индексов, запросы, точность выборки.

Запуск из корня проекта:  py eval/measure.py
Пишет data/grade3.json. Разметка выборки — по правилам из eval/queries.tsv
(ключевые слова в заголовке и фрагменте), это оценка точности выдачи, а не полный qrels.
"""
import json
import os
import struct
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)


def parse_log(path):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        if ":" not in line:
            continue
        k, v = line.split(":", 1)
        out[k.strip()] = v.strip()
    return out


def header(path):
    data = open(path, "rb").read(64)
    version, flags, n_docs, n_terms, _ = struct.unpack_from("<5I", data, 4)
    offs = struct.unpack_from("<5Q", data, 24)
    size = os.path.getsize(path)
    names = ("docs", "docstr", "dict", "post", "strings")
    sections = {}
    bounds = list(offs) + [size]
    for name, a, b in zip(names, bounds, bounds[1:]):
        sections[name] = b - a
    return {"version": version, "flags": flags, "docs": n_docs, "terms": n_terms,
            "bytes": size, "sections": sections, "magic": data[:4].decode("ascii")}


def num(log, key):
    return float(log[key].split()[0])


def index_block(log_path, bin_path):
    log = parse_log(log_path)
    h = header(bin_path)
    return {
        "mode": log["mode"],
        "documents": int(num(log, "documents")),
        "tokens": int(num(log, "tokens")),
        "terms": int(num(log, "terms")),
        "avg_term_length": num(log, "avg term length"),
        "postings": int(num(log, "postings")),
        "input_kb": num(log, "input"),
        "bytes": h["bytes"],
        "sections": {k: int(log[k]) for k in ("docs table", "doc strings", "dictionary", "postings", "term strings")},
        "time": num(log, "time"),
        "build": num(log, "build"),
        "stem": num(log, "stem"),
        "sort": num(log, "sort"),
        "write": num(log, "write"),
        "docs_per_s": num(log, "speed"),
        "header_docs": h["docs"],
        "header_terms": h["terms"],
        "stemmed": bool(h["flags"] & 1),
    }


RULES = {
    "q01": lambda t: "куликов" in t and "битв" in t,
    "q02": lambda t: "ледов" in t and "побоищ" in t,
    "q03": lambda t: "крещен" in t and "рус" in t,
    "q04": lambda t: "петр" in t and "реформ" in t,
    "q05": lambda t: "1812" in t and ("отечествен" in t or "войн" in t),
    "q06": lambda t: "бородин" in t,
    "q07": lambda t: "смутн" in t,
    "q08": lambda t: "полтав" in t and "битв" in t,
    "q09": lambda t: "декабрист" in t,
    "q10": lambda t: "севастопол" in t and ("оборон" in t or "осад" in t),
    "q11": lambda t: "казан" in t and ("взят" in t or "осад" in t or "1552" in t),
    "q12": lambda t: ("орден" in t or "кавалер" in t) and "георг" in t,
    "q13": lambda t: "петров" in t,
    "q14": lambda t: "орлов" in t,
    "q15": lambda t: "советск" in t and ("политик" in t or "деятел" in t or "министр" in t
                                         or "секретар" in t or "правительств" in t),
}


def judge():
    results = json.load(open("eval/results.json", encoding="utf-8"))
    rows = []
    with open("eval/to_judge.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            qid, doc, where, title, counts, snip = line.rstrip("\n").split("\t")
            text = (title + " " + snip).lower().replace("ё", "е")
            rel = bool(RULES[qid](text))
            rows.append({"qid": qid, "where": where, "rel": rel})
    per = []
    for qid, r in results.items():
        sub = [x for x in rows if x["qid"] == qid]
        def prec(mark):
            got = [x for x in sub if mark in x["where"]]
            rel = sum(x["rel"] for x in got)
            return rel, len(got)
        rp, np_ = prec("P")
        rs, ns_ = prec("S")
        per.append({
            "id": qid,
            "query": r["query"],
            "plain_found": r["plain"]["found"],
            "stem_found": r["stem"]["found"],
            "plain_ms": r["plain"]["ms"],
            "stem_ms": r["stem"]["ms"],
            "intersection": r["plain_in_stem"],
            "only_stem": r["only_stem"],
            "sample_rel_plain": rp,
            "sample_n_plain": np_,
            "sample_rel_stem": rs,
            "sample_n_stem": ns_,
        })
    def micro(rel_key, n_key):
        rel = sum(q[rel_key] for q in per)
        n = sum(q[n_key] for q in per)
        return rel, n, (rel / n if n else 0)
    pr, pn, pp = micro("sample_rel_plain", "sample_n_plain")
    sr, sn, sp = micro("sample_rel_stem", "sample_n_stem")
    return per, {"plain_rel": pr, "plain_n": pn, "plain_p": pp, "stem_rel": sr, "stem_n": sn, "stem_p": sp}


def examples():
    exe = os.path.join("bin", "search.exe" if os.name == "nt" else "search")
    queries = [
        "куликовской битвы",
        "куликовской || ледового",
        "куликовской !памятник",
        "(крещения || ледового) битвы",
    ]
    data = "\n".join(queries).encode("utf-8") + b"\n"
    out = {}
    for name, path in (("plain", "data/index.bin"), ("stem", "data/index_stem.bin")):
        p = subprocess.run([exe, "--index", path, "--format", "count"], input=data, capture_output=True, check=True)
        cur = []
        block = None
        for line in p.stdout.decode("utf-8").splitlines():
            if line.startswith("QUERY\t"):
                block = {"query": line.split("\t", 1)[1]}
            elif line.startswith("FOUND\t") and block is not None:
                _, n, ms = line.split("\t")
                block["found"] = int(n)
                block["ms"] = float(ms)
                cur.append(block)
                block = None
            elif line.startswith("ERROR") and block is not None:
                block["error"] = line
                cur.append(block)
                block = None
        out[name] = cur
    return out


def main():
    plain_bin = "data/index_rebuild.bin" if os.path.exists("data/index_rebuild.bin") else "data/index.bin"
    stem_bin = "data/index_stem_rebuild.bin" if os.path.exists("data/index_stem_rebuild.bin") else "data/index_stem.bin"
    plain = index_block("data/index_plain.log", plain_bin)
    stem = index_block("data/index_stem.log", stem_bin)
    per, quality = judge()
    payload = {"plain": plain, "stem": stem, "queries": per, "quality": quality, "examples": examples()}
    with open("data/grade3.json", "w", encoding="utf-8") as f:
        json.dump(payload, f, ensure_ascii=False, indent=1)
    q = quality
    print(f"plain P {q['plain_rel']}/{q['plain_n']} = {q['plain_p']:.3f}")
    print(f"stem  P {q['stem_rel']}/{q['stem_n']} = {q['stem_p']:.3f}")
    print(f"terms {plain['terms']} -> {stem['terms']}  bytes {plain['bytes']} -> {stem['bytes']}")
    for row in per:
        print(f"{row['id']} plain {row['plain_found']:6d} stem {row['stem_found']:6d}  "
              f"P {row['sample_rel_plain']}/{row['sample_n_plain']}  "
              f"S {row['sample_rel_stem']}/{row['sample_n_stem']}  {row['query']}")


if __name__ == "__main__":
    main()

"""ЛР4. Подготовка выборки для оценки качества поиска без стемминга и со стеммингом.

Запуск из корня проекта:  py eval/make_sample.py
  1. Каждый запрос из eval/queries.tsv выполняется утилитой bin/search по двум индексам:
     data/index.bin (без стемминга) и data/index_stem.bin (со стеммингом).
  2. Из каждой выдачи выбирается до 10 случайных документов (генератор с фиксированным
     зерном — выборка воспроизводима).
  3. Для разметки в eval/to_judge.tsv пишутся заголовок и фрагмент текста вокруг слов запроса.
Результаты поиска (полные списки doc_id) сохраняются в eval/results.json.
"""
import json
import os
import random
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
EXE = os.path.join("bin", "search" + (".exe" if os.name == "nt" else ""))
SAMPLE = 10


def run_queries(index, queries):
    data = "".join(q + "\n" for q in queries).encode("utf-8")
    p = subprocess.run([EXE, "--index", index, "--format", "ids"], input=data, capture_output=True, check=True)
    res, cur = [], None
    for line in p.stdout.decode("utf-8").split("\n"):
        if line.startswith("QUERY\t"):
            cur = {"ids": []}
        elif line.startswith("FOUND\t"):
            _, n, ms = line.split("\t")
            cur["found"], cur["ms"] = int(n), float(ms)
        elif line == "" and cur is not None:
            res.append(cur)
            cur = None
        elif cur is not None and line.strip().isdigit():
            cur["ids"].append(int(line))
    return res


def main():
    queries = []
    with open("eval/queries.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            qid, q, rel = line.rstrip("\n").split("\t")
            queries.append((qid, q, rel))
    plain = run_queries("data/index.bin", [q for _, q, _ in queries])
    stem = run_queries("data/index_stem.bin", [q for _, q, _ in queries])

    results = {}
    need = {}                                     # doc_id -> set(qid)
    for (qid, q, _), rp, rs in zip(queries, plain, stem):
        rnd = random.Random(qid)
        sp = sorted(rnd.sample(rp["ids"], min(SAMPLE, len(rp["ids"]))))
        rnd = random.Random(qid + "s")
        ss = sorted(rnd.sample(rs["ids"], min(SAMPLE, len(rs["ids"]))))
        results[qid] = {"query": q, "plain": {"found": rp["found"], "ms": rp["ms"], "sample": sp},
                        "stem": {"found": rs["found"], "ms": rs["ms"], "sample": ss},
                        "only_stem": len(set(rs["ids"]) - set(rp["ids"])),
                        "plain_in_stem": len(set(rp["ids"]) & set(rs["ids"]))}
        for d in set(sp) | set(ss):
            need.setdefault(d, set()).add(qid)
    with open("eval/results.json", "w", encoding="utf-8") as f:
        json.dump(results, f, ensure_ascii=False, indent=1)

    # заголовки и тексты нужных документов
    titles = {}
    with open("data/docs.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            p = line.rstrip("\n").split("\t")
            titles[int(p[0])] = p[3]
    texts = {}
    with open("data/corpus.txt", encoding="utf-8") as f:
        for line in f:
            d = int(line[:line.index("\t")])
            if d in need:
                texts[d] = line[line.index("\t") + 1:]

    qtext = {qid: q for qid, q, _ in queries}
    with open("eval/to_judge.tsv", "w", encoding="utf-8", newline="\n") as out:
        out.write("qid\tdoc_id\tin\ttitle\tcounts\tsnippet\n")
        for qid, q, _ in queries:
            r = results[qid]
            docs = sorted(set(r["plain"]["sample"]) | set(r["stem"]["sample"]))
            # префиксы слов запроса (≈ основы) — чтобы найти фрагмент и для словоформ
            words = [w for w in re.findall(r"\w+", q.lower()) if len(w) > 2 or w.isdigit()]
            prefs = [w[:max(4, len(w) - 2)] for w in words]
            for d in docs:
                t = texts.get(d, "")
                low = t.lower().replace("ё", "е")
                # сколько раз встречается каждое слово запроса (подсказка, насколько документ «о том»)
                counts = " ".join(f"{p}×{low.count(p)}" for p in prefs)
                # фрагмент, где рядом стоит больше всего разных слов запроса
                best, best_k = 0, -1
                for p in prefs:
                    for m in re.finditer(re.escape(p), low):
                        s0 = max(0, m.start() - 70)
                        win = low[s0:s0 + 200]
                        k = sum(1 for p2 in prefs if p2 in win)
                        if k > best_k:
                            best, best_k = s0, k
                        if best_k == len(prefs):
                            break
                    if best_k == len(prefs):
                        break
                snip = " ".join(t[best:best + 200].split())
                where = ("P" if d in r["plain"]["sample"] else "") + ("S" if d in r["stem"]["sample"] else "")
                out.write(f"{qid}\t{d}\t{where}\t{titles.get(d, '')}\t{counts}\t{snip}\n")
    print("запросов:", len(queries), " документов для разметки:",
          sum(len(set(results[q]["plain"]["sample"]) | set(results[q]["stem"]["sample"])) for q in results))


if __name__ == "__main__":
    main()


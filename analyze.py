"""Полный прогон обработки корпуса для отчётов ЛР1, ЛР3, ЛР5.

Запуск из корня проекта (после crawler.py и сборки):  python analyze.py
  1. extract_corpus.py  -> data/corpus.txt, data/docs.tsv, data/stats.json      (ЛР1)
  2. tokenizer          -> data/tokens.txt + замеры скорости на разных объёмах (ЛР3)
  3. termfreq           -> data/freq.tsv                                         (ЛР5)
  4. zipf_plot.py       -> reports/img/zipf.png, data/zipf.json                  (ЛР5)
Сводка — data/results.json.
"""
import json
import os
import re
import subprocess
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

ROOT = os.path.dirname(os.path.abspath(__file__))
os.chdir(ROOT)
EXE = ".exe" if os.name == "nt" else ""
TOK = os.path.join("bin", "tokenizer" + EXE)
TF = os.path.join("bin", "termfreq" + EXE)
PY = sys.executable
os.makedirs("reports/img", exist_ok=True)


def parse_stats(text):
    out = {}
    for line in text.splitlines():
        m = re.match(r"\s*([a-z ]+?):\s+([\d.]+)", line)
        if m:
            out[m.group(1).strip().replace(" ", "_")] = float(m.group(2))
    return out


def run_tok(args, stdin_path, stdout_path=None):
    with open(stdin_path, "rb") as fi:
        fo = open(stdout_path, "wb") if stdout_path else subprocess.DEVNULL
        p = subprocess.run([TOK, *args], stdin=fi, stdout=fo, stderr=subprocess.PIPE, check=True)
        if stdout_path:
            fo.close()
    return parse_stats(p.stderr.decode())


def main():
    res = {}
    print("== 1. выделение текста (ЛР1)")
    subprocess.run([PY, "extract_corpus.py", "config.yaml", "data"], check=True)
    with open("data/stats.json", encoding="utf-8") as f:
        res["corpus"] = json.load(f)
    ndocs = res["corpus"]["total"]["docs"]

    print("== 2. токенизация (ЛР3)")
    full = run_tok([], "data/corpus.txt", "data/tokens.txt")
    res["tokenizer_full"] = full
    print(full)
    # зависимость времени от объёма: --no-output, лучший из 3 запусков
    series = []
    for frac in (0.05, 0.1, 0.25, 0.5, 0.75, 1.0):
        n = max(1, int(ndocs * frac))
        runs = [run_tok(["--no-output", "--limit", str(n)], "data/corpus.txt") for _ in range(3)]
        best = min(runs, key=lambda r: r["time"])
        series.append({"docs": n, "kb": best["input"], "time": best["time"], "tokens": best["tokens"]})
        print(f"   {n:>6} док. {best['input'] / 1024:8.1f} МБ  {best['time']:.3f} с")
    res["tokenizer_series"] = series

    fig, ax = plt.subplots(figsize=(7, 4.5), dpi=130)
    xs = [s["kb"] / 1024 for s in series]
    ax.plot(xs, [s["time"] for s in series], "o-", color="#2b6cb0")
    ax.set_xlabel("объём входного текста, МБ")
    ax.set_ylabel("время токенизации, с")
    ax.set_title("Зависимость времени токенизации от объёма")
    ax.grid(alpha=0.3)
    ax.set_xlim(left=0); ax.set_ylim(bottom=0)
    fig.tight_layout(); fig.savefig("reports/img/tokenizer_time.png")

    print("== 3. частотный словарь (ЛР5)")
    with open("data/tokens.txt", "rb") as fi, open("data/freq.tsv", "wb") as fo:
        p = subprocess.run([TF], stdin=fi, stdout=fo, stderr=subprocess.PIPE, check=True)
    res["termfreq"] = parse_stats(p.stderr.decode())
    print(p.stderr.decode())

    print("== 4. закон Ципфа")
    subprocess.run([PY, "zipf/zipf_plot.py", "data/freq.tsv", "reports/img/zipf.png", "data/zipf.json"], check=True)
    with open("data/zipf.json", encoding="utf-8") as f:
        res["zipf"] = json.load(f)

    # по источникам — отдельные графики Ципфа (для сравнения)
    src_of = {}
    with open("data/docs.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            d, s = line.split("\t")[:2]
            src_of[d] = s
    for s, tag in (("ru.wikipedia", "wiki"), ("history.ru", "historyru")):
        part = f"data/tokens_{tag}.txt"
        with open("data/tokens.txt", encoding="utf-8") as fi, open(part, "w", encoding="utf-8", newline="\n") as fo:
            for line in fi:
                if src_of.get(line.split("\t", 1)[0]) == s:
                    fo.write(line)
        if os.path.getsize(part) == 0:
            print(f"   {s}: нет документов, пропуск")
            os.remove(part)
            continue
        with open(part, "rb") as fi, open(f"data/freq_{tag}.tsv", "wb") as fo:
            subprocess.run([TF], stdin=fi, stdout=fo, stderr=subprocess.DEVNULL, check=True)
        subprocess.run([PY, "zipf/zipf_plot.py", f"data/freq_{tag}.tsv", f"reports/img/zipf_{tag}.png",
                        f"data/zipf_{tag}.json"], check=True, stdout=subprocess.DEVNULL)
        with open(f"data/zipf_{tag}.json", encoding="utf-8") as f:
            res[f"zipf_{tag}"] = json.load(f)
        os.remove(part)

    print("== 5. примеры проблемных токенов")
    cyr = re.compile(r"[а-я]")
    lat = re.compile(r"[a-zà-ɏ]")
    probs = {"mixed_script": [], "long": [], "digits_letters": [], "hyphen_chain": [], "decimal_like": []}
    with open("data/freq.tsv", encoding="utf-8") as f:
        for line in f:
            _, fr, _, t = line.rstrip("\n").split("\t")
            fr = int(fr)
            if cyr.search(t) and lat.search(t) and len(probs["mixed_script"]) < 15:
                probs["mixed_script"].append([t, fr])
            if len(t) >= 30 and len(probs["long"]) < 10:
                probs["long"].append([t, fr])
            if re.fullmatch(r"\d+[а-я]+", t) and len(probs["digits_letters"]) < 10:
                probs["digits_letters"].append([t, fr])
            if t.count("-") >= 3 and len(probs["hyphen_chain"]) < 10:
                probs["hyphen_chain"].append([t, fr])
            if re.fullmatch(r"\d+[.,]\d+([.,]\d+)*", t) and len(probs["decimal_like"]) < 10:
                probs["decimal_like"].append([t, fr])
    res["problem_tokens"] = probs
    print(json.dumps(probs, ensure_ascii=False)[:1500])

    with open("data/results.json", "w", encoding="utf-8") as f:
        json.dump(res, f, ensure_ascii=False, indent=2)
    print("готово: data/results.json")


if __name__ == "__main__":
    main()

"""ЛР5. График «ранг — частота» в логарифмической шкале + законы Ципфа и Мандельброта.

Запуск:  python zipf/zipf_plot.py <freq.tsv> <out.png> [out.json]
freq.tsv — выход termfreq: rank, freq, df, term.

Закон Ципфа:        f(r) = C / r                (C = f(1) и C, подобранная МНК при наклоне -1)
Закон Мандельброта: f(r) = P / (r + rho)^B      (rho — перебором, P и B — МНК в лог-шкале)
"""
import json
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def load(path):
    freqs, terms = [], []
    with open(path, encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 4:
                continue
            freqs.append(int(parts[1]))
            terms.append(parts[3])
    return np.array(freqs, dtype=float), terms


def log_points(n, k=400):
    """Равномерно распределённые в лог-шкале ранги — чтобы МНК не «тонул» в хвосте."""
    idx = np.unique(np.logspace(0, np.log10(n), k).astype(int)) - 1
    return idx


def fit_zipf(r, f):
    # log f = log C - log r  ->  log C = mean(log f + log r)
    return float(np.exp(np.mean(np.log(f) + np.log(r))))


def fit_mandelbrot(r, f):
    best = None
    lf = np.log(f)
    for rho in np.concatenate([np.linspace(0, 10, 101), np.linspace(10.5, 200, 380)]):
        x = np.log(r + rho)
        A = np.vstack([np.ones_like(x), -x]).T
        (logP, B), *_ = np.linalg.lstsq(A, lf, rcond=None)
        err = float(np.mean((A @ np.array([logP, B]) - lf) ** 2))
        if best is None or err < best[0]:
            best = (err, float(np.exp(logP)), float(B), float(rho))
    return best


def main():
    src, out_png = sys.argv[1], sys.argv[2]
    out_json = sys.argv[3] if len(sys.argv) > 3 else None
    f, terms = load(src)
    n = len(f)
    r = np.arange(1, n + 1, dtype=float)
    idx = log_points(n)

    c_first = float(f[0])
    c_fit = fit_zipf(r[idx], f[idx])
    err_m, P, B, rho = fit_mandelbrot(r[idx], f[idx])

    def mse(pred):
        return float(np.mean((np.log(pred[idx]) - np.log(f[idx])) ** 2))

    res = {
        "terms": n, "tokens": int(f.sum()),
        "zipf_C_first": c_first, "zipf_C_fit": c_fit,
        "zipf_mse_log_first": mse(c_first / r), "zipf_mse_log_fit": mse(c_fit / r),
        "mandelbrot_P": P, "mandelbrot_B": B, "mandelbrot_rho": rho,
        "mandelbrot_mse_log": err_m,
        "top20": [[terms[i], int(f[i])] for i in range(min(20, n))],
        "hapax_share": float(np.mean(f == 1)),
    }

    fig, ax = plt.subplots(figsize=(9, 6), dpi=130)
    ax.loglog(r, f, ".", ms=2, color="#2b6cb0", label="корпус (ранг — частота)", rasterized=True)
    ax.loglog(r, c_first / r, "-", lw=1.4, color="#e53e3e", label=f"Ципф, C = f(1) = {c_first:,.0f}".replace(",", " "))
    ax.loglog(r, c_fit / r, "--", lw=1.4, color="#dd6b20", label=f"Ципф, C (МНК) = {c_fit:,.0f}".replace(",", " "))
    ax.loglog(r, P / (r + rho) ** B, "-", lw=1.4, color="#2f855a",
              label=f"Мандельброт: P = {P:.3g}, B = {B:.3f}, ρ = {rho:.1f}")
    ax.set_xlabel("ранг термина r")
    ax.set_ylabel("частота f(r)")
    ax.set_title("Распределение терминов корпуса «История» по частотам")
    ax.grid(True, which="major", alpha=0.3)
    ax.set_ylim(0.5, f[0] * 3)
    ax.legend()
    fig.tight_layout()
    fig.savefig(out_png)

    if out_json:
        with open(out_json, "w", encoding="utf-8") as fo:
            json.dump(res, fo, ensure_ascii=False, indent=2)
    print(json.dumps({k: v for k, v in res.items() if k != "top20"}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Plot the error per note of A and B (test 1) for the report.

Usage: plot_errors.py measurements/2026-12-18_final_1_tones.log report/errors.pdf

Error of a tone = |median over all its windows| in cents, as in 04_RESULTS.md. A window
belongs to a tone if YIN's confidence is >= 0.7 (as in analyze_benchmark.py).
"""
import math
import re
import statistics as st
import sys

import matplotlib
matplotlib.use("pdf")
import matplotlib.pyplot as plt

CSV = re.compile(r"CSV,(\d+)," + ",".join([r"([-\d.]+)"] * 10))
NOTES = {"E3": 50, "G3": 53, "C4": 58, "F4": 63, "B4": 69, "G5": 77, "C6": 82}  # Written: concert MIDI.
FREQ = {n: 442.0 * 2 ** ((m - 69) / 12) for n, m in NOTES.items()}


def cents(f, ref):
    return 1200 * math.log2(f / ref) if f > 0 else float("nan")


rows = [[float(x) for x in m.groups()] for m in map(CSV.search, open(sys.argv[1], errors="replace")) if m]
tones, cur = [], []
for r in rows + [[0.0] * 11]:
    if r[9] >= 0.7:
        cur.append(r)
    else:
        if len(cur) >= 8:
            tones.append(cur)
        cur = []
assert len(tones) == len(NOTES)

err = {"loudest bin": [], "A": [], "B": []}
for tone, f in zip(tones, FREQ.values()):
    for name, col in (("loudest bin", 2), ("A", 5), ("B", 8)):
        err[name].append(abs(st.median(cents(r[col], f) for r in tone)))
for name, e in err.items():
    print(f"{name:12s} mean {st.mean(e):.2f} max {max(e):.2f} ct ", [round(x, 2) for x in e])

plt.rcParams.update({"font.family": "cmr10", "font.size": 8, "axes.formatter.use_mathtext": True,
                     "pdf.fonttype": 42})
fig, ax = plt.subplots(figsize=(3.3, 1.65))
x = range(len(NOTES))
ax.bar([i - 0.17 for i in x], err["A"], 0.3, color="#257de0", label="A: FFT + HPS")
ax.bar([i + 0.17 for i in x], err["B"], 0.3, color="#f47230", label="B: YIN")
ax.set_xticks(list(x), [f"{n}\n{f:.1f}" for n, f in FREQ.items()])
ax.set_xlabel("Written note and sounding frequency in Hz", color="#555555")
ax.set_ylabel("Error in ct", color="#555555")
ax.set_ylim(0, 1)
ax.set_yticks([0, 0.25, 0.5, 0.75, 1.0])
ax.yaxis.grid(True, color="#e7e7e7", linewidth=0.6)
ax.set_axisbelow(True)
ax.tick_params(length=0, colors="#333333")
for side in ("top", "right", "left"):
    ax.spines[side].set_visible(False)
ax.spines["bottom"].set_color("#999999")
ax.legend(frameon=False, loc="upper right", handlelength=0.9, handleheight=0.9)
fig.tight_layout(pad=0.2)
fig.savefig(sys.argv[2])

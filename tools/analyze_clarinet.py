#!/usr/bin/env python3
"""Analyse a clarinet run in TUNER_BENCHMARK mode (CSV lines from task_audio.c).

Usage: analyze_clarinet.py LOG [SETTLE_FRAMES]

Notes are runs of voiced frames (YIN 1-d' >= 0.7, >= 8 frames). The first SETTLE_FRAMES
of each note (default 16 = 2 s, the player settles the pitch) and the last frame are
dropped. Each note is named after the equal-tempered note (A4 = 442 Hz) closest to B's
median. Per algorithm: median frequency, deviation from that note, frame-to-frame
spread, and frames that show a different note (octave / twelfth / other). Also: how
many frames the normal-mode voicing thresholds would reject.
"""
import math
import re
import statistics as st
import sys

A4 = 442.0
VOICED_CONF = 0.7
MIN_FRAMES = 8
CONF_MIN_A = 60.0  # Normal-mode voicing threshold of A (task_audio.c).
CONF_MIN_B = 0.8   # Normal-mode voicing threshold of B.
NAMES = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]

CSV = re.compile(r"CSV,(\d+)," + ",".join([r"([-\d.]+)"] * 10))
FIELDS = ["hop", "level", "n_f0", "n_conf", "n_cyc", "a_f0", "a_conf", "a_cyc", "b_f0", "b_conf", "b_cyc"]
ALGOS = (("naive", "n_f0"), ("A", "a_f0"), ("B", "b_f0"))


def cents(f, ref):
    return 1200.0 * math.log2(f / ref) if f > 0 else float("nan")


def name(midi):
    return f"{NAMES[midi % 12]}{midi // 12 - 1}"


def classify(ct):
    """Wrong-note class of a frame `ct` cents away from the played note."""
    if abs(ct) <= 50:
        return None
    for label, target in (("oct-", -1200), ("oct+", 1200), ("12th", 1902), ("oct2+", 2400)):
        if abs(ct - target) <= 60:
            return label
    return "other"


def main():
    settle = int(sys.argv[2]) if len(sys.argv) > 2 else 16
    rows = []
    for line in open(sys.argv[1], errors="ignore"):
        m = CSV.search(line)
        if m:
            rows.append(dict(zip(FIELDS, (float(x) for x in m.groups()))))

    segs, cur = [], []
    for r in rows + [None]:
        if r is not None and r["b_conf"] >= VOICED_CONF:
            cur.append(r)
            continue
        if len(cur) >= MIN_FRAMES:
            segs.append(cur)
        cur = []

    print(f"{len(rows)} frames, {len(segs)} notes, first {settle} frames of each note dropped\n")
    print(f"{'written':>7} {'concert':>7} {'f_nom':>8} {'n':>3} | {'alg':>5} {'f_med':>8} {'ct':>6} {'spread':>6} {'wrong':>6} {'classes':<16} | {'A-B ct':>6} | {'rej A':>5} {'rej B':>5}")
    totals = {a: [0, 0] for a, _ in ALGOS}
    for s in segs:
        core = s[settle:-1]
        if len(core) < 4:
            continue
        b_med = st.median(r["b_f0"] for r in core)
        midi = round(69 + 12 * math.log2(b_med / A4))
        f_nom = A4 * 2 ** ((midi - 69) / 12)
        ab = st.median(cents(r["a_f0"], r["b_f0"]) for r in core)
        rej_a = sum(1 for r in core if r["a_conf"] < CONF_MIN_A)
        rej_b = sum(1 for r in core if r["b_conf"] < CONF_MIN_B)
        for i, (alg, key) in enumerate(ALGOS):
            errs = [cents(r[key], f_nom) for r in core]
            classes = [c for c in (classify(e) for e in errs) if c]
            good = [e for e in errs if abs(e) <= 50]
            spread = st.pstdev(good) if len(good) > 1 else float("nan")
            summary = ",".join(f"{c}:{classes.count(c)}" for c in sorted(set(classes)))
            totals[alg][0] += len(classes)
            totals[alg][1] += len(core)
            head = f"{name(midi + 2):>7} {name(midi):>7} {f_nom:8.2f} {len(core):3d}" if i == 0 else " " * 29
            tail = f" | {ab:+6.2f} | {rej_a:5d} {rej_b:5d}" if i == 0 else ""
            med = st.median(r[key] for r in core)
            print(f"{head} | {alg:>5} {med:8.2f} {st.median(good) if good else float('nan'):+6.1f} {spread:6.2f} {len(classes):6d} {summary:<16}{tail}")
        print()

    print("Wrong-note frames in total:", ", ".join(f"{a} {w}/{n} ({100 * w / n:.1f} %)" for a, (w, n) in totals.items()))


if __name__ == "__main__":
    main()

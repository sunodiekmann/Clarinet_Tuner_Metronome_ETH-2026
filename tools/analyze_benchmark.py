#!/usr/bin/env python3
"""Analyse a TUNER_BENCHMARK serial log (CSV lines from task_audio.c).

Usage: analyze_benchmark.py LOG [F1 F2 ...]

Segments the run into notes (consecutive frames with YIN confidence >= VOICED_CONF),
prints per-note medians and errors for naive / A / B, and (if expected frequencies
are given, in playing order) the error table in cents. Also prints how well each
candidate voicing measure separates note frames from background frames.
"""
import math
import re
import statistics as st
import sys

VOICED_CONF = 0.7  # YIN confidence (1 - d') for a voiced frame.
MIN_FRAMES = 8     # Shorter segments are ignored (onsets, speech, clicks).
WRONG_CT = 50.0    # A frame further away than this is a wrong note.

CSV = re.compile(r"CSV,(\d+)," + ",".join([r"([-\d.]+)"] * 10))
FIELDS = ["hop", "level", "n_f0", "n_conf", "n_cyc", "a_f0", "a_conf", "a_cyc", "b_f0", "b_conf", "b_cyc"]


def cents(f, ref):
    return 1200.0 * math.log2(f / ref) if f > 0 else float("nan")


def main():
    rows = []
    for line in open(sys.argv[1], errors="ignore"):
        m = CSV.search(line)
        if m:
            rows.append(dict(zip(FIELDS, (float(x) for x in m.groups()))))
    expected = [float(x) for x in sys.argv[2:]]

    # Segments of voiced frames:
    segs, cur = [], []
    for r in rows:
        if r["b_conf"] >= VOICED_CONF:
            cur.append(r)
        else:
            if len(cur) >= MIN_FRAMES:
                segs.append(cur)
            cur = []
    if len(cur) >= MIN_FRAMES:
        segs.append(cur)

    voiced_hops = {r["hop"] for s in segs for r in s}
    print(f"{len(rows)} frames, {len(segs)} notes\n")

    hdr = f"{'f_ref':>8} {'n':>3} {'level':>7} | {'naive':>8} {'ct':>7} {'wrong':>5} | {'A':>8} {'ct':>6} {'wrong':>5} | {'B':>8} {'ct':>6} {'wrong':>5}"
    print(hdr)
    for i, s in enumerate(segs):
        core = s[1:-1]  # Drop the onset and release frames.
        ref = expected[i] if i < len(expected) else st.median(r["b_f0"] for r in core)
        out = f"{ref:8.2f} {len(core):3d} {st.median(r['level'] for r in core):7.0f}"
        for key in ("n_f0", "a_f0", "b_f0"):
            errs = [cents(r[key], ref) for r in core]
            wrong = sum(1 for e in errs if not abs(e) <= WRONG_CT)
            good = [e for e in errs if abs(e) <= WRONG_CT]
            med = st.median(r[key] for r in core)
            mean_ct = st.mean(good) if good else float("nan")
            out += f" | {med:8.2f} {mean_ct:+7.2f} {wrong:5d}"
        print(out)

    # Voicing measures: note frames vs. background frames (away from any note).
    near = {h + d for h in voiced_hops for d in range(-3, 4)}
    note = [r for r in rows if r["hop"] in voiced_hops]
    back = [r for r in rows if r["hop"] not in near]
    print(f"\nVoicing separation ({len(note)} note frames, {len(back)} background frames): min/median/max")
    for key, name in (("level", "level"), ("n_conf", "naive peak/mean"), ("a_conf", "A peak/mean"), ("b_conf", "B 1-d'")):
        if note and back:
            nv = sorted(r[key] for r in note)
            bv = sorted(r[key] for r in back)
            print(f"  {name:18s} note {nv[0]:9.3f} {st.median(nv):9.3f} {nv[-1]:9.3f} | background {bv[0]:9.3f} {st.median(bv):9.3f} {bv[-1]:9.3f}")


if __name__ == "__main__":
    main()

import re, sys
f = 32768*122*20/8000          # TIM4 tick rate
TICK = 1.000575e-3            # real length of one RTOS tick (HAL assumes 80 MHz)
runs, cur = [], None
for line in open(sys.argv[1]):
    m = re.match(r'\s*([\d.]+) \[(\d+)\].*\[METRO\] (.*)', line)
    if not m: continue
    wall, tick, msg = float(m[1]), int(m[2]), m[3]
    if msg.startswith('start'):
        cur = dict(w0=wall, t0=tick, bpm=int(re.search(r'\((\d+)', msg)[1]), ch=[])
    elif cur and re.match(r'\d+ BPM$', msg):
        cur['ch'].append(((tick-cur['t0'])*TICK, int(msg.split()[0])))
    elif cur and msg.startswith('stop'):
        n, el = re.search(r'after (\d+) beats, ([\d.]+) s', msg).groups()
        cur.update(w1=wall, t1=tick, n=int(n), el=float(el)); runs.append(cur); cur = None
for r in runs:
    # simulate: beat k starts at t; its length is ARR+1 read at that update
    arr = lambda b: round(60*f/b)
    t, beats, bpm, ch = 0.0, 0, r['bpm'], list(r['ch'])
    stop = (r['t1']-r['t0'])*TICK
    while t <= stop:
        while ch and ch[0][0] <= t: bpm = ch.pop(0)[1]
        beats += 1; t += arr(bpm)/f
    print(f"start {r['bpm']:3d} BPM, {len(r['ch']):2d} changes: wall {r['w1']-r['w0']:8.3f} s, timer {r['el']:8.3f} s, "
          f"diff {1000*(r['w1']-r['w0']-r['el']):+5.0f} ms | beats board {r['n']:3d}, simulated {beats:3d}")

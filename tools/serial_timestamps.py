import sys, time
t0 = time.monotonic()
with open('/dev/ttyACM0', 'rb', buffering=0) as f, open(sys.argv[1], 'w') as out:
    buf = b''
    end = t0 + float(sys.argv[2])
    while time.monotonic() < end:
        c = f.read(1)
        if not c: continue
        buf += c
        if c == b'\n':
            out.write('%9.3f %s\n' % (time.monotonic() - t0, buf.decode(errors='replace').rstrip()))
            out.flush(); buf = b''

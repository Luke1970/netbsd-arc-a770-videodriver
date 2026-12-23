#!/usr/bin/env python3
"""vsync-trace.py <file.xtrace.gz> - where do frames get lost? Reads the trace of the X
driver (Option "Trace", work/xorg/arc_drv_netbsd.c) made during many runs of vsync.c.
Per run: pictures of the monitor, frames that reached the screen's shadow (large changes),
frames sent to the monitor, and frames overwritten in the shadow before they were sent.
  frames ~ pictures, sent less, overwritten > 0: lost in our driver
  frames less than pictures: lost before it (Present, compositor, program)"""
import gzip, sys
BIG = 1000 * 1000          # pixels; the test's window has 1920x1080

ev = []
with gzip.open(sys.argv[1], "rt") as f:
    for l in f:
        us, what, x, y = l.split()
        ev.append((int(us), what, int(x), int(y)))
runs, cur, last = [], [], None
for e in ev:                # a run: large changes without a pause of a second
    if e[1] == "D" and e[2] >= BIG:
        if last is not None and e[0] - last > 1000000:
            runs.append(cur); cur = []
        last = e[0]
    cur.append(e)
runs.append(cur)
print(" run     s pictures frames  sent overwritten (just after a wake-up) EBUSY EAGAIN due>=2")
n = 0
for r in runs:
    big = [e[0] for e in r if e[1] == "D" and e[2] >= BIG]
    if len(big) < 100:
        continue
    n += 1
    r = [e for e in r if big[0] <= e[0] <= big[-1]]
    ticks = [e[3] for e in r if e[1] == "E"]
    waiting, over, after, sent, wake = False, 0, 0, 0, 0
    for us, what, x, y in r:
        if what == "E":
            wake = waiting
        elif what == "D" and x >= BIG:
            over += waiting
            after += waiting and wake
            waiting, wake = True, False
        elif what == "F" and y == 0:
            sent += waiting
            waiting = False
    err = [e[3] for e in r if e[1] == "F" and e[3]]
    print("%4d %5.1f %8d %6d %5d %11d %23d %5d %6d %6d" % (n, (big[-1] - big[0]) / 1e6,
          ticks[-1] - ticks[0] if ticks else 0, len(big), sent, over, after,
          err.count(16), err.count(35), sum(e[1] == "E" and e[2] > 1 for e in r)))

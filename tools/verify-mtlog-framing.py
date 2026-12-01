# -*- coding: utf-8 -*-
"""Two different trailer rules live in this capture.  Prove both."""
import io
import re
import sys

LOG = sys.argv[1] if len(sys.argv) > 1 else '/tmp/mtlog-k93.txt'
lines = io.open(LOG, encoding='utf-8', errors='replace').read().splitlines()

hbpp_ok = hbpp_bad = rep_ok = rep_bad = 0
hbpp_cmds = set()
rep_cmds = set()

for line in lines:
    m = re.search(r'SPI TX (\d+): ([0-9a-f ]+?) RX', line)
    if not m:
        continue
    b = [int(x, 16) for x in m.group(2).split()]
    if len(b) < 4:
        continue
    cmd = b[0]

    if cmd in (0x1A, 0x1C, 0x1D, 0x1E, 0x1F):
        if len(b) < 8:        # 1a a1 ATN_ACKs carry no trailer
            continue
        want = sum(b[2:-2]) & 0xFFFF
        got = (b[-2] << 8) | b[-1]          # big-endian, payload only
        if want == got:
            hbpp_ok += 1
            hbpp_cmds.add('%02x %02x' % (b[0], b[1]))
        else:
            hbpp_bad += 1
            print('HBPP bad: %s  want %04x got %04x' %
                  (' '.join('%02x' % x for x in b[:6]), want, got))

    elif 0xE0 <= cmd <= 0xEF:
        want = sum(b[:-2]) & 0xFFFF
        got = b[-2] | (b[-1] << 8)          # little-endian, ALL bytes
        if want == got:
            rep_ok += 1
            rep_cmds.add('%02x' % cmd)
        else:
            rep_bad += 1
            if rep_bad < 6:
                print('report bad: %s  want %04x got %04x' %
                      (' '.join('%02x' % x for x in b[:6]), want, got))

print('HBPP   (0x1a/1c/1d/1e/1f): %d ok, %d bad   cmds seen: %s'
      % (hbpp_ok, hbpp_bad, sorted(hbpp_cmds)))
print('report (0xe_)            : %d ok, %d bad   cmds seen: %s'
      % (rep_ok, rep_bad, sorted(rep_cmds)))
sys.exit(1 if (hbpp_bad or rep_bad) else 0)

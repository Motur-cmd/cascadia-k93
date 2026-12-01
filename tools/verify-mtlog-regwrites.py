# -*- coding: utf-8 -*-
"""Check the decode of the Z2 register-write / mem-read wire format against
every such transaction in the capture.  Assert, do not eyeball."""
import io
import re
import sys

LOG = sys.argv[1] if len(sys.argv) > 1 else '/tmp/mtlog-k93.txt'
lines = io.open(LOG, encoding='utf-8', errors='replace').read().splitlines()


def tx_of(line):
    m = re.search(r'SPI TX (\d+): ([0-9a-f ]+?) RX', line)
    if not m:
        return None
    return [int(b, 16) for b in m.group(2).split()]


def w32(b, i):
    """The capture's 32-bit encoding: low half first, each half big-endian."""
    return (b[i + 2] << 24) | (b[i + 3] << 16) | (b[i] << 8) | b[i + 1]


def csum(b):
    """Sum of every byte after the 2-byte command header, as a 16-bit BE."""
    return sum(b[2:-2]) & 0xFFFF


ok = fail = 0

# --- register writes: 1e 33 [addr][mask][value][csum] ---------------------
want = []
for n, line in enumerate(lines):
    m = re.search(r'writing register value: value=0x([0-9A-F]+) '
                  r'mask=0x([0-9A-F]+) address=0x([0-9A-F]+)', line)
    if m:
        want.append((int(m.group(1), 16), int(m.group(2), 16),
                     int(m.group(3), 16), n))

for value, mask, addr, n in want:
    b = None
    for line in lines[n + 1:n + 4]:
        b = tx_of(line)
        if b and b[0] == 0x1E and b[1] == 0x33:
            break
        b = None
    if not b:
        print("MISS  no 1e 33 after line %d" % n); fail += 1; continue
    got = (w32(b, 2), w32(b, 6), w32(b, 10))
    sum_ok = ((b[-2] << 8) | b[-1]) == csum(b)
    if got == (addr, mask, value) and sum_ok:
        ok += 1
    else:
        fail += 1
        print("MISMATCH line %d: decoded addr/mask/val %s vs logged %s, "
              "csum %s" % (n, [hex(x) for x in got],
                           [hex(addr), hex(mask), hex(value)], sum_ok))

# --- memory reads: 1c 73 [addr][csum] -------------------------------------
for n, line in enumerate(lines):
    m = re.search(r'reading register value: address=0x([0-9A-F]+)', line)
    if not m:
        continue
    addr = int(m.group(1), 16)
    b = None
    for line2 in lines[n + 1:n + 4]:
        b = tx_of(line2)
        if b and b[0] == 0x1C and b[1] == 0x73:
            break
        b = None
    if not b:
        print("MISS  no 1c 73 after line %d" % n); fail += 1; continue
    if w32(b, 2) == addr and ((b[-2] << 8) | b[-1]) == csum(b):
        ok += 1
    else:
        fail += 1
        print("MISMATCH memread line %d: %s vs %s" % (n, hex(w32(b, 2)), hex(addr)))

# --- the version readback, same 32-bit encoding, on the RX side -----------
for n, line in enumerate(lines):
    m = re.search(r'Detected Z2 Version: 0x([0-9A-F]+)', line)
    if not m:
        continue
    ver = int(m.group(1), 16)
    m2 = re.search(r'RX \d+: ([0-9a-f ]+)', lines[n - 1])
    if not m2:
        continue
    rx = [int(x, 16) for x in m2.group(1).split()]
    got = w32(rx, 2)
    if got == ver:
        ok += 1
        print("version readback decodes: 0x%08X from RX %s" %
              (got, " ".join("%02x" % x for x in rx)))
    else:
        fail += 1
        print("MISMATCH version: 0x%08X vs 0x%08X" % (got, ver))

print("\n%d transactions decoded correctly, %d failures" % (ok, fail))
sys.exit(1 if fail else 0)

# -*- coding: utf-8 -*-
"""Does d9's payload bound the coordinates that appear in real frames?

d9 short-read payload is `99 39 00 00 cc 4c 00 00` -> two LE32s, 14745 and
19660.  19660/14745 = 1.3334, which is 4:3, the iPad 2 panel.  If those are
the surface extents, then every finger's two coordinate fields in every
captured frame must fall inside them -- and in that order.
"""
import io
import re
import sys

LOG = sys.argv[1] if len(sys.argv) > 1 else '/tmp/mtlog-k93.txt'
text = io.open(LOG, encoding='utf-8', errors='replace').read()

A, B = 14745, 19660
print("d9 extents: %d x %d  ratio %.4f" % (B, A, float(B) / A))

# Finger records sit at a fixed stride near the end of each frame payload.
# Rather than assume the struct, scan every aligned LE16 pair in the frame
# bodies and ask how the candidate pairs distribute.
frames = []
for m in re.finditer(r'RX (\d+): ((?:[0-9a-f]{2} )+[0-9a-f]{2})', text):
    b = [int(x, 16) for x in m.group(2).split()]
    if len(b) >= 56 and b[0] == 0xEA:
        frames.append(b)

print("frames with payload: %d" % len(frames))

# The two fields observed by hand sit 30 bytes into the payload for finger 0,
# then every 30 bytes.  Check that window across all frames.
inside = outside = 0
examples = []
for b in frames:
    body = b[4:]
    for off in range(30, len(body) - 4, 30):
        y = body[off] | (body[off + 1] << 8)
        x = body[off + 2] | (body[off + 3] << 8)
        if y == 0 and x == 0:
            continue
        if 0 < y <= A and 0 < x <= B:
            inside += 1
            if len(examples) < 6:
                examples.append((y, x))
        else:
            outside += 1

print("candidate (y,x) pairs inside d9 extents: %d   outside: %d" %
      (inside, outside))
for y, x in examples:
    print("   y=%-6d (<= %d)   x=%-6d (<= %d)" % (y, A, x, B))

if inside and outside == 0:
    print("\nCONSISTENT: every pair falls inside, in (y, x) order.")
else:
    print("\nNOT conclusive -- do not bake this in.")

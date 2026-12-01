#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""compare-z2-trace.py -- find the first place our SPI stream stops matching
Apple's.

    ./compare-z2-trace.py logs/ios-mtlog-k93.txt /tmp/z2boot.log

Two hypotheses have now been tested on hardware and killed (the 0xee post-boot
command, and releasing enable_download after EXECUTE).  Both came from reading
the capture and guessing.  This stops guessing: both logs are in the same
dialect and the same units, so line them up from EXECUTE forward and report
the first transfer where what WE send differs from what APPLE sends.

It compares TX, not RX.  RX is the part's reaction and will diverge the moment
anything else does; TX is the thing we control and the thing a fix changes.

Runs under python 2.7 or 3.x -- the tablet and the Mac both matter here.
"""
from __future__ import print_function

import re
import sys

XFER = re.compile(r'SPI TX (\d+): ([0-9a-fA-F ]+?) RX (\d+): ([0-9a-fA-F ]+)')
# EXECUTE is the alignment point: the last transfer both sides agree on, and
# the first one whose bytes we already know match exactly.
EXECUTE_HEAD = (0x1d, 0x53)


def parse(path):
    """-> [(tx_bytes, rx_bytes, raw_line, lineno)]"""
    out = []
    with open(path) as fh:
        for n, line in enumerate(fh, 1):
            m = XFER.search(line)
            if not m:
                continue
            tx = [int(b, 16) for b in m.group(2).split()]
            rx = [int(b, 16) for b in m.group(4).split()]
            out.append((tx, rx, line.rstrip(), n))
    return out


def find_execute(xfers, label):
    for i, (tx, _rx, _l, _n) in enumerate(xfers):
        if len(tx) >= 2 and (tx[0], tx[1]) == EXECUTE_HEAD:
            return i
    sys.exit("%s: no EXECUTE (1d 53) transfer found -- "
             "was the trace captured from the right point?" % label)


def hexs(b, limit=24):
    s = " ".join("%02x" % x for x in b[:limit])
    return s + (" ..." if len(b) > limit else "")



# HBPP DATA packets -- the bulk sends.  mtlog NEVER hex-dumps these: the
# calibration packets and the 49916-byte firmware are logged as TEXT records
# ("constructing HBPP DATA packet with 1008 bytes payload"), never as SPI byte
# records.  Verified: the k93 capture contains zero TX beginning 18 e1, while
# ours contains three.  So these have no counterpart to compare against and
# must be skipped, or any walk stops dead at the first one.
#
# Matching on the opcode rather than on a length threshold: the 16-byte
# calibration payload goes out as a 32-byte packet, well under the longest
# transfer the reference does dump (91), so a length rule misses it.
HBPP_DATA = (0x18, 0xE1)


def is_bulk(tx):
    return len(tx) >= 2 and (tx[0], tx[1]) == HBPP_DATA


def back_compare(apple, ours, ai, oi):
    """Walk BACKWARD from EXECUTE.

    The forward pass aligns on EXECUTE and can only ever see what happens
    after it, so an ordering difference in the HBPP phase -- which is most of
    the bring-up -- is invisible to it.  Walk back instead and report the
    first transfer that differs going the other way.
    """
    print()
    print("=== backward from EXECUTE (the HBPP phase) ===")
    matched = 0
    bulk = 0
    a, o = ai - 1, oi - 1
    while a >= 0 and o >= 0:
        atx, otx = apple[a][0], ours[o][0]
        if atx == otx:
            matched += 1
            a -= 1
            o -= 1
            continue

        # Bulk sends the reference never dumped.  Not a divergence -- an
        # absence of evidence.  Counted and reported, never silently dropped.
        if is_bulk(otx):
            bulk += 1
            o -= 1
            continue
        print("FIRST DIVERGENCE going back, after %d matching transfers"
              " (%d HBPP DATA packets skipped -- the reference never"
              " dumps them)" % (matched, bulk))
        print()
        print("  apple  #%-4d line %-5d  len %-3d  %s"
              % (a, apple[a][3], len(atx), hexs(atx)))
        print("  ours   #%-4d line %-5d  len %-3d  %s"
              % (o, ours[o][3], len(otx), hexs(otx)))
        if len(atx) != len(otx):
            print("  -> different LENGTH (%d vs %d)" % (len(atx), len(otx)))
        print()
        print("  apple, walking further back:")
        for j in range(a, max(a - 4, -1), -1):
            print("    len %-6d %s" % (len(apple[j][0]), hexs(apple[j][0], 8)))
        print("  ours, walking further back:")
        for j in range(o, max(o - 4, -1), -1):
            print("    len %-6d %s" % (len(ours[j][0]), hexs(ours[j][0], 8)))
        return
    print("No divergence found going back either -- %d transfers matched,"
          " %d bulk skipped." % (matched, bulk))
    print("Compared %d of our %d transfers; the rest are bulk sends with no"
          " counterpart in the reference." % (matched + 1, len(ours)))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip())
    apple_path, ours_path = sys.argv[1], sys.argv[2]

    apple = parse(apple_path)
    ours = parse(ours_path)
    if not apple:
        sys.exit("no SPI transfers in %s" % apple_path)
    if not ours:
        sys.exit("no SPI transfers in %s -- run z2-boot with -v" % ours_path)

    ai = find_execute(apple, apple_path)
    oi = find_execute(ours, ours_path)

    print("Apple : %s, %d transfers, EXECUTE at #%d (line %d)"
          % (apple_path, len(apple), ai, apple[ai][3]))
    print("Ours  : %s, %d transfers, EXECUTE at #%d (line %d)"
          % (ours_path, len(ours), oi, ours[oi][3]))
    print()

    # Sanity: the EXECUTE transfers themselves must be identical, or the
    # alignment point is not what we think it is.
    if apple[ai][0] != ours[oi][0]:
        print("WARNING: the EXECUTE transfers differ, so everything below is")
        print("         aligned on a false landmark.")
        print("  apple: %s" % hexs(apple[ai][0]))
        print("  ours : %s" % hexs(ours[oi][0]))
        print()

    matched = 0
    skipped = 0
    a, o = ai + 1, oi + 1
    while a < len(apple) and o < len(ours):
        atx, otx = apple[a][0], ours[o][0]
        if atx == otx:
            matched += 1
            a += 1
            o += 1
            continue

        # Frame reads (eb) are interrupt-driven: Apple takes one whenever the
        # part raises ATTN, so they land wherever a touch happened to be.
        # They are not part of the deterministic bring-up sequence, and
        # treating them as a divergence stops the comparison at the first
        # stray one.  Skip Apple's when we are not doing one.
        if atx and atx[0] == 0xEB and (not otx or otx[0] != 0xEB):
            skipped += 1
            a += 1
            continue

        print("FIRST DIVERGENCE after %d matching transfers past EXECUTE"
              " (%d interrupt-driven frame reads skipped on Apple's side)"
              % (matched, skipped))
        print()
        print("  apple  #%-4d line %-5d  len %-3d  %s"
              % (a, apple[a][3], len(atx), hexs(atx)))
        print("  ours   #%-4d line %-5d  len %-3d  %s"
              % (o, ours[o][3], len(otx), hexs(otx)))
        print()
        if len(atx) != len(otx):
            print("  -> different LENGTH (%d vs %d)" % (len(atx), len(otx)))
        else:
            for k, (x, y) in enumerate(zip(atx, otx)):
                if x != y:
                    print("  -> first differing byte at offset %d: "
                          "apple %02x, ours %02x" % (k, x, y))
                    break
        print()
        print("  context, apple's next few commands:")
        for j in range(a, min(a + 4, len(apple))):
            print("    %s" % hexs(apple[j][0], 12))
        print("  context, ours:")
        for j in range(o, min(o + 4, len(ours))):
            print("    %s" % hexs(ours[j][0], 12))
        return 1

    print("No divergence found in %d compared transfers past EXECUTE"
          " (%d frame reads skipped)." % (matched, skipped))
    back_compare(apple, ours, ai, oi)
    if a >= len(apple):
        print("Apple's trace ran out first (%d of ours left)."
              % (len(ours) - o))
    else:
        print("Our trace ran out first (%d of Apple's left) -- we stop doing"
              " things Apple keeps doing." % (len(apple) - a))
        print("  apple's next:")
        for j in range(a, min(a + 6, len(apple))):
            print("    %s" % hexs(apple[j][0], 12))
    return 0


if __name__ == "__main__":
    sys.exit(main())

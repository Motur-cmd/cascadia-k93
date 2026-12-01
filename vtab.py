#!/usr/bin/env python3
"""Find C++ vtables in a prelinked kext and print requested slots.

A vtable here is a run of consecutive words that all point into __text.

  vtab.py <kext.macho> scan [minrun]
  vtab.py <kext.macho> slots <0xVTABLE> <off> [off ...]
"""
import struct
import sys


def sections(data):
    _m, _c, _s, _f, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    out = []
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == 1:
            _vm, _vs, _fo, _fs, _a, _b, nsects, _c2 = struct.unpack_from("<8I", data, off + 24)
            so = off + 56
            for _i in range(nsects):
                sn = data[so:so + 16].rstrip(bytes(1)).decode()
                sg = data[so + 16:so + 32].rstrip(bytes(1)).decode()
                sa, ss, sfo = struct.unpack_from("<3I", data, so + 32)
                out.append((sg, sn, sa, ss, sfo))
                so += 68
        off += cmdsize
    return out


data = open(sys.argv[1], "rb").read()
sects = sections(data)
text = [s for s in sects if s[1] == "__text"][0]
tlo, thi = text[2], text[2] + text[3]


def word(vaddr):
    for _sg, _sn, sa, ss, sfo in sects:
        if sfo and sa <= vaddr < sa + ss:
            return struct.unpack_from("<I", data, sfo + (vaddr - sa))[0]
    return None


mode = sys.argv[2]
if mode == "scan":
    minrun = int(sys.argv[3]) if len(sys.argv) > 3 else 12
    for sg, sn, sa, ss, sfo in sects:
        if not sfo or sn == "__text" or sn == "__cstring":
            continue
        run, start = 0, None
        for o in range(0, ss - 3, 4):
            w = struct.unpack_from("<I", data, sfo + o)[0]
            inside = tlo <= (w & ~1) < thi and w != 0
            if inside:
                if run == 0:
                    start = sa + o
                run += 1
            else:
                if run >= minrun:
                    print("vtable %08x  (%s,%s)  %d entries" % (start, sg, sn, run))
                run = 0
        if run >= minrun:
            print("vtable %08x  (%s,%s)  %d entries" % (start, sg, sn, run))
else:
    base = int(sys.argv[3], 0)
    for a in sys.argv[4:]:
        off = int(a, 0)
        print("+0x%-4x -> %08x" % (off, word(base + off)))

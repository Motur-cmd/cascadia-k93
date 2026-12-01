#!/usr/bin/env python3
"""Dump AppleD1946PMU's LDO table.

_setLDO indexes a 12-byte-per-entry table; the fields are recovered from the
loads it performs:
  +0 u16 min voltage   +2 u8 step   +3 u8 nsteps
  +4 u8 (voltage field shift/width)  +5 u8 enable-bit mask (register 0x7c)
  +6 u16 voltage register
"""
import struct
import sys



def parse(data):
    """Sections of a 32-bit ARM Mach-O: [(seg, sect, vmaddr, size, fileoff)]."""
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
sects = parse(data)
table = int(sys.argv[2], 0)
count = int(sys.argv[3], 0)

for sg, sn, sa, ss, sfo in sects:
    if sfo and sa <= table < sa + ss:
        off = sfo + (table - sa)
        print("table in (%s,%s)" % (sg, sn))
        print("idx  ldo#  minmV  step  nsteps  f4    enmask(0x7c)  vreg")
        for i in range(count):
            e = data[off + i * 12:off + i * 12 + 12]
            mn, step, nst, f4, enm, vreg = struct.unpack_from("<HBBBBH", e, 0)
            print("%3d  ldo%-3d %5d  %4d  %6d  0x%02x  0x%02x          0x%04x   %s"
                  % (i, i + 1, mn, step, nst, f4, enm, vreg, e.hex()))
        break
else:
    print("table address not in any section")

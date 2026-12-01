#!/usr/bin/env python3
"""Dump sections of a 32-bit ARM Mach-O kext, list __cstring, and find
literal-pool references to a given string address.

  machsec.py <kext.macho> sections
  machsec.py <kext.macho> strings [substr ...]
  machsec.py <kext.macho> xref <0xADDR> [0xADDR ...]
  machsec.py <kext.macho> raw <segname> <sectname> <out.bin>
"""
import struct
import sys

MH_MAGIC = 0xFEEDFACE
LC_SEGMENT = 0x1


def parse(data):
    magic, _cpu, _sub, _ft, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    if magic != MH_MAGIC:
        raise SystemExit("not a 32-bit LE Mach-O: 0x%08x" % magic)
    segs, sects = [], []
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            name = data[off + 8:off + 24].rstrip(b"\0").decode("ascii", "replace")
            vm, vs, fo, fs, _mx, _ini, nsects, _f = struct.unpack_from("<8I", data, off + 24)
            segs.append((name, vm, vs, fo, fs, nsects))
            so = off + 56
            for _i in range(nsects):
                sn = data[so:so + 16].rstrip(b"\0").decode("ascii", "replace")
                sg = data[so + 16:so + 32].rstrip(b"\0").decode("ascii", "replace")
                sa, ss, sfo = struct.unpack_from("<3I", data, so + 32)
                sects.append((sg, sn, sa, ss, sfo))
                so += 68
        off += cmdsize
    return segs, sects


def find(sects, seg, name):
    for sg, sn, sa, ss, sfo in sects:
        if sg == seg and sn == name:
            return sa, ss, sfo
    return None


def cstrings(data, sects):
    out = []
    hit = find(sects, "__TEXT", "__cstring")
    if not hit:
        return out
    sa, ss, sfo = hit
    blob = data[sfo:sfo + ss]
    pos = 0
    for part in blob.split(b"\0"):
        if part:
            out.append((sa + pos, part.decode("utf-8", "replace")))
        pos += len(part) + 1
    return out


def main():
    data = open(sys.argv[1], "rb").read()
    segs, sects = parse(data)
    mode = sys.argv[2]

    if mode == "sections":
        for name, vm, vs, fo, fs, n in segs:
            print("SEG %-16s vm=%08x vs=%-8x fo=%-8x fs=%-8x nsects=%d" % (name, vm, vs, fo, fs, n))
        for sg, sn, sa, ss, sfo in sects:
            print("    %-16s %-16s addr=%08x size=%-8x off=%08x" % (sg, sn, sa, ss, sfo))

    elif mode == "strings":
        pats = sys.argv[3:]
        for addr, s in cstrings(data, sects):
            if not pats or any(p.lower() in s.lower() for p in pats):
                print("%08x  %s" % (addr, s))

    elif mode == "xref":
        targets = {int(a, 0) for a in sys.argv[3:]}
        for sg, sn, sa, ss, sfo in sects:
            if ss == 0 or sn in ("__cstring",):
                continue
            blob = data[sfo:sfo + ss]
            for off in range(0, len(blob) - 3, 4):
                w = struct.unpack_from("<I", blob, off)[0]
                if w in targets:
                    print("%08x  (%s,%s +%06x)  -> %08x" % (sa + off, sg, sn, off, w))

    elif mode == "raw":
        hit = find(sects, sys.argv[3], sys.argv[4])
        if not hit:
            raise SystemExit("no such section")
        sa, ss, sfo = hit
        open(sys.argv[5], "wb").write(data[sfo:sfo + ss])
        print("addr=%08x size=%x -> %s" % (sa, ss, sys.argv[5]))

    else:
        raise SystemExit(__doc__)


main()

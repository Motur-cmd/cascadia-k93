#!/usr/bin/env python3
"""Recover symbols for a prelinked kext out of the kernelcache's symbol table.

A carved kext has no symbols of its own: prelinking moves every kext's symbols
into the kernelcache's single __LINKEDIT. Without them a kext is 12 KB of
anonymous Thumb; with them it is a list of named C++ methods, which is the
difference between hours and days of reversing.

  kcsyms.py <kernelcache.macho> [addr_lo addr_hi]   symbols in a range
  kcsyms.py <kernelcache.macho> --grep AppleA5IOP   symbols matching a name

Thumb symbols have bit 0 set in n_value; it is stripped here and reported.
"""
import struct
import sys

LC_SYMTAB = 0x2
MH_MAGIC = 0xFEEDFACE
N_TYPE = 0x0E
N_SECT = 0x0E


def symtab(data):
    magic, _cpu, _sub, _ft, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    if magic != MH_MAGIC:
        raise SystemExit("not a 32-bit LE Mach-O")
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SYMTAB:
            symoff, nsyms, stroff, strsize = struct.unpack_from("<4I", data, off + 8)
            return symoff, nsyms, stroff, strsize
        off += cmdsize
    raise SystemExit("no LC_SYMTAB")


def symbols(data):
    symoff, nsyms, stroff, strsize = symtab(data)
    strs = data[stroff:stroff + strsize]
    out = []
    for i in range(nsyms):
        # struct nlist: n_strx, n_type, n_sect, n_desc, n_value
        base = symoff + i * 12
        n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBhI", data, base)
        if n_strx == 0 or n_strx >= strsize:
            continue
        end = strs.find(b"\x00", n_strx)
        name = strs[n_strx:end].decode("ascii", "replace")
        if not name:
            continue
        thumb = bool(n_value & 1)
        out.append((n_value & ~1, name, thumb, n_type, n_sect))
    return out


def main():
    data = open(sys.argv[1], "rb").read()
    syms = symbols(data)
    print("symbol table: %d entries" % len(syms), file=sys.stderr)

    if len(sys.argv) > 2 and sys.argv[2] == "--grep":
        needle = sys.argv[3].lower()
        sel = [s for s in syms if needle in s[1].lower()]
    elif len(sys.argv) > 3:
        lo, hi = int(sys.argv[2], 0), int(sys.argv[3], 0)
        sel = [s for s in syms if lo <= s[0] < hi]
    else:
        sel = syms

    for addr, name, thumb, ntype, nsect in sorted(sel):
        print("0x%08x %s %s" % (addr, "T" if thumb else " ", name))
    print("%d shown" % len(sel), file=sys.stderr)


if __name__ == "__main__":
    main()

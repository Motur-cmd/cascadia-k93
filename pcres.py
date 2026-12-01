#!/usr/bin/env python3
"""Resolve PC-relative references in a prelinked 32-bit ARM kext.

The kext is position-independent Thumb-2: a reference is built as
  ldr  rN, [pc, #k]      ; pool word holds an OFFSET, not an address
  add  rN, pc            ; final = offset + (addr_of_add + 4)
or as movw/movt of an offset followed by the same add. So no absolute
target address is ever stored, and a plain word scan finds nothing.

  pcres.py <kext.macho> refs [substr ...]   # resolved refs, annotated with cstrings
  pcres.py <kext.macho> to <0xADDR> ...     # only refs resolving to these addrs
"""
import struct
import sys

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs
from capstone.arm import ARM_OP_IMM, ARM_OP_MEM, ARM_OP_REG, ARM_REG_PC

LC_SEGMENT = 0x1


def sections(data):
    _m, _c, _s, _f, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    out = []
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            _vm, _vs, _fo, _fs, _a, _b, nsects, _c2 = struct.unpack_from("<8I", data, off + 24)
            so = off + 56
            for _i in range(nsects):
                sn = data[so:so + 16].rstrip(b"\0").decode()
                sg = data[so + 16:so + 32].rstrip(b"\0").decode()
                sa, ss, sfo = struct.unpack_from("<3I", data, so + 32)
                out.append((sg, sn, sa, ss, sfo))
                so += 68
        off += cmdsize
    return out


def find(sects, seg, name):
    for s in sects:
        if s[0] == seg and s[1] == name:
            return s
    return None


def cstrings(data, sects):
    out = {}
    s = find(sects, "__TEXT", "__cstring")
    if not s:
        return out
    _sg, _sn, sa, ss, sfo = s
    pos = 0
    for part in data[sfo:sfo + ss].split(b"\0"):
        if part:
            out[sa + pos] = part.decode("utf-8", "replace")
        pos += len(part) + 1
    return out


def word_at(data, sects, vaddr):
    for _sg, _sn, sa, ss, sfo in sects:
        if sfo and sa <= vaddr < sa + ss:
            return struct.unpack_from("<I", data, sfo + (vaddr - sa))[0]
    return None



def disasm_resilient(md, code, base):
    """capstone stops at the first undecodable halfword; resume past it.

    __text holds data islands (jump tables, padding) between functions, so a
    single linear pass only ever covers the first few hundred bytes.
    """
    pos = 0
    n = len(code)
    while pos < n:
        got = 0
        for insn in md.disasm(code[pos:], base + pos):
            yield insn
            got = insn.address - (base + pos) + insn.size
        pos += got if got else 2


def resolve(data, sects):
    """Yield (add_addr, final_target, origin_addr)."""
    text = find(sects, "__TEXT", "__text")
    _sg, _sn, sa, ss, sfo = text
    code = data[sfo:sfo + ss]
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True

    regs = {}          # rN -> (offset_value, origin_addr)
    for insn in disasm_resilient(md, code, sa):
        m = insn.mnemonic
        ops = insn.operands

        if m.startswith("ldr") and len(ops) == 2 and ops[1].type == ARM_OP_MEM \
                and ops[1].mem.base == ARM_REG_PC:
            pool = ((insn.address + 4) & ~3) + ops[1].mem.disp
            w = word_at(data, sects, pool)
            if w is not None:
                regs[ops[0].reg] = (w, insn.address)
            continue

        if m == "movw" and len(ops) == 2 and ops[1].type == ARM_OP_IMM:
            regs[ops[0].reg] = (ops[1].imm & 0xFFFF, insn.address)
            continue

        if m == "movt" and len(ops) == 2 and ops[1].type == ARM_OP_IMM:
            prev = regs.get(ops[0].reg)
            lo = prev[0] & 0xFFFF if prev else 0
            org = prev[1] if prev else insn.address
            regs[ops[0].reg] = (((ops[1].imm & 0xFFFF) << 16) | lo, org)
            continue

        if m == "add" and len(ops) == 2 and ops[1].type == ARM_OP_REG \
                and ops[1].reg == ARM_REG_PC:
            prev = regs.pop(ops[0].reg, None)
            if prev is not None:
                yield insn.address, (prev[0] + insn.address + 4) & 0xFFFFFFFF, prev[1]
            continue

        # any other write to a tracked reg invalidates it
        for op in ops[:1]:
            if op.type == ARM_OP_REG and op.access & 2:
                regs.pop(op.reg, None)


def main():
    data = open(sys.argv[1], "rb").read()
    sects = sections(data)
    strs = cstrings(data, sects)
    mode = sys.argv[2]

    if mode == "dis":
        start = int(sys.argv[3], 0)
        count = int(sys.argv[4], 0)
        ann = {}
        for a, t, _o in resolve(data, sects):
            ann[a] = (t, strs.get(t))
        text = find(sects, "__TEXT", "__text")
        _sg, _sn, sa, ss, sfo = text
        code = data[sfo:sfo + ss]
        md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        md.detail = True
        off = start - sa
        shown = 0
        for insn in disasm_resilient(md, code[off:off + count * 4], start):
            note = ""
            if insn.address in ann:
                t, sv = ann[insn.address]
                note = "   ; = %08x %s" % (t, ('"%s"' % sv.strip()) if sv else "")
            print("%08x  %-10s %-32s%s" % (insn.address, insn.mnemonic, insn.op_str, note))
            shown += 1
            if shown >= count:
                break
        return

    want = None
    if mode == "to":
        want = {int(a, 0) for a in sys.argv[3:]}
    pats = sys.argv[3:] if mode == "refs" else []

    for addr, target, origin in resolve(data, sects):
        s = strs.get(target)
        if want is not None and target not in want:
            continue
        if pats and not (s and any(p.lower() in s.lower() for p in pats)):
            continue
        label = ('"%s"' % s.rstrip("\n")) if s else ""
        print("%08x  -> %08x  %s" % (addr, target, label))


main()

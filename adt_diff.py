#!/usr/bin/env python3
"""Diff two raw Apple Device Trees property-for-property.

The converted-dts diff misses exactly the properties a hand-written board dts
is derived from (function-*, clock-gates, ...), because adt_to_dts.py filters
them. This compares the raw trees.

  adt_diff.py <a.bin> <b.bin> [--all]

Without --all, only "board-shaped" properties are reported: GPIO/regulator
function bindings, interrupts, reg, clocks and compatible -- the ones that
change between two boards of the same SoC. Long calibration/clock blobs are
summarised by length so a real difference is not buried.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "repo" / "src"))
from dtparse import parse_node  # noqa: E402

NUL = chr(0)
INTERESTING = ("function-", "interrupt", "reg", "clock", "compatible",
               "device_type", "power-gates", "#lanes")


def decode(raw: bytes) -> str:
    if not raw:
        return "<empty>"
    stripped = raw.rstrip(bytes([0]))
    if stripped and all(32 <= b < 127 for b in stripped):
        return '"%s"' % stripped.decode("ascii")
    if len(raw) % 4 == 0 and len(raw) <= 40:
        cells = struct.unpack("<%dI" % (len(raw) // 4), raw)
        return "<%s>" % " ".join("0x%x" % c for c in cells)
    return "[%d bytes, sha %s]" % (len(raw), raw[:6].hex())


def gpio_hint(name: str, raw: bytes) -> str:
    """function-* entries encode a GPIO as (port << 8) | pin, 8 pins/port."""
    if not name.startswith("function-") or len(raw) < 12:
        return ""
    try:
        cells = struct.unpack("<%dI" % (len(raw) // 4), raw[:len(raw) // 4 * 4])
    except struct.error:
        return ""
    kind = struct.pack("<I", cells[1]).decode("ascii", errors="replace")
    if "GPIO" not in kind[::-1] and "GPIO" not in kind:
        return "   (via %r)" % kind
    for c in cells[2:]:
        if 0 < c < 0x10000:
            return "   (GPIO port %d pin %d -> linux pin %d)" % (c >> 8, c & 0xFF, (c >> 8) * 8 + (c & 0xFF))
    return ""


def node_name(node) -> str:
    return node["props"].get("name", b"?").decode("ascii", "replace").split(NUL)[0]


def walk(node, path=""):
    here = path + "/" + node_name(node)
    yield here, node["props"]
    for child in node["children"]:
        yield from walk(child, here)


def main():
    show_all = "--all" in sys.argv
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    a = dict(walk(parse_node(Path(args[0]).read_bytes(), 0)[0]))
    b = dict(walk(parse_node(Path(args[1]).read_bytes(), 0)[0]))

    print("A=%s (%d nodes)   B=%s (%d nodes)" % (args[0], len(a), args[1], len(b)))
    print()
    only_a = sorted(set(a) - set(b))
    only_b = sorted(set(b) - set(a))
    if only_a:
        print("=== NODES ONLY IN A ===")
        for n in only_a:
            print("   ", n)
        print()
    if only_b:
        print("=== NODES ONLY IN B ===")
        for n in only_b:
            print("   ", n)
        print()

    print("=== DIFFERING PROPERTIES ON SHARED NODES ===")
    for path in sorted(set(a) & set(b)):
        pa, pb = a[path], b[path]
        for key in sorted(set(pa) | set(pb)):
            if key in ("name", "AAPL,phandle"):
                continue
            if not show_all and not key.startswith(INTERESTING):
                continue
            va, vb = pa.get(key), pb.get(key)
            if va == vb:
                continue
            print("  %s" % path)
            print("      %-24s A: %s%s" % (key, decode(va) if va is not None else "(absent)",
                                           gpio_hint(key, va) if va else ""))
            print("      %-24s B: %s%s" % ("", decode(vb) if vb is not None else "(absent)",
                                           gpio_hint(key, vb) if vb else ""))


if __name__ == "__main__":
    main()

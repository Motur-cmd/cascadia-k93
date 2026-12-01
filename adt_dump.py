#!/usr/bin/env python3
"""Dump RAW Apple Device Tree properties, with no Linux-oriented filtering.

adt_to_dts.py drops Apple-specific properties (function-reset,
function-enable_cs, ...) which is exactly what the hand-written dts needs to
be derived FROM. This walks the ADT directly and prints everything, so two
boards can be compared property-for-property.

  adt_dump.py <adt.bin> [node-substring]

dtparse.parse_node returns {'props': {name: bytes}, 'children': [...]}, and a
node's name is itself a NUL-terminated property rather than a dict key.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "repo" / "src"))
from dtparse import parse_node  # noqa: E402

NUL = chr(0)


def decode(raw: bytes) -> str:
    """Best-effort render: strings, u32 cells, else hex.

    A 4-byte scalar is rendered as u32 FIRST: a small integer like 39 is
    b"\\x27\\x00\\x00\\x00", which strips to a printable b"'" and would
    otherwise be misreported as the string "'".
    """
    if not raw:
        return "<empty>"
    if len(raw) == 4:
        value = struct.unpack("<I", raw)[0]
        return "<0x%x (%d)>" % (value, value)
    stripped = raw.rstrip(bytes([0]))
    if stripped and all(32 <= b < 127 for b in stripped):
        return '"%s"' % stripped.decode("ascii")
    if len(raw) % 4 == 0 and len(raw) <= 32:
        cells = struct.unpack("<%dI" % (len(raw) // 4), raw)
        return "<%s>" % " ".join("0x%x (%d)" % (c, c) for c in cells)
    return "[%s]%s" % (raw[:32].hex(), " ..." if len(raw) > 32 else "")


def node_name(node) -> str:
    raw = node["props"].get("name", b"?")
    return raw.decode("ascii", errors="replace").split(NUL)[0]


def walk(node, path=""):
    here = path + "/" + node_name(node)
    yield here, node
    for child in node["children"]:
        yield from walk(child, here)


def main():
    adt = Path(sys.argv[1]).read_bytes()
    needle = sys.argv[2].lower() if len(sys.argv) > 2 else None
    root, _ = parse_node(adt, 0)
    for path, node in walk(root):
        if needle and needle not in path.lower():
            continue
        props = node["props"]
        print("=== %s  (%d props) ===" % (path, len(props)))
        for key in sorted(props):
            if key == "name":
                continue
            print("    %-26s %s" % (key, decode(props[key])))
        print()


if __name__ == "__main__":
    main()

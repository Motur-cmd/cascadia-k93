"""devclk.py ADT -- print the pmgr node's device-clocks table (44-byte entries
on k93) and clock-gates related props, so a clock-gates id can be mapped to a
PS register.  Run from ~/cascadia (uses adt_dump's parser)."""
import struct, sys
sys.path.insert(0, ".")
import adt_dump
from pathlib import Path

adt = Path(sys.argv[1]).read_bytes()
root, _ = adt_dump.parse_node(adt, 0)
for path, node in adt_dump.walk(root):
    if not path.endswith("/pmgr"):
        continue
    for k, v in node["props"].items():
        if "clock" in k or "ps-reg" in k or "power" in k:
            print(k, len(v))
    dc = node["props"].get("device-clocks")
    if dc:
        n = len(dc) // 44
        print("device-clocks: %d bytes, %d entries of 44" % (len(dc), n))
        for i in range(n):
            e = dc[i * 44:(i + 1) * 44]
            w = struct.unpack("<11I", e)
            name = e[12:44].split(b"\0")[0].decode("ascii", "replace") if False else ""
            print("%3d: %s  %r" % (i, " ".join("%08x" % x for x in w[:4]), e[8:44].split(b"\0")[0]))

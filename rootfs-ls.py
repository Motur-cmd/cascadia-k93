#!/usr/bin/env python3
"""List paths inside an IPSW's root filesystem, without mounting anything.

    rootfs-ls.py IPSW DMG KEY [PREFIX]

Upstream's scripts/rootfs-extract.py can only fetch a path you already know.
For k93 we do NOT know where the BCM4329 firmware lives -- p105's paths are
4334's -- so this walks the HFS+ catalog and reconstructs every full path,
optionally filtered by PREFIX.

It reuses rootfs-extract.py's Encrcdsa/Udif/Hfs implementation rather than
re-deriving it; only the catalog traversal is new. A catalog leaf record's key
carries the parent CNID and the name, and both folder and file records put
their own CNID at offset 8 of the record data, which is enough to rebuild the
tree.
"""
import importlib.util
import os
import shutil
import struct
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPEC = HERE / "repo" / "scripts" / "rootfs-extract.py"


def load_upstream():
    spec = importlib.util.spec_from_file_location("rfx", SPEC)
    mod = importlib.util.module_from_spec(spec)
    sys.argv = [str(SPEC)]          # its main() is guarded, but be safe
    spec.loader.exec_module(mod)
    return mod


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    ipsw, dmg, keyhex = sys.argv[1:4]
    prefix = sys.argv[4] if len(sys.argv) > 4 else ""
    key = bytes.fromhex(keyhex)

    rfx = load_upstream()
    u16, u32 = rfx.u16, rfx.u32

    tmp = "/tmp/rootfs-ls.dmg.tmp"
    try:
        if not os.path.exists(tmp):
            print("==> extracting %s from the IPSW" % dmg, file=sys.stderr)
            with zipfile.ZipFile(ipsw) as z, z.open(dmg) as src, open(tmp, "wb") as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
        with open(tmp, "rb") as f:
            head = f.read(8)
            f.seek(0)
            src = rfx.Encrcdsa(f, key) if head == b"encrcdsa" else rfx.Plain(f)
            hfs = rfx.Hfs(rfx.Udif(src))

            print("==> walking the catalog", file=sys.stderr)
            # cnid -> (parent_cnid, name, kind)
            nodes = {}
            for node, o in hfs.leaves(hfs.catalog):
                klen = u16(node, o)
                parent = u32(node, o + 2)
                nlen = u16(node, o + 6)
                name = node[o + 8:o + 8 + 2 * nlen].decode("utf-16-be", "replace")
                rec = node[o + 2 + klen:o + 2 + klen + 248]
                if len(rec) < 12:
                    continue
                kind = struct.unpack_from(">h", rec, 0)[0]
                if kind not in (1, 2):              # folder, file
                    continue
                cnid = u32(rec, 8)
                nodes[cnid] = (parent, name, kind)

            print("==> %d catalog entries" % len(nodes), file=sys.stderr)

            def full(cnid, _seen=None):
                parts = []
                seen = set()
                while cnid in nodes and cnid != 2:
                    if cnid in seen:                # cycle guard
                        break
                    seen.add(cnid)
                    parent, name, _kind = nodes[cnid]
                    parts.append(name)
                    cnid = parent
                return "/" + "/".join(reversed(parts))

            count = 0
            for cnid, (_p, _n, kind) in nodes.items():
                path = full(cnid)
                if path.startswith(prefix):
                    print("%s%s" % (path, "/" if kind == 1 else ""))
                    count += 1
            print("==> %d matching %r" % (count, prefix), file=sys.stderr)
    finally:
        pass        # the extracted dmg is kept: re-extracting 1.3 GB is slow


if __name__ == "__main__":
    main()

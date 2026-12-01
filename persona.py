#!/usr/bin/env python3
"""Dump a kext's IOKitPersonalities out of a kernelcache __PRELINK_INFO.

__PRELINK_INFO has no XML prolog and uses Apple's compressed plist form
(ID/IDREF reuse, hex <integer size=...>), so plistlib cannot read it.

  persona.py <kernelcache.macho> list
  persona.py <kernelcache.macho> <bundle-id-substring>
"""
import re
import struct
import sys
import xml.etree.ElementTree as ET

LC_SEGMENT = 0x1


def prelink_blob(data):
    _m, _c, _s, _f, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            name = data[off + 8:off + 24].rstrip(b"\0").decode()
            if name == "__PRELINK_INFO":
                _vm, _vs, fo, fs, _a, _b, nsects, _c2 = struct.unpack_from("<8I", data, off + 24)
                so = off + 56
                for _i in range(nsects):
                    sa, ss, sfo = struct.unpack_from("<3I", data, so + 32)
                    if ss:
                        return data[sfo:sfo + ss]
                    so += 68
                return data[fo:fo + fs]
        off += cmdsize
    raise SystemExit("no __PRELINK_INFO")


def decode(elem, ids):
    """Interpret one compressed-plist element."""
    idref = elem.get("IDREF")
    if idref is not None:
        return ids.get(idref)
    oid = elem.get("ID")
    t = elem.tag
    if t == "dict":
        out = {}
        key = None
        for ch in elem:
            if ch.tag == "key":
                key = decode_key(ch, ids)
            else:
                out[key] = decode(ch, ids)
        val = out
    elif t == "array":
        val = [decode(ch, ids) for ch in elem]
    elif t == "string":
        val = elem.text or ""
    elif t == "integer":
        txt = (elem.text or "0").strip()
        val = int(txt, 16) if txt.lower().startswith("0x") else int(txt or "0", 0)
    elif t == "true":
        val = True
    elif t == "false":
        val = False
    elif t == "data":
        val = "<data %d chars>" % len(elem.text or "")
    else:
        val = "<%s>" % t
    if oid is not None:
        ids[oid] = val
    return val


def decode_key(elem, ids):
    idref = elem.get("IDREF")
    if idref is not None:
        return ids.get(idref)
    k = elem.text or ""
    oid = elem.get("ID")
    if oid is not None:
        ids[oid] = k
    return k


def show(obj, indent=0, out=sys.stdout):
    pad = "  " * indent
    if isinstance(obj, dict):
        for k in sorted(obj):
            v = obj[k]
            if isinstance(v, (dict, list)):
                out.write("%s%s:\n" % (pad, k))
                show(v, indent + 1, out)
            else:
                extra = ""
                if isinstance(v, int) and not isinstance(v, bool):
                    extra = "  (0x%x)" % v
                out.write("%s%-28s %s%s\n" % (pad, k, v, extra))
    elif isinstance(obj, list):
        for i, v in enumerate(obj):
            out.write("%s[%d]\n" % (pad, i))
            show(v, indent + 1, out)
    else:
        out.write("%s%s\n" % (pad, obj))


def main():
    data = open(sys.argv[1], "rb").read()
    blob = prelink_blob(data).split(b"\0")[0].decode("utf-8", "replace")
    blob = re.sub(r"<\?xml.*?\?>", "", blob, flags=re.S)
    blob = re.sub(r"</?plist[^>]*>", "", blob)
    root = ET.fromstring("<root>" + blob + "</root>")
    ids = {}
    top = decode(root[0], ids) if len(root) == 1 else decode(root, ids)
    kexts = top["_PrelinkInfoDictionary"] if isinstance(top, dict) else top

    want = sys.argv[2]
    for k in kexts:
        bid = k.get("CFBundleIdentifier", "?")
        if want == "list":
            if "IOKitPersonalities" in k:
                print(bid)
            continue
        if want.lower().lstrip("@") in bid.lower():
            print("=" * 70)
            print(bid)
            print("=" * 70)
            if want.startswith("@"):
                show({kk: vv for kk, vv in k.items() if kk != "IOKitPersonalities"})
            else:
                show(k.get("IOKitPersonalities", {}))


main()

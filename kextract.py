#!/usr/bin/env python3
"""Carve a single kext out of a decrypted, decompressed iOS kernelcache.

The kernelcache is one prelinked 32-bit ARM Mach-O. Every kext's own Mach-O is
already inside it; __PRELINK_INFO carries a plist naming each bundle and where
its executable sits (_PrelinkExecutableLoadAddr / _PrelinkExecutableSize, both
virtual addresses). Translating those through the kernelcache's segment table
gives a file offset to carve from.

Two things stop plistlib from reading that plist directly:

  * it has no <?xml ...?> prolog and no <plist> wrapper -- it starts at <dict>
  * it uses Apple's compressed form, where a repeated value is written once as
    <string ID="12">foo</string> and afterwards as <string IDREF="12"/>, and
    integers are hex with a size attribute

So this parses it with ElementTree and interprets the plist itself.

  kextract.py <kernelcache.macho> list
  kextract.py <kernelcache.macho> <com.apple.driver.Foo> <out.macho>
"""
import re
import struct
import sys
import xml.etree.ElementTree as ET

MH_MAGIC = 0xFEEDFACE          # 32-bit, little-endian
LC_SEGMENT = 0x1


def segments(data):
    """[(name, vmaddr, vmsize, fileoff, filesize)] from the load commands."""
    magic, _cpu, _sub, _ftype, ncmds, _size, _flags = struct.unpack_from("<7I", data, 0)
    if magic != MH_MAGIC:
        raise SystemExit("not a 32-bit LE Mach-O: magic 0x%08x" % magic)
    out = []
    off = 28  # 32-bit mach_header
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            name = data[off + 8:off + 24].rstrip(b"\x00").decode("ascii", "replace")
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4I", data, off + 24)
            out.append((name, vmaddr, vmsize, fileoff, filesize))
        off += cmdsize
    return out


def sections(data):
    """[(segname, sectname, addr, size, offset)] from every LC_SEGMENT.

    Apple ships coprocessor firmware as a named section inside a kext --
    e.g. __DATA,fwFirmwareImage is the IOP's own image.
    """
    _magic, _cpu, _sub, _ftype, ncmds, _size, _flags = struct.unpack_from("<7I", data, 0)
    out = []
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            nsects = struct.unpack_from("<I", data, off + 48)[0]
            soff = off + 56
            for _s in range(nsects):
                sect = data[soff:soff + 16].rstrip(b"\x00").decode("ascii", "replace")
                seg = data[soff + 16:soff + 32].rstrip(b"\x00").decode("ascii", "replace")
                addr, size, fileoff = struct.unpack_from("<3I", data, soff + 32)
                out.append((seg, sect, addr, size, fileoff))
                soff += 68  # 32-bit section header
        off += cmdsize
    return out


def vaddr_to_off(segs, vaddr):
    for _name, vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= vaddr < vmaddr + vmsize and vaddr - vmaddr < filesize:
            return fileoff + (vaddr - vmaddr)
    return None


def prelink_xml(data, segs):
    for name, _vmaddr, _vmsize, fileoff, filesize in segs:
        if name == "__PRELINK_INFO":
            raw = data[fileoff:fileoff + filesize]
            start = raw.find(b"<dict>")
            if start < 0:
                raise SystemExit("no <dict> in __PRELINK_INFO")
            end = raw.rfind(b"</dict>")
            body = raw[start:end + 7]
            return b'<plist version="1.0">' + body + b"</plist>"
    raise SystemExit("no __PRELINK_INFO segment")


class Interp:
    """Minimal plist interpreter with Apple's ID/IDREF back-references."""

    def __init__(self):
        self.ids = {}

    def value(self, el):
        ref = el.get("IDREF")
        if ref is not None:
            return self.ids.get(ref)
        out = self._raw(el)
        ident = el.get("ID")
        if ident is not None:
            self.ids[ident] = out
        return out

    def _raw(self, el):
        tag = el.tag
        if tag == "dict":
            out, key = {}, None
            for child in el:
                if child.tag == "key":
                    key = child.text or ""
                elif key is not None:
                    out[key] = self.value(child)
                    key = None
            return out
        if tag == "array":
            return [self.value(c) for c in el]
        if tag == "string":
            return el.text or ""
        if tag == "integer":
            txt = (el.text or "0").strip()
            try:
                return int(txt, 16) if txt.lower().startswith("0x") else int(txt)
            except ValueError:
                return 0
        if tag == "true":
            return True
        if tag == "false":
            return False
        if tag == "data":
            return re.sub(r"\s+", "", el.text or "")
        return el.text


def bundles_of(data, segs):
    root = ET.fromstring(prelink_xml(data, segs))
    top = Interp().value(root[0])
    return top.get("_PrelinkInfoDictionary", [])


def main():
    data = open(sys.argv[1], "rb").read()

    # Section modes operate on any Mach-O, not just a kernelcache.
    if sys.argv[2] == "sections":
        for seg, sect, addr, size, off in sections(data):
            print("  %-12s %-20s addr 0x%08x  size %8d  off 0x%06x"
                  % (seg, sect, addr, size, off))
        return
    if sys.argv[2] == "section":
        want, out_path = sys.argv[3], sys.argv[4]
        for seg, sect, addr, size, off in sections(data):
            if sect == want or "%s,%s" % (seg, sect) == want:
                open(out_path, "wb").write(data[off:off + size])
                print("%s,%s\n  addr 0x%08x\n  size %d\n  wrote %s"
                      % (seg, sect, addr, size, out_path))
                return
        raise SystemExit("section not found: %s" % want)

    segs = segments(data)
    bundles = bundles_of(data, segs)

    if sys.argv[2] == "list":
        rows = [(b.get("CFBundleIdentifier", "?"),
                 b.get("_PrelinkExecutableLoadAddr"),
                 b.get("_PrelinkExecutableSize")) for b in bundles]
        for ident, addr, size in sorted(rows, key=lambda r: r[0] or ""):
            if addr:
                print("  %-60s 0x%08x %8d" % (ident, addr, size or 0))
            else:
                print("  %-60s (no executable)" % ident)
        print("\n%d bundles" % len(rows))
        return

    target, out_path = sys.argv[2], sys.argv[3]
    for b in bundles:
        if b.get("CFBundleIdentifier") != target:
            continue
        addr = b.get("_PrelinkExecutableLoadAddr")
        size = b.get("_PrelinkExecutableSize")
        if not addr:
            raise SystemExit("%s has no executable in this cache" % target)
        off = vaddr_to_off(segs, addr)
        if off is None:
            raise SystemExit("vaddr 0x%08x not mapped" % addr)
        blob = data[off:off + size]
        open(out_path, "wb").write(blob)
        print("%s\n  load addr 0x%08x\n  file off  0x%08x\n  size      %d\n"
              "  magic     %s\n  wrote     %s"
              % (target, addr, off, size, blob[:4].hex(), out_path))
        return
    raise SystemExit("bundle not found: %s" % target)


if __name__ == "__main__":
    main()

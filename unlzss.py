#!/usr/bin/env python3
"""Decompress an XNU "complzss" kernelcache.

The repo ships tools/lzss_ok.py with compress() only. This is the inverse,
to the same parameters (N=4096 ring buffer, F=18 max match, THRESHOLD=2).

  unlzss.py <kc.lzss> <kc.macho>

Header (big-endian, 0x180 bytes before the payload):
    0x00 "complzss"
    0x08 adler32 of the decompressed image
    0x0c decompressed size
    0x10 compressed size
"""
import struct
import sys
import zlib

N, F, THRESHOLD = 4096, 18, 2


def decompress(src: bytes, expected: int) -> bytes:
    out = bytearray()
    ring = bytearray(N)
    r = N - F
    pos = 0
    flags = 0
    n = len(src)
    while pos < n and len(out) < expected:
        flags >>= 1
        if not (flags & 0x100):
            if pos >= n:
                break
            flags = src[pos] | 0xFF00
            pos += 1
        if flags & 1:
            # literal byte
            c = src[pos]
            pos += 1
            out.append(c)
            ring[r] = c
            r = (r + 1) & (N - 1)
        else:
            # (offset, length) back-reference into the ring buffer
            if pos + 1 >= n:
                break
            a, b = src[pos], src[pos + 1]
            pos += 2
            offset = ((b & 0xF0) << 4) | a
            length = (b & 0x0F) + THRESHOLD + 1
            for k in range(length):
                c = ring[(offset + k) & (N - 1)]
                out.append(c)
                ring[r] = c
                r = (r + 1) & (N - 1)
                if len(out) >= expected:
                    break
    return bytes(out)


def main():
    raw = open(sys.argv[1], "rb").read()
    if raw[:8] != b"complzss":
        raise SystemExit("not a complzss image: %r" % raw[:8])
    checksum, dec_len, cmp_len = struct.unpack_from(">III", raw, 8)
    print("decompressed size : %d" % dec_len)
    print("compressed size   : %d" % cmp_len)
    payload = raw[0x180:0x180 + cmp_len]
    out = decompress(payload, dec_len)
    print("produced          : %d" % len(out))
    got = zlib.adler32(out) & 0xFFFFFFFF
    print("adler32 expected  : 0x%08x" % checksum)
    print("adler32 got       : 0x%08x  %s"
          % (got, "MATCH" if got == checksum else "MISMATCH"))
    if got != checksum:
        raise SystemExit("checksum mismatch -- refusing to write a bad image")
    open(sys.argv[2], "wb").write(out)
    print("wrote", sys.argv[2])


if __name__ == "__main__":
    main()

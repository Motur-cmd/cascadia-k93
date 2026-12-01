#!/usr/bin/env python
"""tbd4to1.py -- rewrite upstream's TBD v4 stubs as TBD v1.

Runs under python 2.7 or 3.x on purpose: macOS 10.13 ships 2.7 and
no python3 at all, and there is no pip on that box either.

Upstream's stubs/*.tbd are `--- !tapi-tbd` with `tbd-version: 4`, which is the
format Xcode 11 introduced.  Xcode 10.1 -- the newest that runs on macOS
10.13.6 -- ships an ld64 that reads v1/v2/v3 only, and dies with

    ld: unsupported tapi file type '!tapi-tbd' in YAML file
        'stubs/libSystem.tbd' for architecture armv7

TBD v1 is the oldest and most widely understood of the three, so that is what
this emits.  The originals are left alone; these go in a parallel directory
and build-k93.sh picks whichever the local linker accepts.

Hand-parsed rather than via PyYAML: the stub files are three fixed keys and a
single flat symbol list, and the Mac has no pip.

    ./tbd4to1.py stubs stubs-v1
"""
import os
import re
import sys


def parse_v4(text):
    """-> (install_name, [symbols]).  Raises on anything unexpected."""
    m = re.search(r"^install-name:\s*'?([^'\n]+)'?\s*$", text, re.M)
    if not m:
        raise ValueError("no install-name")
    install = m.group(1).strip()

    # The exports block holds one `symbols: [ ... ]` list, possibly wrapped.
    m = re.search(r"^\s*symbols:\s*\[(.*?)\]", text, re.M | re.S)
    if not m:
        raise ValueError("no symbols list")
    syms = [s.strip() for s in m.group(1).split(",")]
    syms = [s for s in syms if s]
    if not syms:
        raise ValueError("empty symbols list")

    targets = re.search(r"^targets:\s*\[(.*?)\]", text, re.M)
    if targets and "armv7-ios" not in targets.group(1):
        raise ValueError("not an armv7-ios stub: %s" % targets.group(1))
    return install, syms


def emit_v1(install, syms):
    # The whole list on ONE line, exactly as upstream's v4 stubs lay it out.
    #
    # This is load-bearing.  Xcode 10.1's ld64 has a hand-rolled YAML reader
    # that silently DROPS THE FINAL ELEMENT of a flow sequence spread over
    # several lines.  Emitting one symbol per line cost us the last symbol of
    # every stub -- _CFStringCreateWithCString, _IOObjectGetClass -- which
    # surfaced as "Undefined symbols for architecture armv7" for symbols that
    # were visibly present in the file.  No error, no warning.  Keep it on
    # one line however long it gets.
    return (
        "---\n"
        "archs:           [ armv7 ]\n"
        "platform:        ios\n"
        "install-name:    '%s'\n"
        "exports:\n"
        "  - archs:           [ armv7 ]\n"
        "    symbols:         [ %s ]\n"
        "...\n" % (install, ", ".join(syms))
    )


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else "stubs"
    dst = sys.argv[2] if len(sys.argv) > 2 else "stubs-v1"
    if not os.path.isdir(dst):
        os.makedirs(dst)

    names = sorted(n for n in os.listdir(src) if n.endswith(".tbd"))
    if not names:
        sys.exit("no .tbd files in %s" % src)

    for name in names:
        with open(os.path.join(src, name)) as fh:
            text = fh.read()
        install, syms = parse_v4(text)
        out = os.path.join(dst, name)
        with open(out, "w") as fh:
            fh.write(emit_v1(install, syms))
        print("%s -> %s  (%d symbols, %s)" % (name, out, len(syms), install))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Parameterise scripts/build-kernel.sh by board.

Upstream hardcodes config/p105ap.config in four places. This introduces a
BOARD variable defaulting to p105ap, so an unset environment builds exactly
what upstream builds and BOARD=k93ap builds ours.

Deliberately NOT touched: the post-build symbol and stamp checks. The audit
showed they prove little (the stamps are present regardless of board, and the
Wi-Fi/GPU/audio symbols are reported as notes rather than failures), but
weakening or faking them would be worse than leaving them honest-but-weak.
"""
import re
import sys

PATH = sys.argv[1] if len(sys.argv) > 1 else "scripts/build-kernel.sh"
ANCHOR = 'LOGS="$ROOT/logs"'
DECL = ANCHOR + '\n\n# Board whose config fragment and dts to build. p105ap is upstream.\nBOARD="${BOARD:-p105ap}"'


def main():
    src = open(PATH, encoding="utf-8").read()
    if 'BOARD="${BOARD:-p105ap}"' in src:
        print("already parameterised")
        return
    if ANCHOR not in src:
        raise SystemExit("anchor not found: %s" % ANCHOR)
    src = src.replace(ANCHOR, DECL, 1)

    n = src.count("p105ap.config")
    if n == 0:
        raise SystemExit("no p105ap.config references found")
    src = src.replace("config/p105ap.config", 'config/$BOARD.config')
    # The human-readable echo line reads better with the value interpolated.
    src = src.replace("multi_v7_defconfig + config/$BOARD.config",
                      "multi_v7_defconfig + config/$BOARD.config")
    open(PATH, "w", encoding="utf-8").write(src)
    print("parameterised %d config references by BOARD" % n)


if __name__ == "__main__":
    main()

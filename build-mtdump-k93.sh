#!/bin/sh
# build-k93.sh -- build the three tools k93 actually needs, on the Mac.
#
# Upstream's build.sh builds eleven; nine of them are kernel-poking helpers
# this port has no use for, and every one of them calls ldid, so one missing
# ldid failed the whole run.  This builds mtlog, mtdump and mtcal only, keeps
# going past a failure, and says exactly which step broke.
#
#   ./build-k93.sh
#
# Requires: full Xcode (NOT just Command Line Tools -- `xcrun --sdk iphoneos`
# needs the iPhoneOS SDK, which CLT does not ship).  Signing uses ./ldid if it
# is there, else ldid on $PATH, else Xcode's own `codesign -s -`, which makes
# the same ad-hoc signature -- so nothing has to be built for it.
#
# Everything else -- the -marm rule, the .tbd stubs, why a Mac at all -- is
# upstream's build.sh; read it, it is the authority.
set -u
cd "$(dirname "$0")"

TOOLS="mtlog mtdump mtcal"
OUTDIR=./build
LDID="${LDID:-}"

die() { echo "error: $*" >&2; exit 1; }

# --- preflight, so a missing SDK fails here and not eleven times ----------
command -v xcrun >/dev/null 2>&1 || die "no xcrun -- install Xcode"
SDK=$(xcrun --sdk iphoneos --show-sdk-path 2>/dev/null) || SDK=""
[ -n "$SDK" ] && [ -d "$SDK" ] || die "no iPhoneOS SDK.
  \`xcrun --sdk iphoneos --show-sdk-path\` gave nothing.
  Command Line Tools alone is not enough -- this needs Xcode.app, then
  sudo xcode-select --switch /Applications/Xcode.app"
echo "SDK:  $SDK"

xcrun --sdk iphoneos clang -arch armv7 -E -x c /dev/null >/dev/null 2>&1 \
    || die "this clang will not target armv7.
  Xcode 11+ dropped armv7 entirely.  On macOS 10.13 the right one is
  Xcode 10.1 (iOS SDK 12.1), which still has it."
echo "arch: armv7 ok"

# Signing.  ldid -S and `codesign -s -` both produce an ad-hoc signature with
# no entitlements, which is all the jailbreak wants.  ldid is preferred only
# because it is what upstream's build.sh uses.
SIGN=""
if [ -n "$LDID" ];                          then SIGN="$LDID -S"
elif [ -x ./ldid ];                         then SIGN="./ldid -S"
elif command -v ldid >/dev/null 2>&1;       then SIGN="ldid -S"
elif command -v codesign >/dev/null 2>&1;   then SIGN="codesign --force --sign -"
else die "nothing to sign with -- no ldid, no codesign"
fi
echo "sign: $SIGN"

# --- which stub format does this ld64 read? -------------------------------
# Upstream's stubs/*.tbd are TBD v4 (`--- !tapi-tbd`, tbd-version: 4), the
# format Xcode 11 introduced.  Xcode 10.1 -- the newest that runs on macOS
# 10.13.6 -- has an ld64 that reads v1/v2/v3 only, and dies with
#   ld: unsupported tapi file type '!tapi-tbd' ... for architecture armv7
# tbd4to1.py emits a v1 copy into stubs-v1/.  Probe rather than sniff the
# Xcode version: link a trivial object against each and keep whichever
# works, so this stays right on this Mac and on a modern one.
STUBS=""
probe_stubs() {
    _dir="$1"
    [ -f "$_dir/libSystem.tbd" ] || return 1
    echo 'int main(void){return 0;}' > /tmp/stubprobe.$$.c
    clang -arch armv7 -miphoneos-version-min=8.0 -isysroot "$SDK" -marm \
          -c /tmp/stubprobe.$$.c -o /tmp/stubprobe.$$.o 2>/dev/null || {
        rm -f /tmp/stubprobe.$$.c; return 1; }
    clang -arch armv7 -miphoneos-version-min=8.0 -nostdlib /tmp/stubprobe.$$.o \
          "$_dir/libSystem.tbd" -o /tmp/stubprobe.$$.bin 2>/dev/null
    _rc=$?
    rm -f /tmp/stubprobe.$$.c /tmp/stubprobe.$$.o /tmp/stubprobe.$$.bin
    return $_rc
}

# macOS 10.13 ships python 2.7 and no python3, so do not trust the shebang.
# tbd4to1.py is written to run under either.
if [ ! -d stubs-v1 ] && [ -f ./tbd4to1.py ]; then
    for py in python3 python python2.7; do
        if command -v "$py" >/dev/null 2>&1; then
            "$py" ./tbd4to1.py stubs stubs-v1 >/dev/null 2>&1 && break
        fi
    done
fi
for d in stubs stubs-v1; do
    if probe_stubs "$d"; then STUBS="$d"; break; fi
done
[ -n "$STUBS" ] || die "neither stubs/ nor stubs-v1/ links.
  If stubs-v1/ is missing, generate it:  ./tbd4to1.py stubs stubs-v1"
echo "stubs: $STUBS/"
echo

# --- build ----------------------------------------------------------------
mkdir -p "$OUTDIR"
rc=0
for tool in $TOOLS; do
    OUT="$OUTDIR/$tool"
    OBJ="/tmp/$tool.$$.o"
    rm -f "$OUT" "$OBJ"

    # -isysroot's headers are only for declarations; the link is -nostdlib
    # against stubs/*.tbd, so an incompatible-sysroot note is expected noise.
    clang -arch armv7 -miphoneos-version-min=8.0 -isysroot "$SDK" -marm \
          -Os -Wall -c "$tool.c" -o "$OBJ" 2>&1 | grep -v 'incompatible-sysroot'
    if [ ! -f "$OBJ" ]; then
        echo "FAIL $tool: compile"; rc=1; continue
    fi

    clang -arch armv7 -miphoneos-version-min=8.0 -nostdlib "$OBJ" \
          "$STUBS/libSystem.tbd" "$STUBS/IOKit.tbd" "$STUBS/CoreFoundation.tbd" \
          -o "$OUT" 2>&1 | grep -v 'incompatible-sysroot'
    rm -f "$OBJ"
    if [ ! -f "$OUT" ]; then
        echo "FAIL $tool: link"; rc=1; continue
    fi

    $SIGN "$OUT" || { echo "FAIL $tool: sign"; rc=1; continue; }

    echo "ok:  $OUT ($(wc -c < "$OUT" | tr -d ' ') bytes)"
done

echo
if [ $rc -eq 0 ]; then
    # mtcal is the one ./cascadia mtcal runs from any host; upstream keeps the
    # signed binary in the tree because only a Mac can make it.  Refresh it.
    cp "$OUTDIR/mtcal" prebuilt/mtcal && echo "prebuilt/mtcal refreshed"
    echo
    # Worth a glance: every one of these must say "Mach-O executable arm".
    # An x86_64 here means -arch armv7 was dropped somewhere.
    file "$OUTDIR"/* 2>/dev/null
    echo
    echo "next: copy build/mtlog to the iPad's iOS and run it --"
    echo "  iproxy 2222 22 &"
    echo "  scp -F ssh_config -P 2222 build/mtlog root@127.0.0.1:/tmp/mtlog"
    echo "  ssh -F ssh_config -p 2222 root@127.0.0.1 'chmod 755 /tmp/mtlog; /tmp/mtlog 60' | tee ios-mtlog-k93.txt"
    echo "  (password alpine, unless changed -- on this iPad it is not)"
fi
exit $rc

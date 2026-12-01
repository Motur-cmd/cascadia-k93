# mtlog on the iMac — everything but Xcode is staged

Goal: build `mtlog` for armv7, run it on the iPad's own jailbroken iOS, and
capture `AppleMultitouchSPI`'s trace of this exact Zephyr2 digitizer. That
transcript is the ground truth the k93 touch bring-up has never had — every
constant in `z2-boot.c` is reasoned off a **p105 / N1** capture of a different
digitizer family.

Staged at `~/cascadia-mtdump/` on `user@192.168.1.87`.

## What is already done

- Upstream's whole `tools/mtdump/` tree copied over (sources, `stubs/*.tbd`,
  `ssh_config`, `prebuilt/mtcal`).
- `0004-mtlog-k93-service-class.patch` — **already applied** to `mtlog.c`.
  The patch is kept alongside so it can be re-applied to a fresh checkout.
- `ldid` — the official `ldid_macosx_x86_64` from ProcursusTeam v2.1.5-procursus8.
  Its `LC_VERSION_MIN_MACOSX` is **minos 10.13.0**, so it runs on this box
  as-is. Nothing to compile. (`build-ldid.sh` was never needed: current
  Procursus ldid hard-requires libplist-2.0 *and* libcrypto, neither of which
  is on a Mac with no brew — the published binary sidesteps all of it.)
- `build-k93.sh` — builds `mtlog`, `mtdump`, `mtcal` only. Upstream's
  `build.sh` builds eleven tools, nine of them kernel-poking helpers this port
  has no use for, and `set -e` meant one failure killed the run.

## What the patch changes

`mtlog.c:83` hardcoded `AppleMultitouchN1SPI` — **p105's** class. On k93 the
digitizer is a Zephyr2 and the service is `AppleMultitouchZ2SPI`, so mtlog as
shipped would print `no AppleMultitouchN1SPI` and exit before doing anything.

Rather than swap one string, it now probes a list — the same thing
`mtdump.c:139` already does, so this is the tree's own idiom:

    AppleMultitouchZ2SPI    k93, first
    AppleMultitouchN1SPI    p105, upstream's
    AppleMultitouchSPI      family superclass, last resort

and prints which one matched. Syntax-checked clean on Linux against a stubbed
`CoreFoundation.h` (`gcc -fsyntax-only -Wall -Wextra`); the only warnings are
the pre-existing `%llx` ones, which are artifacts of a 64-bit host — on armv7
ILP32 `uint64_t` *is* `unsigned long long` and the format is right.

Nothing else in `mtlog.c` needed touching. The IOKit mechanism it uses —
`IOServiceOpen`, selector 3 via `IOConnectCallScalarMethod`,
`IOConnectMapMemory64` type `0x10`, `IODataQueueDequeue` — is generic, and the
kext addresses in its header comment are commentary, not hardcoded values.

## What you do when Xcode lands

**Xcode.app, not Command Line Tools.** `build.sh` calls
`xcrun --sdk iphoneos --show-sdk-path`; CLT ships only the macOS SDK.

**The version is Xcode 10.1 (iOS SDK 12.1)** — the last release that runs on
10.13.6; Xcode 10.2 requires 10.14.3. That ceiling is macOS, not armv7:
`build.sh` says current Xcode still compiles armv7 and only the *SDK stubs*
went arm64-only, which is the whole reason this tree links `-nostdlib`
against its own `stubs/*.tbd`.

    sha1  6a6667303750ce9c238da8a4ea76d54eefe2bbc4   Xcode_10.1.xip
    https://download.developer.apple.com/Developer_Tools/Xcode_10.1/Xcode_10.1.xip

Fallback if the hand-made stubs ever come up short a symbol: **Xcode 9.4.1**
(macOS 10.13.2, iOS SDK 11.4) also runs here, and 11.4 is the last SDK whose
own stubs still carry armv7 — so it could link against the real thing.

    sudo xcode-select --switch /Applications/Xcode.app
    cd ~/cascadia-mtdump && ./build-k93.sh

`build-k93.sh` preflights the SDK and an armv7 clang before compiling anything,
so a wrong Xcode fails in one line instead of eleven.

### The one gotcha, from upstream's build.sh

`-marm`, **not** the default Thumb-2. The linker writes `LC_MAIN`'s `entryoff`
without the Thumb bit, so dyld enters a Thumb `main()` in ARM state and the
first run dies with `Illegal instruction: 4` before printing a line. The flag
is in `build-k93.sh`; don't remove it.

## Getting it onto the iPad

The delivery path is already proven — `mtcal.sh` does exactly this today and
was patched for `iPad2,1` on 2026-11-03. Our Linux is RAM-only, so the iPad is
back in iOS after every reboot; there is no extra step to get there.

    iproxy 2222 22 &
    scp -F ssh_config -P 2222 build/mtlog root@127.0.0.1:/tmp/mtlog
    ssh -F ssh_config -p 2222 root@127.0.0.1 'chmod 755 /tmp/mtlog; /tmp/mtlog 60' \
        | tee ios-mtlog-k93.txt

Or over Wi-Fi straight to the iPad's iOS IP, no iproxy.

`ssh_config` exists because that sshd only offers `ssh-rsa`, which OpenSSH 8.8+
refuses by default. **iOS root password on this iPad is not `alpine`** — it was
changed; it is in the private memory note, not in any repo.

While it runs for its 60 s: **lock the iPad and unlock it**, then touch the
glass. The digitizer's personality carries `DisablePowerForUILock` and
`ResetWhenExitingUILock`, so a lock/unlock cycle makes the driver power the
chip down, reset it and bootload it again — the entire sequence we are trying
to reproduce, logged, including the real EXECUTE and the real first frames.

## Signing does not actually need the Mac

Only the compile and link do. `ldid` has an official `ldid_linux_x86_64` too
(staged in the same place), so if signing is ever the thing that breaks, the
binary can be signed on splinter or shredder instead.

## Note on the host

The iMac is on `en1` with a `/22` netmask, so 192.168.1.0–192.168.1.255 is one
segment — it reaches raph (192.168.1.217) directly at ~4 ms. No routing work,
and it can talk to the iPad's iOS over Wi-Fi without going through raph.


## Running the capture — from the Mac

Use **`ssh_config-mac`**, not upstream's `ssh_config`. macOS 10.13 ships
OpenSSH 7.6, and upstream's file carries `PubkeyAcceptedAlgorithms`, which
arrived in OpenSSH 8.5 — 7.6 does not know it and refuses the whole file:

    ssh_config: line 11: Bad configuration option: pubkeyacceptedalgorithms

Both of upstream's `+ssh-rsa` lines exist to talk OpenSSH **8.8+** into
accepting the iPad's ssh-rsa host key. 7.6 predates that deprecation, so it
needs neither.

    cd ~/cascadia-mtdump
    ssh -F ssh_config-mac root@192.168.1.28 '/tmp/mtlog 60' | tee logs/ios-mtlog-k93.txt

`mtlog` is already deployed at `/tmp/mtlog` on the iPad, chmod 755. The iOS
root password is **not** `alpine` on this device.

While the 60 s runs: lock the iPad, unlock it, then touch the glass.

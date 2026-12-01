# cascadia-k93: Linux on the iPad 2

Mainline-style Linux on the **iPad 2 Wi-Fi** (iPad2,1, K93AP, Apple A5 / S5L8940X).
It boots from its own NAND with iOS gone, runs untethered, and has a touch
home screen of its own.

This is a port of [Project Cascadia](https://github.com/rzxvx/Project-Cascadia)
(native Linux on Apple A5–A13) from the iPad mini 1 (P105AP) to the iPad 2.
Both are A5 devices on the same iBoot build train (iBoot-2261.30.37, iOS 8.4.1
12H321), so Cascadia's work served as a template rather than only a reference.

> **Upstream has its own iPad 2 board now.** Project Cascadia's `k93` board
> (its `devices/a5`, merged in parallel with this work) supports the iPad 2
> booted from a jailbroken iOS, with features this repo lacks, such as the
> cameras. **Start there** if you want a maintained tree. What this repo adds
> is Linux as the *only* OS: the root filesystem on the NAND (MTD + UBI,
> iOS erased), a Pico checkm8 boot with no iOS at all, and a touch terminal
> UI. Offered upstream in
> [Project-Cascadia#67](https://github.com/rzxvx/Project-Cascadia/issues/67).

> **Status: experimental, but daily-usable on one device.** Expect to read the
> notes and adapt things. Installing it **erases iOS** from the iPad.

```
┌───────────────────────────────────────────────────────────────────────────────────────────┐
│  ┏━╸┏━┓┏━┓┏━╸┏━┓╺┳┓╻┏━┓    Time      21:09 Mon 30 Nov     Mic       on                    │
│  ┃  ┣━┫┗━┓┃  ┣━┫ ┃┃┃┣━┫    Battery   62% discharging      Display   85%                   │
│  ┗━╸╹ ╹┗━┛┗━╸╹ ╹╺┻┛╹╹ ╹    Wi-Fi     HomeWiFi -64dBm      Location  off                   │
│  k93 · iPad 2              Bluetooth on                   Alerts    none                  │
│                            Volume    29%                                                  │
├───────────────────────────────────────────────────────────────────────────────────────────┤
│ Apps                                                                                      │
│ ┌──────────────────┐  ┌──────────────────┐  ┌──────────────────┐  ┌──────────────────┐    │
│ │     Jellyfin     │  │    Processes     │  │     Settings     │  │     Terminal     │    │
│ └──────────────────┘  └──────────────────┘  └──────────────────┘  └──────────────────┘    │
```
*The home screen, as text: it is a terminal UI, drawn full screen and driven by touch.*

## What works

| Area | State |
|---|---|
| Boot | A Raspberry Pi Pico runs checkm8 over USB, then the host sends a patched iBSS and an auto-go iBEC with the kernel bundle. No jailbreak, no iOS. |
| Root filesystem | On the iPad's own NAND: a kernel MTD driver for the A5's PPN NAND (`drivers-wip/ppn-mtd`), with UBI and UBIFS on top. Runs unplugged. |
| Display, GPU | apple_sgx KMS; Cascadia's Mesa SGX driver; sway on wlroots (gles2) |
| Touch, buttons | Z2 touchscreen (multitouch); Home, Power, volume keys; the side switch works as rotation lock |
| Wi-Fi | BCM4329 over SDIO (`sdhci-s5l8940x` host driver), brcmfmac with Apple's firmware; joins at boot |
| Bluetooth | BCM43291A0 on UART, its real address from the device tree; pairs and connects |
| Audio | CS42L63 codec: speaker, headphones with jack detection, microphone |
| Sensors | Accelerometer with autorotate (the right way up). Light sensor, gyroscope and compass are in the ADT but have no drivers. |
| Power | Battery gauge, 1 A USB charging, brightness. **No suspend yet.** |
| Video | Software decoding only (no usable hardware decoder). About 480p plays smoothly, so the Jellyfin player asks the server for 480-wide transcodes. |

Every claim is backed by evidence (logs, measurements, what was tried and
failed) in [`K93-PORT-NOTES.md`](K93-PORT-NOTES.md), the real artifact of
this project. [`ROADMAP.md`](ROADMAP.md) has what is next.

## The home screen

The UI is **k93-dash** ([`sxmo/dash/`](sxmo/dash/)), a Go +
[tcell](https://github.com/gdamore/tcell) terminal UI that runs full screen
in foot on sway. It replaces the phone shell's top bar, gestures, menus and
on-screen keyboard. The session underneath is [Sxmo](https://sxmo.org).

* **Header:** clock, battery, Wi-Fi, Bluetooth, volume, mic, brightness,
  location and notifications.
* **Screens:** an apps grid; **Jellyfin** (browse, search and cast to the iPad,
  played by jellyfin-mpv-shim); **Processes** (stop what is safe to stop,
  while the session is protected); **Settings** (Wi-Fi, Bluetooth, display,
  sound, time zone, power); and a **Terminal** (a real shell on a pty, with
  terminal keys on the keyboard).
* **Keyboard:** built in, with letters, symbols and a terminal row.
* **Home button:** closes the app in front and returns to the home screen.
  You never land on an empty desktop.

Why a terminal UI: on this CPU (two Cortex-A9 cores at 1 GHz, 512 MB RAM),
a Bash version repainted in about 1 s. The Go version repaints in
milliseconds, and the UI uses about 9 MB plus foot's 8 MB. That is a quarter
of what one preloaded GTK app took. See [`sxmo/dash/README.md`](sxmo/dash/README.md)
for how to build it and how to add a screen.

## How it boots

```
Pico (checkm8, RP2040) ──USB──> iPad in DFU: pwned
host: primepwn → patched iBSS → auto-go iBEC + bundle (loader, zImage, dtb, initramfs)
kernel: k93-nand MTD → UBI → root=ubi0:rootfs (UBIFS) → Sxmo session → k93-dash
```

* `boot-k93-pico.sh` runs the host side; `k93-dfu-check.sh` reports the
  iPad's USB state.
* `bundle-k93.sh` assembles the bundle.
* Restarting needs the Pico boot again: the iPad cannot start Linux by
  itself.
* An escape hatch, `/etc/k93/use-nfs`, boots with the root over NFS on the
  USB link instead.

The NAND work went in careful steps, read-only first, each one recorded in
the notes: reading, then programming a single page, then a full MLC block,
then the MTD driver, then UBI.

## No Apple firmware here

This repository contains no Apple code or firmware. Everything Apple-derived
comes from images you supply yourself:

* Apple still serves the IPSWs (`iPad2,1_8.4.1_12H321_Restore.ipsw`,
  `iPad2,5_8.4.1_12H321_Restore.ipsw`) from `secure-appldnld.apple.com`.
* The IMG3 decryption keys are published on The Apple Wiki
  (`Keys:Donner 12H321 (iPad2,1)` and `(iPad2,5)`).
* The scripts (`extract-k93-firmware.sh`, `extract-iop-firmware.py`,
  `build-firmware-k93.sh`) pull what is needed out of your own copies.

## What is here

| Path | What |
|---|---|
| `K93-PORT-NOTES.md` | The full record: every constant derived, how it was validated, what failed and why |
| `ROADMAP.md` | What works, what is next, and the constraints that will not change |
| `0003`–`0010-*.patch` | Kernel and initramfs patches: Bluetooth, the SDIO host driver, brcmfmac for the BCM4329, Wi-Fi at boot |
| `drivers-wip/` | Audio drivers (CS42L63, k93-audio) and the NAND MTD driver |
| `nand-k93/` | NAND tools: read, program and back up, with the k93 geometry |
| `dts-k93ap.dts` | The device tree (generated from Cascadia's p105 tree by `mk_k93_dts.py`) |
| `sxmo/dash/` | The home screen |
| `sxmo/system/`, `sxmo/hooks/` | Session pieces: the button daemon (`volkeys`), the Home button, Wi-Fi backend, Sxmo hooks |
| `sxmo/apps/` | Jellyfin Quick Connect login, the jellyfin-mpv-shim 480p patch and mpv settings |
| `sxmo/tofi/` | The touch patch for tofi (the earlier menu) and its test tools |
| `boot-k93-pico.sh`, `bundle-k93.sh`, `k93-dfu-check.sh` | Booting |
| `adt_dump.py`, `adt_diff.py`, `kextract.py`, … | Reverse-engineering helpers (ADT, kernelcache, kexts) |
| `debug/`, `logs/`, `boot-logs/` | Trace builds, test scripts and logs from the bring-up |

## Two findings worth reading first

**The ADT GPIO encoding** is `(port << 8) | pin`, eight pins to a port, so
the Linux pin is `port * 8 + pin`. This was validated against four values
Cascadia already hard-codes (touch reset 21, touch CS 103, BT wake 9, UART
TX 40) before being applied to the k93.

**An upstream toolchain bug**, not a porting error: Cascadia's
`patch-ibec-autogo.py` links its trampoline with `-T <script>`, and on gcc-13
`arm-linux-gnueabihf` the ELF headers push `.text` 0x24 bytes past the
requested address, so the emitted `b.w` is silently wrong. It reproduces
with the unmodified script against Cascadia's own p105 image. The fix is
`-Wl,--section-start=.text=<addr>` instead of `-T` (`k93-fixed.py`).

## How this was made

The port was developed by the device's owner working with an AI coding
assistant (Anthropic's Claude), which wrote most of the code and notes. Every
step was run and checked on the real iPad: the notes record what was
measured, not what was assumed.

## Credits

* [Project Cascadia](https://github.com/rzxvx/Project-Cascadia): the A5 Linux
  port this builds on (kernel, device tree, SGX, NAND tools, the iBEC patch)
* [Sxmo](https://sxmo.org), [sway](https://swaywm.org), [foot](https://codeberg.org/dnkl/foot),
  [tofi](https://github.com/philj56/tofi)
* [tcell](https://github.com/gdamore/tcell), [vt10x](https://github.com/hinshun/vt10x),
  [creack/pty](https://github.com/creack/pty) for the home screen
* checkm8 and its Raspberry Pi Pico port, which makes booting without iOS
  possible
* The Apple Wiki, for the firmware keys

## Licence

**AGPL-3.0-or-later** by default ([`LICENSE`](LICENSE)): use it, change it
and share it, but anyone who distributes it, or runs a modified version for
others, must share their source under the same terms. Kernel code is
GPL-2.0, and the parts derived from Cascadia, Sxmo and others keep their
licences. [`LICENSING.md`](LICENSING.md) lists every exception.

Not affiliated with or endorsed by Apple. "iPad" is a trademark of Apple Inc.

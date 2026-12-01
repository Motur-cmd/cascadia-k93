# Roadmap: Linux on the iPad 2 (k93)

Where the port stands and what comes next. Details, evidence and dates for
every item are in [`K93-PORT-NOTES.md`](K93-PORT-NOTES.md); section names
below are its headings. Last updated 2026-12-01.

## Working today

| Area | State | Notes section |
|---|---|---|
| Boot | Pico checkm8 → patched iBSS → auto-go iBEC + bundle; iOS erased | "Step 1 done: Linux boots from the Pico", "clean20 booted from the NAND" |
| Root | UBIFS on the iPad's own NAND (k93-nand MTD driver, UBI); runs unplugged | "Step 5: UBI + UBIFS on the NAND", "clean20 booted from the NAND" |
| Display + GPU | apple_sgx KMS; Cascadia's Mesa SGX driver unchanged; sway on wlroots gles2 | "The GPU renders" |
| Desktop | k93-dash, a touch terminal UI (home screen, Jellyfin, Processes, Settings, Terminal, built-in keyboard) on Sxmo/sway | "The home screen: a terminal UI", "Terminal as a screen" |
| Touch, buttons | Z2 touchscreen; Home, Power, volume; side switch = rotation lock | "Buttons", "Sxmo trimmed" |
| Wi-Fi | BCM4329 over SDIO: joins at boot, 30-min soak clean, signal/bitrate reported, config root-only | "Wi-Fi connected", "clean18", "The -52 in the boot Wi-Fi log" |
| Bluetooth | BCM43291A0 on UART, real address from the DT; pairs with a phone | "Bluetooth", "Bluetooth, Networks, Timezone without a terminal" |
| Audio | CS42L63 codec: speaker, headphones with jack detect, microphone | "Audio", "Headphones and jack detect", "Mic works" |
| Power | bq27540 battery gauge, USB charger at 1 A, brightness | "Battery", "Charging verified" |
| Rotation | LIS331DLH accelerometer, iio-sensor-proxy, autorotate the right way up | "Portrait layout; Autorotate direction" |

Current bundle: **clean20**: the k93-nand MTD driver built in, `ubi.mtd=k93-nand`,
and an init that mounts `ubi0:rootfs` before falling back to NFS. Earlier
bundles (clean19: Wi-Fi signal and bitrate, a quiet boot Wi-Fi log) are kept
for rollback.

## Next

1. **Linux's own root on the NAND; iOS goes (decided 2026-11-30; done the same day).** Today
   `/` is NFS from raphael over USB, so the iPad must stay plugged in. The
   user does not want iOS, so the NAND becomes Linux's. Writing to the NAND
   *while keeping iOS* is not an option: iOS's FTL keeps one global map, Linux
   has only its read path (from iBEC), and a bad write would take iOS and the
   kDFU way in with it (Cascadia, docs/research/p105-nand.md). The order is
   set by one rule: **never lose the way in.**
   1. **Boot without iOS: checkm8 from a Raspberry Pi Pico** (checkm8-a5
      `8940.uf2`), then our iBSS + iBEC + bundle (`boot-k93-pico.sh`). Until
      this boots Linux, iOS stays. **Done 2026-11-30**: the Pico
      (8940.uf2) pwns DFU and clean19 boots into Sxmo with no iOS step.
   2. **Identify the k93's NAND**, read-only. **Done 2026-11-30**: PPN v1.0.6,
      one package per bus, 4 CAUs x 2048 blocks x 256 pages of 8 KB + 32
      (32 GiB); bus left in SDR; flash partition table read: blocks 0-15 are
      boot / Effaceable / NVRAM / firmware, 16-8191 iOS's FTL.
   3. **Back up what is unique to this iPad.** **Done 2026-11-30**: blocks
      0-15 of every CAU on both buses (258 MB), repeatable reads, two
      verified copies (raphael, workhorse). No full image of iOS's area: iOS
      is being discarded and restores from DFU.
   4. **A NAND driver for Linux.** **Done 2026-11-30**: erase / program read
      out of the k93's iBEC, tested from userspace (nandwr) on both buses and
      a full MLC block; then a kernel MTD driver, k93-nand (iOS's old area,
      16256 x 2 MiB, blocks 0-15 unmapped), built in from clean20.
   5. **UBI/UBIFS root.** **Done 2026-11-30**: iOS's area formatted (UBI on
      MLC declared as plain NAND, the user's choice; SLC the fallback), 30.8
      GiB UBIFS, the root copied over; clean20 boots from it, NFS the
      fallback. **The iPad runs untethered**: unplugged after boot, on
      battery, reached over Wi-Fi.
   Still open here: UBI fastmap (boot waits ~23 s for the UBI scan), NAND
   speed (~3 MB/s via UBIFS: multi-page reads, DMA), persistent bad-block
   marking.
   iOS can always come back: an iPad 2 restores to the still-signed iOS 9.3.5
   from DFU.
2. **Sleep.** `/sys/power/state` is empty: no suspend, the screen only turns
   off. Matters as soon as the iPad runs on battery (item 1). Sxmo's
   Auto-suspend is hidden until then.
3. **The sensors the ADT lists but Linux does not drive yet.** Found in the
   k93 ADT (2026-11-30); all have upstream Linux drivers or close relatives:

   | Sensor | Part | Bus, address | Interrupt | Linux driver to try |
   |---|---|---|---|---|
   | Ambient light | TSL2581 | i2c2 0x39 | GPIO 37 | `tsl2583` (TSL2580/2581/2583) |
   | Gyroscope | "ap3gdl" | i2c2 0x68 | GPIOs 33, 17 | `st_gyro` (ST L3G family; to confirm) |
   | Compass | AKM8975B | i2c1 0x0e | none | `ak8975` |
   | Proximity / grip | AD7147A | i2c1 0x2c | GPIO 32 | `ad714x` |

   The light sensor would bring back Sxmo's Adaptive Brightness, which is
   hidden today because no sensor was driven (not because there is none).
4. **Small loose ends**
   - Headphone volume level: not yet checked by ear.
   - Microphone gain: which register is the analog/digital gain is unknown.
   - Charging from a low battery, and a full discharge curve: not observed
     yet (the battery has stayed near full).
   - Bluetooth audio with real headphones: the PipeWire support is
     installed, not tried.
   - Screenshots: `grim` fails ("no supported format found", screencopy
     under the gles2 renderer).
   - tofi asserts on a non-XKB keymap when `wtype` types into it (wvkbd is
     fine).
   - Sxmo's Audio menu could become a Settings page like the rest.

## Shelved

- **A Pico boot dongle** (no raphael to boot): measured -- a minimal-initramfs
  XZ bundle is 8.2 MiB, so the chain fits a 16 MB RP2040 board; the open
  questions are the Pico firmware's source (needed to make it send our files)
  and whether checkm8 works through a hub (the user's USB-stick-on-the-dongle
  idea). See K93-PORT-NOTES.md, "Pico boot dongle, phase 1".

## Later

5. **Cameras.** The ADT has a front and a rear camera behind an ISP
   (`arm-io/isp`). No Linux driver exists for Apple's A5 ISP; this is new
   work, not a port.
6. **The SDIO read lag, root cause.** Wi-Fi works around it (0006: an F1
   double read, byte mode, skipping capabilities_ext). A real fix would let
   the workarounds go. See "Final phase TODO: root cause of the SDIO read lag".
7. **Upstream.** Offer the k93 patches (0003-0010), the device tree and the
   Sxmo integration to Project Cascadia.

## Fixed constraints

- **Every boot starts from DFU, with a cable.** Nothing on the iPad boots
  Linux by itself: each boot is checkm8 (the Pi Pico) or kDFU (from a
  jailbroken iOS, while iOS is there), then the boot chain over USB.
  (Corrected 2026-11-30: an earlier version said the A5 has no public
  boot-ROM exploit. It has one, checkm8-a5, which needs a Pico or an Arduino
  with a USB host shield to drive.) The Settings app's Restart button warns
  that a restart needs this again.
- **512 MB of RAM** (461 MB usable): heavy apps such as a full web browser
  are out of reach.

# Cascadia k93 (iPad2,1) port - gate 2 result

Both iBECs are iBoot-2261.30.37, same iOS 8.4.1 / 12H321 build train.

## auto-go constants: p105 (reference) -> k93 (this device)

| constant        | p105        | k93         | how derived |
|-----------------|-------------|-------------|-------------|
| IBOOT_BASE      | 0x9FF00000  | 0x9FF00000  | computed from header |
| HOOK_OFF        | 0x2384C     | 0x2366C     | HOOK_ORIG pattern, unique in image |
| HOOK_ORIG       | 1a480121    | 1a480121    | unchanged |
| TRAMPOLINE_OFF  | 0x43E0E     | 0x45C72     | 912-byte zero cave at 0x45C71 |
| CACHE_FLUSH     | 0x9FF2134C  | 0x9FF20F84  | unique structural match; 4/4 blx helpers, 3 identical |
| DONE_FLAG       | 0x9FF48BB0  | 0x9FF4B2B0  | literal at 0x236D8; past image end |
| USB_CONTINUE    | 0x9FF201A4  | 0x9FF200E0  | b.w at hook site |

## toolchain note
patch-ibec-autogo.py links with -T script; on gcc-13 arm-linux-gnueabihf the
ELF headers push .text +0x24 past the requested address, so the emitted b.w
is wrong. Reproduced on the UNMODIFIED script against the p105 reference.
Fix: replace -T with -Wl,--section-start=.text=<addr>. See p105-fixed.py / k93-fixed.py.

## status
Patch builds and passes verify_patch() (capstone) for k93. NOT yet proven on
hardware - needs Pi Pico for checkm8 delivery.

## Device tree (2026-11-02)

DeviceTree.k93ap.img3 from the iPad2,1 IPSW, decrypted with wiki keys
IV 5bffad9ad82108c5ae3d38150dc56aea / Key 12433a4c85ec...9fda -> work/adt-k93ap.bin
(p105 equivalent: IV c9c12cfe3a16823f1d678775c7aedc88 / Key 050f2457... -> work/adt-p105ap.bin)

### ADT structural diff (generated from both, apples to apples)
p105 = 24 nodes, k93 = 35 nodes.

k93-only: displayport@9700000, tv_out@9400000, rgbout@a200000,
highland_park@b020000, i2s2/i2s3 (+audio2/audio3), sdio@0, uart0/iap

p105-only: uart0/debug_console   <-- see caveat below

Shared-node deltas:

| node / property           | p105                    | k93                       |
|---------------------------|-------------------------|---------------------------|
| touchscreen@0 interrupts  | 22 0                    | 21 0                      |
| mipi_dsim sac-version     | 2                       | 1                         |
| clcd dma-channels[0]      | 0x29                    | 0x2b                      |
| otgphyctrl phy-version    | 4                       | (absent)                  |
| otgphyctrl uotgtune1 d/h  | 1353 / 1359             | 841 / 847                 |
| otgphyctrl uotgtune2 d/h  | 12275 / 28147           | 3859 / 3795               |
| usb_ehci reg              | 1 range                 | 2 ranges (+0x600000 0x10000) |
| usb_ehci publish-criteria | 12                      | 4                         |
| pmgr dvb-* timeouts       | absent                  | present                   |

DSI/panel nodes are otherwise IDENTICAL (same reg, irq 41, 4 lanes,
compatible lcd,pinot) -- display bring-up should be structurally the same.

### KEY FINDING: the generator is not the port

repo/dts/p105ap.dts is 65 nodes but only 4 of them come from adt_to_dts.py.
It is HAND-AUTHORED Linux bindings (display-controller@, dsi@, the i2c pmu
tree, gpio-keys, reserved-memory, ...) that merely *use* ADT-derived
reg/interrupt values. So porting means adapting that hand-written file, not
re-running the converter. Most reg/interrupt values are identical across the
two boards, so the template transfers well.

### First cut

mk_k93_dts.py (all substitutions asserted) -> dts-k93ap.dts, compiles clean
with dtc, no warnings (10671 bytes vs p105 10691). Six changes: header,
root compatible (k93ap + s5l8940x, 8942 dropped), model, touch irq-gpios 22->21.

### Open / unverified

- touch reset-gpios and cs-gpios are carried over from p105 and are NOT
  verified. adt_to_dts.py drops the ADT function-reset / function-enable_cs
  properties even with --full; they must be parsed out of adt-k93ap.bin directly.
- TRAP: <22> also appears as the uart1 interrupt in p105ap.dts. Do NOT
  blanket-replace 22 with 21.
- sac-version, the USB PHY tuning values and the pmgr deltas are not
  represented in the hand-written dts at all. The USB PHY delta matters --
  CDC ECM over USB is the bring-up lifeline.
- CAVEAT on serial: the p105 ADT declares uart0/debug_console; k93 declares
  uart0/iap instead. The earlier assumption that the 30-pin dock gives an
  easy serial console is weaker than stated and needs verification.

## Raw ADT sweep (2026-11-02, session 2)

Tools written: adt_dump.py (raw ADT property dump) and adt_diff.py (raw
property-for-property board diff). Both live in ~/cascadia/. The converted-dts
diff was NOT enough -- adt_to_dts.py filters exactly the function-* properties
a hand-written board dts is derived from.

Raw node counts: p105 = 100, k93 = 93 (the converted trees showed 24 / 35).

### GPIO decode rule, validated before use

ADT encodes a GPIO as (port << 8) | pin, 8 pins per port -> linux pin
port*8 + pin. Confirmed against FOUR values upstream already hard-codes:

    p105 touch function-reset     0x0205 -> 21   == upstream reset-gpios 21
    p105 touch function-enable_cs 0x0c07 -> 103  == upstream cs-gpios 103
    p105 bt    function-bt_wake   0x0101 ->  9   == upstream device-wakeup 9
    p105 uart1 function-tx        0x0500 -> 40   == upstream comment "TX 40"

Only then applied to k93.

### UART topology is DIFFERENT, and this matters

    p105: uart0 debug-console(21)  uart1 bluetooth(22)  uart2 iap(23)
          uart3 wlan-debug(24)     uart5 gas-gauge(26)
    k93 : uart0 iap(21)            uart3 bluetooth(24)  uart5 gas-gauge(26)

k93 HAS NO uart1 and NO uart2. Upstream's console/BT port serial@2600000
does not exist on this board; iBoot never gates its clock. Bluetooth moved
to uart3 @ 0x2800000 irq 24, pins from ADT function-tx 0x0603 / function-rts
0x0605 -> TX 51, RX 52, RTS 53, CTS 54 (p105 used 40..43).

Note upstream does NOT use a serial console at all: p105ap.dts line 57 says
console=tty0 on-glass only, "Do NOT set stdout-path to serial0". So the
missing uart1 is survivable. k93 also has no debug-console node at all --
its uart0 is the dock iAP port.

### Wi-Fi: different TRANSPORT, not a different pin

    p105: /arm-io/usb-complex/usb-ehci/wlan   (USB/HSIC, hsic-port-errata)
    k93 : /arm-io/sdio                        (SDIO 4-bit, 51.3 MHz,
                                               reset on PMU gpio 3)

None of the p105 Wi-Fi bring-up transfers. k93 needs an SDIO host driver
plus brcmfmac over SDIO.

### Touch deltas

    interrupts            22 -> 21        (GPIO line; unrelated to AIC 21)
    function-reset        0x0205 -> 0x1105   pin  21 -> 141
    function-enable_cs    0x0c07 -> 0x1307   pin 103 -> 159
    function-enable_download  (k93 only) 0x1104 -> pin 140
    regulators            p105 has power_ana + power_ldo; k93 has ONLY
                          power_ldo (0x200) -> no hv-supply on k93
    clock                 p105 gates via PWM/Cmwp ("pwmC"); k93 via GPIO.
                          k93 has NO /arm-io/pwm node at all, so the whole
                          &touchclk Cmwp story does not apply.
    compatible            "multi-touch,p105" -> "multi-touch,k94"

### Bluetooth deltas

    bt_reset   -> PMU gpio 2 on both boards
    bt_wake    0x0101 (pin 9) -> 0x0007 (pin 7)
    chip       UNVERIFIED. Both ADTs say "bluetooth,n88" with identical
               vendor 0x5ac / product 0x129f -- Apple's generic binding,
               naming no chip. Upstream hard-codes brcm,bcm4334-bt for the
               mini; iPad 2 is NOT a 4334. Left as a TODO in the dts.

### Current state of dts-k93ap.dts

mk_k93_dts.py applies 11 asserted substitutions -> compiles clean under dtc
(exit 0, no warnings). Round-tripped dtb -> dts and verified: model, alias
serial1 -> serial@2800000, uart3 irq 0x18, pins gpio51-54, reset-gpios 0x8d
(141), cs-gpios 0x9f (159), irq-gpios 0x15 (21), device-wakeup 0x07, and no
serial@2600000 anywhere.

### Still open

- Wi-Fi/SDIO not modelled at all (biggest remaining gap).
- BT chip part number unverified.
- Touch clock path (GPIO vs Cmwp) unresolved.
- Touch hv-supply removal unvalidated against the z2 driver.
- Two reset-gpios = <&gpio 5 1> remain at dts lines ~971/982, carried over
  from p105 and NOT checked against the k93 ADT.
- Touchscreen orientation/corner calibration is p105's (logs/z2-corners.txt);
  k93 is a 9.7" panel, so inverted-y and the corner values need redoing.
- Nothing has run on hardware. dtc compiling is not evidence of booting.

## Wi-Fi / SDIO + radio identification (2026-11-02, session 3)

### Radio part number: SETTLED, with a validated control

/device-tree/product carries a `wifi-chipset` property:

    k93  wifi-chipset = "43291"   -> BCM4329 family
    p105 wifi-chipset = "4334"    -> BCM4334

The p105 value is the control: upstream independently hard-codes
`brcm,bcm4334-bt` for the mini, which is exactly what this field reports.
That is what makes reading the field this way trustworthy rather than a guess.

Consequences:
- Wi-Fi is a BCM4329 over SDIO -> brcmfmac + brcmfmac4329-sdio.bin.
- Bluetooth is the SAME combo part, so the earlier "BT chip unverified"
  TODO is now resolved: brcm,bcm4329-bt, not brcm,bcm4334-bt.

Note the uart bluetooth node's own compatible ("bluetooth,n88", identical
vendor 0x5ac / product 0x129f on BOTH boards) names no chip at all -- it is
Apple's generic binding and is useless for identification. /product is the
property that actually distinguishes the boards.

### SDIO controller (new node, no p105 counterpart)

ADT /arm-io/sdio:
    reg                 <0x0 0x1000>   bus-local; arm-io ranges
                        <0x0 0x30000000 0x10000000> -> 0x30000000 absolute
    interrupts          39 (AIC)
    clock-gates         0x38
    clock-ids           287
    sdio.card.width     4
    sdio.card.clock-rate 51300000 (51.3 MHz)
    sdio.card.speed-mode 0x11
    function-device_reset -> PMU gpio 3
    (no child nodes -- the radio itself is not described in the ADT)

Added to dts-k93ap.dts as `sdio: mmc@0` with a `wifi@1` child, carrying
#address-cells/#size-cells so dtc is clean.

### THE HONEST LIMIT ON THIS

status = "disabled", deliberately. There is NO Linux driver for this
controller -- Cascadia has no s5l8940x SDHCI driver. The node describes the
hardware correctly and nothing will bind to it until that driver is written.
Writing the host driver is the actual Wi-Fi work; this node is only the
description that driver will consume. Do not read "SDIO node added" as
"Wi-Fi ported".

### Tooling bug found and fixed

adt_dump.py rendered any 4-byte scalar whose bytes were ASCII-printable as a
string: interrupts 39 (0x27 00 00 00) printed as "'", and clock-gates 0x38
printed as "8". Both were wrong in the earlier session-2 dump. Fixed by
decoding len==4 as u32 before attempting a string. Values above are post-fix.

### Build state

mk_k93_dts.py now applies 12 asserted substitutions.
dtc warning count: p105ap.dts = 0, dts-k93ap.dts = 0 (parity with upstream).
Round-tripped dtb -> dts and confirmed mmc@0, interrupts 0x27, bus-width 4,
max-frequency 0x30ec6a0, brcm,bcm4329-fmac, reset-gpios <&pmu 3 0>,
and brcm,bcm4329-bt on the uart3 child.

## SDIO host driver: investigation result (2026-11-02, session 4)

**Conclusion up front: the SDIO host driver cannot be responsibly written
from anything currently available. The register interface is not derivable
from any source we have.** Writing one now would mean inventing offsets.

### Why: SDIO is behind the IOP, not a directly-programmed SDHCI block

From the decrypted 12H321 k93 kernelcache (decrypted with the published
Kernelcache key, LZSS-decompressed, **adler32 verified bit-exact**):

    IOClass          AppleIOPSDIO
    IONameMatch      sdio,s5l8920x          <- binds the A4 compatible,
                                               so the block is unchanged
                                               from S5L8920X
    IOProviderClass  AppleARMIODevice
    OSBundleLibraries  com.apple.driver.IOSlaveProcessor
                       com.apple.iokit.IOSDIOFamily
                       com.apple.driver.AppleARMPlatform

Plus the classes AppleIOPSDIOEndpoint and AppleIOPSDIOMessage.

"IOSlaveProcessor" is Apple's I/O coprocessor framework. iOS does not
program an SD host controller from the ARM core at all -- it posts messages
to an IOP endpoint, and the actual register work happens inside the IOP's
own firmware.

### Why the h2fmi trick does not rescue it

Cascadia's NAND driver works because iBEC drives the FMI directly and its
disassembly carries full symbols. mtd-apple-h2fmi.c says so outright:
"Every register use and every command sequence here comes from iBEC's own
disassembly (H2fmi.c, H2fmi_ppn.c, fmiss_ppn.c)".

That asymmetry does not hold for SDIO. String counts, with FMI as control:

    iBEC  : FMI 117 (incl. source names H2fmi.c, H2fmi_boot.c)   SDIO 1
    iBoot : FMI  85                                              SDIO 1

The single SDIO hit in each is the ADT node name "arm-io/sdio". The
bootloader drives NAND because it must boot from it; it never touches SDIO
because it never needs Wi-Fi. There is no direct-register SDIO code to port.

openiBoot was also checked (plat-s5l8920): it has h2fmi.c but NO sdio.c,
sdhci.c or mmc.c. Dead end as well.

### The IOP itself

ADT /arm-io/iop, now added to dts-k93ap.dts as `iop: coprocessor@f300000`
(status = "disabled" -- it is documentation, nothing drives it):

    compatible            "iop,s5l8940x"
    reg                   0xf300000 size 0x1000  (-> 0x3f300000 absolute)
    interrupts            2 (AIC)
    clock-gates           0x56      power-gates 0x56     clock-ids 299
    iop-version           1
    function-doorbell     AIC "IPID" 3
    function-nmi          AIC "IPID" 0x10002
    function-device_reset phandle 0x10000000 "ARST" 22

Note AppleIOPFMI also exists, i.e. iOS drives NAND through the IOP too --
and Cascadia still bypassed it successfully. So the IOP is an offload path
for iOS, not necessarily the only way to the hardware. But for SDIO we have
no evidence of what the direct path looks like.

### Realistic options, in order of cost

1. **Skip Wi-Fi.** USB CDC ECM over the dock already gives networking on the
   upstream bring-up. For a wall-dashboard/kiosk end state this may simply
   be enough, and it costs nothing.
2. **Probe the hardware once Linux boots.** With the kernel up and
   0x30000000 mapped, the register block can be explored empirically from
   userspace. Needs the RP2040 and a working boot first -- so this is gated
   on bring-up, not on more static analysis.
3. **Implement the IOP path** -- an IOP/slave-processor mailbox driver, the
   SDIO endpoint message protocol, and Apple's IOP firmware extracted from
   the user's own IPSW. There is precedent for the firmware-extraction half
   (scripts/extract-sgx-firmware.py pulls the SGX microkernel the same way),
   but this is a project on the scale of their GPU work, not a driver.

### What was NOT done, deliberately

No SDHCI glue driver was written. Apple's block is not SDHCI-compliant as
far as anything here shows, no register map exists in any available source,
and a plausible-looking driver with invented offsets would be worse than
nothing -- it would look reviewable while being fiction.

## Option 3, phase 1: the IOP route is viable (2026-11-02, session 5)

Reconnaissance done. The SDIO driver stops being blocked, because it turns out
**we never needed the SDHCI register map at all** -- the IOP firmware owns the
hardware, and the firmware is extractable from the user's own IPSW.

### The whole stack is in the kernelcache

kextract.py (new) parses __PRELINK_INFO and carves any prelinked kext. 170
bundles; the relevant ones:

    com.apple.driver.IOP_s5l8940xiop_firmware   163840   <- THE FIRMWARE
    com.apple.driver.AppleA5IOP                  12288
    com.apple.driver.EmbeddedIOP                 32768
    com.apple.driver.IOSlaveProcessor            16384
    com.apple.driver.AppleIOPSDIO                28672
    com.apple.iokit.IOSDIOFamily                 73728
    com.apple.driver.IOP_s5l8940xae2_firmware   409600   (audio IOP, not ours)

Note __PRELINK_INFO is NOT a plain plist: no <?xml?> prolog, no <plist>
wrapper, and it uses Apple's compressed form where repeated values are
written once with ID= and afterwards as IDREF=, with hex integers. plistlib
cannot read it; kextract.py interprets it with ElementTree instead.

### The firmware

__DATA,fwFirmwareImage inside IOP_s5l8940xiop_firmware:

    size    147456
    sha256  d860902f8be4d9576f8e30abef0fb3c8eb5922061f8a598bb57af7740892951f
    header  0e0000ea  = b 0x40, then 7x ldr pc,[pc,#0x18]
            -- a raw 32-bit ARM exception vector table, bare metal
    banner  "EmbeddedIOP for s5l8940xiop, Copyright 2007-2014, Apple Inc."
            "RELEASE"  "iBoot-2261.30.37"

So the IOP firmware is built from the SAME iBoot source tree as everything
else, and is a small ARM RTOS. One image serves both peripherals -- it carries
function_fmi (NAND, source path apps/EmbeddedIOP/function_fmi/iop_fmi.c),
function_buffer, and the SDIO routines: iopsdio_transferSDIOData,
iopsdio_read_packet, iopsdio_read_packet1/2.

extract-iop-firmware.py (new) reproduces it from a bare IPSW end to end --
IMG3 decrypt, XNU LZSS (adler32 checked), kext carve, section extract, then
size + sha256 + reset-vector check, refusing anything else. It is the IOP
counterpart of upstream scripts/extract-sgx-firmware.py, and like that one it
carries no Apple bytes itself.

### Why this changes the problem

Earlier conclusion was "no register map exists, so no driver". That still
holds for a *direct* SDHCI driver -- and it no longer matters. The host never
programs the SD host controller. It:

    1. places the firmware image in memory
    2. releases the IOP from reset
    3. rings a doorbell and exchanges messages with an SDIO endpoint

The hard hardware work (SDHCI register sequencing, CMD53 glomming, checksums)
is already written, by Apple, inside the firmware we can now extract.

### What is still unknown -- this IS the remaining work

1. IOP boot sequence: where the image is loaded (physical address), how reset
   is released, what handshake says "running". Lives in AppleA5IOP (12 KB,
   /SourceCache/AppleA5IOP/AppleA5IOP-15/AppleA5IOP.cpp) and EmbeddedIOP.
2. Mailbox/doorbell register layout at 0x3f300000 (ADT /arm-io/iop reg
   0xf300000 size 0x1000, interrupts 2, function-doorbell AIC "IPID" 3,
   function-nmi AIC "IPID" 0x10002).
3. The message format: AppleIOPSDIOMessage / AppleIOPSDIOEndpoint.
4. Then a Linux driver: an IOP/mailbox driver + an SDIO host that speaks it,
   presenting a normal mmc_host so brcmfmac binds on top unchanged.

Items 1-3 are ARM Thumb disassembly of three small kexts (12 KB + 32 KB +
28 KB). Bounded, and all three are already carved into work/kexts/.

### Caveat worth keeping in view

Nothing here has run. The firmware is identified and extractable, the
protocol is not yet understood, and no Linux code exists. This phase moved
the project from "blocked, no path" to "unblocked, path known, work scoped".

## Kernel build for k93 (2026-11-02, session 6)

Build host is splinter (4 cores). The local WSL box is far faster but its sudo
password is unknown, and splinter already has the toolchain, the repo, the
venv and both IPSWs.

### Done

- Linux 6.12.0 fetched (upstream pins it hard: their glue applies by anchor
  matching and a missed anchor is skipped, not reported).
- Alpine armhf minirootfs built, 7.4M tree -> 3.3M cpio.gz.
- **add-apk-packages.sh de-Dockered.** Upstream runs apk-unpack.py inside the
  build image only to get python3, readelf and a network in one place --
  nothing target-arch is ever executed there. splinter has all three, and
  installing Docker on a k3s control-plane node to get a container we do not
  need is not worth the risk. patch_apk_native.py rewrites the docker
  invocation to call apk-unpack.py directly. Result: 154 ARM binaries
  installed, all shared-library deps satisfied -- so nfs-utils, iw,
  wpa_supplicant, bluez, alsa-utils and the rest are in the image after all.
- config/k93ap.config generated from p105ap.config by mk_k93_config.py
  (asserted substitutions). Passes upstream's self-contradiction check.
- dts-k93ap.dts installed as repo dts/k93ap.dts.
- scripts/build-kernel.sh parameterised by BOARD (defaults to p105ap, so an
  unset environment still builds exactly what upstream builds).
- Verified post-olddefconfig: CONFIG_MMC=y, CONFIG_MMC_BLOCK=y,
  CONFIG_BRCMFMAC_SDIO=y, CONFIG_BRCMFMAC_USB unset.

### THE TRAP: the framebuffer is hardcoded to p105 and cannot be overridden

This is the most important finding of the audit and it would have cost days.

  patches/files/arch/arm/mach-apple/apple.c:56-61   P105_FB_PHYS 0x9f6fc000,
                                                    P105_FB_STRIDE 3072
  patches/files/arch/arm/mach-apple/p105_fb_dbg.c:20-24  same address again,
                                                    plus WIDTH 768 HEIGHT 1024

  apple.c:286-291  p105_fb_section():
      if (phys < 0x9f000000 || phys >= 0x9ff00000) phys = P105_FB_PHYS;
    -- the clamp window is p105's DRAM top. A k93 address outside it is
    SILENTLY replaced with p105's. There is no error path.
  apple.c:313-314, p105_fb_dbg.c:126-127
    -- the globals are re-assigned to the p105 constants unconditionally at
    map_io and at every _clear(), so even a DT-supplied value cannot survive.
  apple.c:297-299  memblock_remove(phys, 0x9f6fc000 - phys)
    -- a no-op that removes nothing if k93 RAM does not cover that range, with
    no warning, after which every fb_dbg write lands on live RAM or MMIO.

k93 geometry differs too: p105 is 768x1024 portrait with stride 3072; k93 is
1024x768 with stride 4096. The address itself is set by iBoot at runtime and
is ZERO in the static ADT ("patch them at boot from live iBoot state"), so the
real k93 value cannot be derived statically -- it needs a first boot to
observe. Until then this code must be treated as known-wrong for k93.

### Other checks that prove less than they appear to

- build-kernel.sh:179-185 gates the build on the debug stamps irq_rearm,
  pre_spawn, umt_go, aic1q34, irq_try appearing in vmlinux. Those are string
  literals inside CONFIG_ARCH_APPLE_S5L blocks and are present on a k93 build
  regardless of whether anything board-specific is right.
- build-kernel.sh:141-157 reports Wi-Fi/GPU/audio symbols as notes, not
  failures, and explicitly "ok"s CONFIG_USB_EHCI_HCD_PLATFORM and
  CONFIG_BRCMFMAC_USB -- the wrong transport for k93. Our build duly prints
  "note: CONFIG_BRCMFMAC_USB did not survive -- no Wi-Fi", which is correct
  behaviour on our part and a misleading message.

These were left alone deliberately. They are honest-but-weak; faking them
green would be worse.

### Known board-specific work still outstanding

- apple-z2.c:651-653 makes the touch clock MANDATORY (devm_clk_get, returns
  PTR_ERR). k93 has no /arm-io/pwm and so no Cmwp clock -- the probe will fail
  loudly. Must be made optional for k93. (Loud failure = the good kind.)
- s5l-audio.c:684 binds "apple,s5l8942x-audio" only -- will never probe on an
  8940x node. k93 also has a single mono speaker, not p105's two CS35L19s.
- hci_bcm carries BDADDR_BCM4334B1_APPLE and the brcm/BCM4334B0.hcd patchram;
  k93 is a BCM4329 and needs its own.
- clk-s5l8940x-pmgr.c PMGR_PWM_CLK is dead code on k93 (no pwm node).
- pinctrl-s5l8940x-gpio.c:603-611 unconditionally writes NPL mode, justified
  by a statement about P105's ADT. Unverified for k93.
- The whole USB/HSIC brcmfmac path (BRCM_USB_4334_HSIC_DEVICE_ID 0xbd1a,
  HOST_READY gpios, TRX+NVRAM append) is inert rather than harmful on k93.
- attic/apply-p105-boot-hacks.py is DEAD CODE, already replaced by
  patches/tree/0001-cascadia.patch applied via apply-kernel-edits.sh, which
  fails loudly. Do not revive it.

### Also outstanding: the top-level driver

`cascadia` hardcodes dtb/p105ap.dtb in five places (lines 198, 243, 247,
252-256, 465-468), and build-staging-bundle.sh and dropbear-hostkey.py name
p105ap too. Only scripts/build-kernel.sh has been parameterised so far.

## The k93 bundle BUILDS (2026-11-02, session 7)

    zImage              26,817,024
    zImage-dtb          26,828,112   (zImage + dtb/k93ap.dtb, 11088)
    linux-boot.bin           1,932   (the loader)
    staging-bundle.bin  26,860,880   sha256 0f3ac68ff4569796...

Kernel build reports:
    ok: irq_rearm pre_spawn umt_go aic1q34 irq_try (no rest_clone)
    ==> Done
(those stamps prove little on k93 -- see the session-6 notes -- but the build
itself completed with no errors.)

### Verified by inspection, not by trusting the build

    CONFIG_INITRAMFS_SOURCE=.../build/initramfs-root   initramfs embedded
    zImage-dtb contains "apple,k93ap" and "Apple iPad 2 (iPad2,1)"
    vmlinux has brcmf_sdio_buscoreprep / brcmf_sdio_bus_reset
    brcmfmac DOES support the BCM4329 over SDIO:
        sdio.c:608   BRCMF_FW_DEF(4329, "brcmfmac4329-sdio")
        sdio.c:640   BRCMF_FW_ENTRY(BRCM_CC_4329_CHIP_ID, 0xFFFFFFFF, 4329)
        sdio.c:4303  case SDIO_DEVICE_ID_BROADCOM_4329
    So once an SDIO host driver exists, brcmfmac binds unchanged and asks for
    brcm/brcmfmac4329-sdio.bin -- which comes out of the user's own IPSW
    rootfs, the way upstream extracts the 4334's.

### Build hosts: splinter is not one

    splinter  AMD A6-5200 APU, 4 cores   2013 Jaguar netbook part.
              1321 objects in 15m16s -> ~80 min for a full build.
    leo       i5-8400 6c/6t, gcc 15.2    usable, but gcc 15 predates nothing
                                         and Linux 6.12 predates IT.
    shredder  i9-14900K, 24 threads in WSL, gcc 13.3   <- USE THIS
              full clean build in well under 10 minutes.

shredder needs `sudo apt-get install gcc-arm-linux-gnueabihf flex bison
libssl-dev libelf-dev bc cpio kmod device-tree-compiler build-essential`
(its WSL sudo password is not the lab password, so a human has to run it).
Note build-essential: `make` is not installed by default on the turtles either.

### Our bundle is 26 MB; upstream's is 11 MB

Because our initramfs carries the full Alpine package set (34 MB tree:
nfs-utils, iw, wpa_supplicant, bluez, alsa-utils, dropbear...). Upstream's
docs describe an 11 MB staging-bundle. 26 MB still fits 512 MB RAM with room
to spare and the auto-go hook keys on a short packet rather than a size, so it
should be fine -- but it is untested, the upload over USB will take longer,
and if the first boot misbehaves this is a variable worth eliminating
(FORCE_MINIMAL=1 scripts/build-initramfs.sh gives a busybox-only tree).

### Two self-inflicted lessons worth keeping

1. `pgrep -f "rsync.*cascadia"` in a waiter matches the WAITER'S OWN command
   line, so the until-loop never exits and whatever it was gating never runs.
   Cost ~10 minutes of believing a build was progressing when it had not
   started. Use a bracket class -- `build-kernel[.]sh` -- in any pgrep pattern
   that could match its own invocation.
2. Shell variables are stripped travelling through
   `wsl -- bash -lc "ssh host \"... \$VAR ...\""`. Several checks printed a
   cheerful "ok:" for an empty string. Use literal values in remote commands,
   or ship a script file.

### What this does NOT mean

The bundle has never run on hardware. The framebuffer address is still p105's
and still cannot be overridden (session-6 notes), the touch clock is still
mandatory in apple-z2.c and k93 has no pwm node, the audio compatible is still
8942x-only, and there is no SDIO host driver at all. A clean build is a
necessary condition, not evidence of a boot.

## Firmware extraction (2026-11-02, session 9)

All of k93's Wi-Fi, Bluetooth and touch firmware is now extractable from the
user's own IPSW, reproducibly, by `extract-k93-firmware.sh`.

### Finding the paths at all

Upstream's `rootfs-extract.py` can only fetch a path you already know, and
p105's paths are the BCM4334's. So `rootfs-ls.py` (new) walks the HFS+ catalog
B-tree and reconstructs every full path -- 77859 catalog entries -- reusing
upstream's Encrcdsa/UDIF/HFS+ implementation and adding only the traversal.

That gave:

    /usr/share/firmware/wifi/4329c0/second.bin
    /usr/share/firmware/wifi/4329c0/second.txt
    /usr/share/firmware/multitouch/K93.mtprops

Apple names the board module in both the Wi-Fi path and the Bluetooth
patchram. p105's module is "Borg" (wifi/4334b1/borg.trx, "BCM4334B1 ... Borg
TDK"); k93's is **"Second"** -- hence second.bin/second.txt and
"BCM43291A0 37.4 MHz Class 1.5 Olympic Second Module". Knowing that pattern is
what made the Bluetooth extraction a one-liner instead of a hunt.

### What came out, and how it was verified

| file | bytes | what proves it |
|---|---|---|
| brcmfmac4329-sdio.bin | 282847 | its own version string |
| brcmfmac4329-sdio.txt |    890 | vendid=0x14e4, devid=0x432e |
| BCM43291A0.hcd        |  17062 | 4 identical copies in BlueTool |
| K93.mtprops           |  70355 | named for the board |

The Wi-Fi firmware states what it is:

    4329c0/sdio-ag-cdc-full11n-reclaim-roml-idsup-nocis-wme-memredux24-pno-
    aoe-pktfilter-minioctl-sec-wapi-keepalive-ndoe-pf2
    Version: 4.221.139.0  CRC: 51c00fda  Date: Tue 2014-03-18  FWID 01-acd1935f

Two things in that string matter beyond identification: **sdio** confirms the
transport independently of everything else we concluded, and **cdc** is the
BCDC protocol, which is exactly the CONFIG_BRCMFMAC_PROTO_BCDC=y the kernel
config already carries. The NVRAM is plain key=value text, so it needs no
TRX+NVRAM append of the kind upstream does for the USB/HSIC 4334.

So the Wi-Fi firmware side is DONE. What remains for Wi-Fi is only the SDIO
host controller driver.

### The Bluetooth patchram will not load as-is

`btbcm` picks its firmware filename from the subversion the chip reports over
HCI. Linux 6.12's table (drivers/bluetooth/btbcm.c:519) contains exactly one
4329:

    { 0x4217, "BCM4329B1" },   /* 002.002.023 */

Ours is a **BCM43291A0 at 003.001.013** (from the patchram's own name,
BCM43291A0_003.001.013.0220.0221_2ND_052512.hcd). Decoding the subver format
from the table's own comments -- major<<13 | minor<<8 | build, confirmed
against 0x410d = 002.001.013 and 0x4103 = 002.001.003 -- 003.001.013 encodes
as **0x610d**, which is not in the table.

So btbcm will not recognise this part and will skip patchram loading, quietly.
A table entry has to be added. The filename installed (BCM43291A0.hcd) is
therefore PROVISIONAL: the real name is whatever we add for the subversion the
chip actually reports, and the pre-patch subversion can only be read off the
device. First boot should capture it.

### Installed and embedded

Into build/initramfs-root/lib/firmware/: brcm/brcmfmac4329-sdio.{bin,txt},
brcm/BCM43291A0.hcd, K93.mtprops. An incremental rebuild embedded them --
zImage 26,817,024 -> 27,070,976 (+253,952 compressed) -- and the bundle is
now 27,114,832 bytes.

### Note on the touch firmware

K93.mtprops is extracted and installed, but apple-z2 still fails probe on k93
for an unrelated reason (it makes the Cmwp clock mandatory and k93 has no pwm
node). Having the firmware does not change that; the driver fix is separate.

## Queue worked to completion (2026-11-02, session 10)

`fix_k93_drivers.py` applies three fixes by asserted substitution. All three
are ADDITIVE and must not change p105's behaviour -- upstream has to keep
building and behaving identically or this fork becomes a dead end.

### 1. apple-z2: the touch clock is now optional

    hxt->clk = devm_clk_get(&spi->dev, NULL);        ->  devm_clk_get_optional

p105 gates the digitizer clock through the PWM/Cmwp block; k93 has no
/arm-io/pwm node, so devm_clk_get() returned -ENOENT and failed the probe
outright. Optional returns NULL there, and clk_prepare_enable(NULL) /
clk_disable_unprepare(NULL) are documented no-ops, so neither call site
(apple-z2.c:349, :373) needs a guard. p105 still finds its clock.

### 2. s5l-audio: also binds apple,s5l8940x-audio

The of_match_table listed only apple,s5l8942x-audio, so the driver could
never probe on an iPad 2. One added entry; p105 still matches its own first.

### 3. btbcm: a subversion entry for the BCM43291A0

patches/tree/0003-k93-btbcm.patch, applied by apply-kernel-edits.sh (git
apply, so it fails loudly if the pinned kernel ever drifts).

    { 0x610d, "BCM43291A0"  },	/* 003.001.013 */

**This is a hypothesis, not a measurement**, and the patch says so inline.
The chip's PRE-patch subversion has not been read off hardware. If 0x610d is
wrong, btbcm reports an unknown device and skips the patchram -- exactly what
it does today -- so the entry cannot make things worse. First boot should
capture the real value from dmesg.

### A mistake worth recording

Generating 0003 the first time produced a 2411-byte patch that duplicated
upstream's own btbcm hunks, because `git diff` saw a tree with
0001-cascadia.patch already applied. Reverting just btbcm.c then left the
tree in a MIXED state -- 0001 applied to every file except that one -- and
the next build failed with "0001-cascadia.patch does not apply" across a
dozen files, which looks like patch rot and is not. Fix: `git checkout -- .`
in the kernel tree to return every tracked file to pristine, and let the
build re-apply all three patches from scratch. The regenerated patch is 1043
bytes and one hunk.

Lesson: never revert a single file out of a patched tree. Revert all of it.

### Verified after a clean rebuild

    build/linux/drivers/bluetooth/btbcm.c:527   { 0x610d, "BCM43291A0" }
    build/linux/drivers/input/touchscreen/apple-z2.c:656  devm_clk_get_optional
    build/linux/sound/soc/apple/s5l-audio.c:688  apple,s5l8940x-audio
    vmlinux contains BCM43291A0 and apple,s5l8940x-audio

### 4. Two bundles now exist

    staging-bundle-full.bin  27,110,736  sha256 f84ee0d7dfa7f8ea...
    staging-bundle-min.bin   12,459,344  sha256 36b4cae3fa0b9daf...

The minimal one embeds a busybox-only initramfs (1.2 MB tree, 660 KB cpio)
built by FORCE_MINIMAL=1 scripts/build-initramfs.sh, which needs
build/out/busybox-armhf fetched from busybox.net (1152216 bytes, static ARM,
26 applets) -- the script prints the exact curl line.

Note the floor: even with a 660 KB initramfs the bundle is still 12.5 MB,
because multi_v7_defconfig itself is large. So the full bundle's 27 MB is
about 14 MB of kernel and 13 MB of rootfs, and "make it small" has a hard
floor well above upstream's documented 11 MB unless the defconfig is trimmed.

A false start worth noting: `build-alpine-rootfs.sh` no longer produces a
small tree, because de-Dockering add-apk-packages means its package step now
SUCCEEDS where it used to skip. Re-running it gave 35 MB, not the 7.4 MB it
once did. The minimal path is FORCE_MINIMAL, not "run it again".

### Queue status

- apple-z2 clock                 DONE
- s5l-audio compatible           DONE
- btbcm entry                    DONE (hypothesis, flagged)
- minimal bundle                 DONE
- cascadia parameterisation      superseded: bundle-k93.sh does the native
                                 path and needs no Docker, so the five
                                 hardcoded dtb/p105ap.dtb sites in `cascadia`
                                 no longer block anything
- IOP RE                         CONTINUES -- the only item left, and the
                                 only route to Wi-Fi


## Framebuffer: address CONFIRMED, geometry right, rotated 90 CCW (2026-11-17)

Observed on hardware, not reasoned. This closes the port's longest-standing
open unknown -- the one `bundle-k93.sh` warned about on every single build.

**`0x9F6FC000` at 1024x768 stride 4096 is correct on k93.** It is the same
address p105 uses and that `p105_fb_section()` clamps everything to. Writing
to `/dev/fb0` reaches the panel.

Method, two `dd`s and a pair of eyes:

    dd if=/dev/zero    of=/dev/fb0 bs=1M count=3       # clear
    dd if=/dev/urandom of=/dev/fb0 bs=4096 count=192   # first 192 rows

192 x 4096 = 786432 bytes = 196608 pixels, and they appeared as a 192x1024
stripe: pixel-exact, nothing lost, **no skew**. A wrong stride would have
drawn a diagonal staircase. So the geometry is right too.

**The image is rotated 90 degrees counter-clockwise.** Mapping, from a second
test writing only the first half of row 0 (2048 bytes):

    buffer row 0..767        ->  panel left-to-right
    pixel 0..1023 in a row   ->  panel BOTTOM-TO-TOP

so the image's top edge runs down the panel's left edge. The determinant of
that map is +1 -- a clean rotation, no mirroring. **Upright view is Home on
the LEFT.**

The fix is a console/X rotation (`fbcon=rotate:1` is the first thing to try),
**not** a geometry or address change. Do not "fix" this by switching to
p105's 768x1024/3072: that was tested implicitly here and is wrong -- at
stride 3072 the 786432-byte write would have landed as a horizontal band
across the top quarter, and it did not.

Incidental: the blank screen that prompted all this was X's own idle blanker,
not a fault. There is no `xset` in the image to turn it off, and with touch
not working there is no input to reset the timer.

## IOP RE session 2: how the host starts the IOP (2026-11-27, session 11)

Source: AppleA5IOP.macho on splinter (`~/cascadia/work/kexts/`), whole
__text (0x688 bytes, vm 0x80f1e55c) disassembled with armdis.py --thumb;
string refs via pcres.py. Object field names below are mine, derived from the
REQUIRE strings that name them.

### AppleA5IOP object layout (from start())

    +0x50  _provider          AppleARMIODevice (/arm-io/iop)
    +0x54  _iopRegisterMap    mapDeviceMemoryWithIndex(0)  (vtable 0x1fc)
    +0x58  regs               _iopRegisterMap->getVirtualAddress()
    +0x5c  iop-version        UInt32 from the ADT; k93 = 1
    +0x60  doorbell           platform function "function-doorbell"
    +0x64  nmi                platform function "function-nmi"
    +0x68  handler, +0x6c target, +0x70 refcon   (client IRQ callback)
    +0x74  _a5iopLock
    +0x78  running            bool
    +0x80  fw_phys            physical address of the firmware image
    +0x84  window             image length rounded up to a power of 2, min 0x1000

The provider vtable offsets used (0x1fc, 0x208, 0x214, 0x218) line up with
IOService's mapDeviceMemoryWithIndex / registerInterrupt / enableInterrupt /
disableInterrupt, and the REQUIRE strings confirm 0x1fc and 0x208 by name.
start() registers the IRQ then disables it; startCPU enables it.

### startCPU(IOSlaveFirmware *): the whole boot sequence (VERIFIED by reading)

    md       = fw->(vtable 0x340)()            the image's memory descriptor
    fw_phys  = md->getPhysicalSegment(0, &seg)
    REQUIRE(seg >= md->getLength())            image must be physically contiguous
    window   = pow2_roundup(len), min 0x1000   (0x24000 image -> 0x40000)
    provider->(0x354)(1, 0)                    } AppleARMIODevice-specific;
    provider->(0x358)(1, 0, 0)                 } see hypothesis below
    regs[0x00] = 0                             hold the core
    regs[0x04] = fw_phys                       IOP address 0 -> this host PA
    regs[0x34] = (iop-version == 1) ? 0x03ff01ff : 0x01ff01ff
    regs[0x00] = 1                             run
    running = 1
    provider->enableInterrupt(0)

stopCPU is the exact reverse: disableInterrupt(0), regs[0x00] = 0,
(0x358)(0,0,0), (0x354)(0,0), running = 0.

So the answer to "where does IOP address 0 map from" (open item 1 from
session 8) is: **anywhere in host DRAM**. The host allocates a physically
contiguous buffer, copies the image in, and writes its PA to regs+0x04. There
is no dedicated SRAM. "How is the core taken out of reset" (item 2) is:
regs+0x00 is a run/halt bit.

### A second translation: host PA -> IOP address (HYPOTHESIS, shape verified)

A small method at 0x80f1eb24 returns `pa + 0x40000000`, or -1 if that
result falls below `window`. The plausible reading is that the IOP sees host
DRAM at PA + 0x40000000 (0x80000000 -> 0xC0000000), with 0..window being the
firmware remap, and the -1 rejects addresses that would alias it. The
arithmetic is certain; the meaning is inferred.

### Other findings

- 0x80f1eab0 signals the IOP: arg 0 -> the doorbell function, 1 -> the NMI
  function, both called through vtable slot 0x3c. On k93 both are AIC "IPID"
  functions (doorbell = 3, nmi = 0x10002), so ringing the IOP is an AIC
  software interrupt, not a write to the 0x3f300000 block.
- The IOP's interrupt back to the host is AIC irq 2 (`interrupts = <2>`),
  delivered to the client callback at +0x68.
- regs+0x34 differs between versions only in bit 25 (0x02000000). It is set
  for iop-version 1, which k93 is. The name "isIOPCoherent" appears in the
  strings next to this code, so a coherency enable is the likely meaning.
  HYPOTHESIS.
- The IOP firmware contains NO literal in 0x3f300000..0x3f301000, so the
  control block appears to be host-side only. The IOP presumably talks to the
  host through the AIC and shared DRAM. HYPOTHESIS (literal scan only).
- function-device_reset (ARST 22) is not used anywhere in startCPU.
  Something else, probably EmbeddedIOP or the platform expert, owns it.

### 0x354 / 0x358 (HYPOTHESIS)

These are past IOService's vtable, so they belong to AppleARMIODevice, which
has no symbols. /arm-io/iop has clock-gates = power-gates = <0x56>, and the
call shapes fit "enable clock(on, idx)" and "enable power(on, idx, flags)".
For Linux the equivalent is enabling PMGR gate 0x56 before setting the run
bit. To settle it, find AppleARMIODevice's vtable in AppleARMPlatform.macho
(vtab.py) and match slots 0x354 and 0x358 to the functions that reference
"clock-gates" and "power-gates".

### What a Linux driver needs from this (no code yet)

    clk/pmgr gate 0x56 on
    buf = dma_alloc_coherent(pow2(0x24000) = 0x40000)    contiguous
    memcpy(buf, firmware, 0x24000)
    writel(0,          iop + 0x00)
    writel(buf_phys,   iop + 0x04)
    writel(0x03ff01ff, iop + 0x34)
    writel(1,          iop + 0x00)
    request_irq(aic 2); ring the IOP with an AIC IPID-3 software interrupt

### Next

1. Settle 0x354/0x358 with vtab.py on AppleARMPlatform (see above).
2. EmbeddedIOP.macho (32 KB): the message layer on top of this. It should
   show the shared-memory control structure the firmware reads after boot
   (its address will be in IOP space, likely fw_phys-relative or PA+0x40000000),
   plus the handshake that says "running".
3. Check how the k93 Linux AIC driver can raise an IPID software interrupt
   for the doorbell.

### Access note

The working tree with work/kexts is on splinter (user@192.168.1.218),
checkout branch z2-touch-re, which carries uncommitted touch work, so leave it
alone. This session wrote only to ~/k93-iop-re/ there.

## IOP RE session 3: firmware layout, the IOP's MMU, control messages (2026-11-27, session 12)

Sources on splinter: EmbeddedIOP.macho (fully disassembled; armdis.py now
has --skipdata so it no longer stops at the first literal pool inside
__text), iop_firmware.macho (kext code plus the image), and the image as a
flat file. Scratch output is in splinter:~/k93-iop-re/.

### The firmware's layout table (VERIFIED, read from the kext's __data)

The firmware kext's own start code publishes these as properties, and
EmbeddedIOP consumes them. Values are offsets into the 0x24000 image:

    Target / Build / FirmwareVersion   s5l8940xiop / RELEASE / iBoot-2261.30.37
    ConfigurationOffset   0x13000   'cnfg' block (first word 0x636e6667)
    HeapBaseOffset        0x1318c   variable: host writes the heap's IOP address
    HeapSizeOffset        0x13190   variable: host writes the heap size
    HeapRequired          0xa000    40 KB
    PageTableBase         0x13364   variable: host writes the page table's PA
    PageTableSize         0x13360   variable, initial value 0x4000
    MessageChannelSize    8
    PanicString 0x23404, PanicFunction 0x23400, PanicLog 0x1b3c0,
    PanicLogBytes 0x1a370, PanicLogBytesMax 0x8000

0x13000 is one of session 8's "section bound" literals, so that question is
answered too.

### What the host writes into the image before boot (VERIFIED)

From EmbeddedIOP::_prepareFirmwareImage, with var(x) = mapped image + offset:

    cnfg = var(ConfigurationOffset);  cnfg[+4] = 0
    heap = allocateVisibleMemory(kIOMapInhibitCache, 0xa000, 4)
    *var(HeapBaseOffset) = heap's IOP address;  *var(HeapSizeOffset) = its length
    pt   = allocateVisibleMemory(kIOMapInhibitCache, 0x4000, align 0x4000)
    *var(PageTableBase)  = pt's PHYSICAL address
    cnfg[+4] |= 1 unless byte 0x9d;  cnfg[+4] |= 2 if byte 0x9e;  cnfg[+0xc] = word 0xa0

0x9d, 0xa0 and 0x9e are set in start() next to the "%s-enable-sleep" /
"idle-sleep", "%s-deep-idle-us" and "%s-debug" / "jtag" property reads. That
pairing is positional, so the bit meanings are a HYPOTHESIS: bit 0 = sleep
disabled, bit 1 = debug/jtag, +0xc = deep-idle microseconds.

allocateVisibleMemory rounds size and alignment up to 4 KB, then asks the
allocation for its IOP address. If that is -1 it frees and retries, the same
-1 that AppleA5IOP's translate method returns.

### The IOP runs with its MMU on, and builds the tables itself (VERIFIED)

The 16 KB, 16 KB-aligned page table is an ARM short-descriptor L1 table. In
the firmware:

- 0xc1c0 map_sections(va, pa, n_MB, memtype, ...) writes 1 MB section
  descriptors: pa | type_attr[memtype] | 0xc02. 0xc150 is the one-section form.
- 0xc2e8 mmu_init: identity-maps all 4 GB (0x1000 sections), calls the
  platform map at 0xaebc, then loads the table base.
- 0xaebc, the platform map:
      VA 0x00000000            1 section,            memtype 3
      VA 0xC0000000 -> PA 0x80000000, 512 MB,       memtype 3
      VA 0x80000000 -> PA 0x80000000, 512 MB,       memtype 0

So **session 2's hypothesis is CONFIRMED**: the IOP's address for host DRAM is
PA + 0x40000000, the memtype-3 alias of the low 512 MB of DRAM. The identity
alias at 0x8xxxxxxx is memtype 0. The type table is not decoded yet, but
memtype 0 is probably the uncached/ordered one. The host only needs to hand
the IOP addresses inside 0xC0000000..0xDFFFFFFF.

### Control messages (VERIFIED structure, opcodes from FourCCs)

EmbeddedIOP::_sendControlMessageGated (0x80dde3c0) uses one 0x38-byte
message in IOP-visible memory (_iopControlMessage):

    +0x00  opcode    FourCC; the IOP overwrites it with 'done' on completion
    +0x04  status    host sets -1 (in progress); the IOP writes the result, 0 = ok
    +0x08  seq       only for 'nop ': a host counter at object +0x10c
    +0x08..+0x37     payload; copied back to the caller only for 'inst'

The host sends the message's IOP address through _controlEndpoint (vtable
0x70), then commandSleeps for up to 1 s at a time (0x3b9aca00 ns) until
+0x00 == 'done'. If it wakes with status still -1 it allows up to 5 grace
periods, then panics. Errors are kIOReturnTimeout (0xe00002d6) and
kIOReturnError (0xe00002bc).

Opcodes found as FourCC literals in the text:

    host -> IOP:  'nop '  watchdog ping (5000 ms) and the wake-up NOP
                  'slep'  _iopSleepGated
                  'inst'  endpoint install, with a reply payload  } endpoint code
                  'info'                                          } at 0x80ddf08c
    IOP -> host (_IOPMessage):  'done', 'pnic' (panic), 'tty ' (console)

### Next

1. The transport under _controlEndpoint: what vtable 0x70 of the endpoint
   class does with the IOP address. It is probably a write into the 8-slot
   message channel plus the AIC doorbell, but that is still a HYPOTHESIS.
   Read EmbeddedIOP's IOPEndpoint class and the 'inst'/'info' code at
   0x80ddf08c.
2. On the firmware side, find the 'cnfg' consumer (code refs at 0x31c, 0xbb0
   and 0xd00) to learn the rest of the config block layout.
3. AppleIOPSDIO.macho: the SDIO endpoint's message format. The 'inst' reply
   is presumably what hands it an endpoint handle.
4. Still open from session 2: AppleARMIODevice vtable slots 0x354/0x358.

## IOP RE session 4: endpoint rings and the full send path (2026-11-27, session 13)

### Endpoints: 10 handles, named in a table (VERIFIED)

EmbeddedIOP's __TEXT,__const at 0x80de0fd8 holds the handle -> name table
used by the lookup at 0x80ddeaec:

    0 '_ctl'  1 '_msg'  2 'dspt'  3 'sdio'  4 'dsp '  5 'fmi0'  6 'fmi1'
    7 'audo'  8 'ae2W'  (9 unused; registerEndpoint REQUIREs handle < 10)

**SDIO is endpoint handle 3.**

### registerEndpoint writes each ring into 'cnfg' (VERIFIED)

    cnfg[0x10 + 8*h] = ring's IOP address
    cnfg[0x14 + 8*h] = ring slot count

So the config block is:

    +0x00  'cnfg' magic        (in the image)
    +0x04  flags               (session 3: bit0, bit1)
    +0x08  ?
    +0x0c  word from object +0xa0 (deep-idle-us?)
    +0x10  endpoint table, 10 x {iop_addr, nslots}, ending at +0x60

The table ending at +0x60 fits 0x13060 being a separate firmware variable
(session 3's literal scan). For SDIO: **cnfg+0x28 = ring address,
cnfg+0x2c = slot count.**

### The ring format (VERIFIED by reading IOPEndpoint init/send/receive)

Endpoint init (around 0x80ddf2a8):

    ring    = allocateVisibleMemory(0, nslots * 0x40, align 0x40)   64 B per slot
    cookies = host-side array of nslots words
    every slot's word0 = 1
    if direction == 1 (host -> IOP):  owner = 1, send_idx = 0,  recv_idx = -1
    else              (IOP -> host):  owner = 0, send_idx = -1, recv_idx = 0
    registerEndpoint(ep, handle)

sendMessage(value, cookie, wait), 0x80ddf488:

    slot = send_idx;  cookies[slot] = cookie
    dmb;  ring[slot*0x40 + 0] = value | (owner ^ 1)
    send_idx = (slot+1) % nslots, or -1 if that reaches the oldest pending
    iop->signalEndpoint(handle)              EmbeddedIOP vtable 0x354

receiveMessage, 0x80ddf3c0: the slot at recv_idx is ready when
(word0 & 1) == owner. On a send ring that is a completion, and the stored
cookie is returned. On a receive ring the IOP's value is returned with the
low 2 bits masked off. Then recv_idx advances.

So bit 0 of word0 is the ownership flag and bits 2..31 carry the payload,
which for the control endpoint is the 4-byte-aligned IOP address of the
0x38-byte message from session 3. Only word0 of each 64-byte slot is
touched by this code. The rest of the slot is probably padding to a cache
line, but that is a HYPOTHESIS.

### The doorbell, end to end (VERIFIED)

EmbeddedIOP vtable 0x80de1118 (found from allocateVisibleMemory's pointer at
slot 0x34c):

    0x354  signalEndpoint: if not active, run the wake path first, then
           provider->(0x348)(0)
    0x80dde6d8 _iopSendNMI: provider->(0x348)(1)

AppleA5IOP vtable, address point 0x80f1f088 (the 0x80f1f080 reference in
its code + 8, the usual Itanium layout), slots read straight from __const:

    0x340 startCPU   0x344 stopCPU   0x348 signal(0 = doorbell, 1 = NMI)
    0x34c setHandler 0x350 translate (PA + 0x40000000)

So every endpoint shares ONE doorbell, the AIC "IPID" 3 platform function.
The IOP finds out which ring changed by scanning ownership bits. That is a
HYPOTHESIS until the firmware side is read, but no endpoint ID is passed
anywhere on the host path.

### The host side of a Linux driver, now fully specified (pending the SDIO payload)

    boot:    session 2's register writes, after filling the image's heap and
             page-table variables, and 'cnfg' with each ring
    rings:   per endpoint, nslots x 64 B, word0 = value | own; IOP addresses
             are PA + 0x40000000, low 512 MB of DRAM only
    notify:  AIC IPID 3 software interrupt; IOP -> host on AIC irq 2

### Next

1. How the host raises AIC "IPID" 3. That needs the AIC driver's platform
   function in AppleS5L8940X/AppleARMPlatform, and a check of what the k93
   Linux AIC driver can do.
2. Firmware side: the 'cnfg' consumer (refs at 0x31c, 0xbb0, 0xd00) and the
   doorbell ISR, to confirm the ownership-bit scan.
3. AppleIOPSDIO: the endpoint-3 message payload. Whether it is an address
   of a larger command struct, as with '_ctl', is still open.

## IOP RE session 5: the SDIO command set (2026-11-27, session 13 cont.)

Source: AppleIOPSDIO.macho, fully disassembled (splinter:~/k93-iop-re/sdio.dis).

### This revises session 4's picture of who touches the SDHC

AppleIOPSDIO maps the SDIO block itself, in startSlot: memory map, then
physical address -> slot+0xf4, then virtual address -> slot+0xf8. The REQUIRE
messages come in that order. It also carries a full SDHCI register-dump
routine (sdmaSystemAddr, blockSize ... hostControllerVersion: the standard
SDHCI layout). And **openIOP hands the SDHC physical address to the IOP**.
That is why the firmware has no literal for the SDIO base (session 8's open
question). The block is a standard SDHCI controller that the IOP firmware
drives, at an address it is told.

Consequence worth weighing, with no work started on it: the block is
SDHCI-compatible and Linux can map it. A plain sdhci-pltfm driver may be
possible after all, if the block's clock, power and reset can be brought up
without the IOP. Session 4 (the 2026-11-02 one) found the host "behind the
IOP". That needs re-checking against this, and it is an open question, not
a conclusion.

### Message buffer (AppleIOPSDIOMessage, the buffer at msg+0x24)

Common header (VERIFIED in all seven functions):

    +0x00  opcode
    +0x04  0, except for reset (see below)
    +0x08  msgStatus: host writes 1, the IOP writes the result
           (printed as "msgStatus" / "status")
    +0x0c  arg0
    +0x10  arg1

Host-side state is held in the message object, not the buffer:
msg+0x10 = 2 in flight, 1 idle; msg+0x14 = transaction.

### Opcodes (VERIFIED: an immediate store in each named function)

    1  pingIOP          +0x0c = 0, +0x10 = 0
    2  openIOP(slot)    +0x0c = SDHC physical address, +0x10 = slot+0x10c;
                        on success the IOP's +0x10 is written back to slot+0x10c
    3  closeIOP         +0x0c, +0x10 = slot+0x10c (handle, by pairing with open)
    4  resetController  +0x04 = arg, +0x0c, +0x10, +0x14 = reset mask
    5  setBusParam      +0x0c..+0x24 = clkMode, clkRate, width, speed and
                        this+0xcc; reply +0x18 -> slot+0x104. The format
                        string also names clockControl/hostControl, which are
                        probably the reply fields. HYPOTHESIS.
    6  sendCommand      +0x0c, +0x10, then the SD command block below
    7  transferData     like 6, plus +0x3c = data buffer address,
                        +0x40 = 0, +0x44 = segment count (max 0x36 = 54),
                        +0x4c.. = segment list (generateSegments via vtable 0x58)

SD command block, from the IOSDIOFamily command at transaction+0x8c
(helper 0x80ca43e8):

    +0x14 u16  command index      VERIFIED: the failure log prints
    +0x18 u32  argument           transaction+0xa3/+0xa4 as "CMD%u(0x%X)"
    +0x1c      16-byte response   zeroed before send; copied back to transaction+0xcc
    +0x2c/+0x30  copy of index and argument  (meaning unknown)
    +0x34 u8   cmd[0x1d]          response type/flags?   HYPOTHESIS
    +0x36 u16  cmd[0x1e]          blkSize?               HYPOTHESIS
    +0x38 u16  cmd[0x20]          blkCnt?                HYPOTHESIS

### Not yet read

- runMessage (0x80ca5064): presumably sendMessage of the buffer's IOP
  address on endpoint 3 (session 4), then a sleep until completion. Not
  verified.
- The segment entry format at +0x4c (54 entries, size unknown), and the
  exact arg0/arg1 sources for close/reset/setBusParam.

## Open questions for the user

1. **Direct SDHCI vs IOP route.** AppleIOPSDIO proves the SDIO block is a
   standard SDHCI controller whose physical address the host knows, and
   which the host can map. Before writing an IOP mailbox driver (rings,
   page tables, the doorbell, then an mmc_host translating ops 1-7), it may
   be worth one cheap on-device test: map /arm-io/sdio's reg and read the
   SDHCI version register (0xfe) and capabilities (0x40) from Linux. If they
   read sanely with the IOP not running, plain sdhci may work, given the
   clock gate, power function and reset. That needs the iPad, so it is your
   call. The overnight sessions will not touch the device. Until you decide,
   they will keep mapping the IOP route, which is needed if the direct test
   fails.

## IOP RE session 6: SDIO transport, the doorbell in hardware, AIC conflicts (2026-11-27, session 13 cont.)

New scratch carves on splinter (~/k93-iop-re/): IOSDIOFamily.macho and
AIC.macho (com.apple.driver.AppleInterruptController), both via
kextract.py, plus kc.syms (the full base-kernel symbol table, from
kcsyms.py). A stub resolver (inline Python, decoding movw/movt/add pc) maps
every AppleIOPSDIO stub to its kernel symbol.

### SDIO messages: what goes into the ring (VERIFIED)

- Each AppleIOPSDIOMessage owns a 0x200-byte buffer:
  allocateVisibleMemory(3, 0x200, align 8) then a zeroed host mapping
  (msg+0x24).
- msg+0x20 = IOMemoryDescriptor::getPhysicalAddress() (stub resolved through
  the kernel symtab). **The SDIO endpoint posts the buffer's PHYSICAL
  address**, which the IOP reaches through its identity map of DRAM
  (session 3), not the +0x40000000 alias.
- sendMessage(value = msg+0x20, cookie = 0x5d1d0000 | idx). idx comes from
  an IOSDIOFamily handle table (0x80c90cc0: a ring-searched object->index
  table with retain). The cookie stays on the host, per session 4's ring.
- runMessage is commandGate-wrapped: send, then commandSleep until the
  completion path clears msg+0x28.
- Segment list: 0x4c + 54 x 8 = 0x1fc, which fills the 0x200 buffer exactly.
  So a **segment is 8 bytes** (VERIFIED by arithmetic). That it is {u32 addr,
  u32 len} is a HYPOTHESIS. The generator is vtable 0x58 of the
  IOSDIOFamily transaction object, not an IODMACommand call in this kext.
- openIOP's SDHC address is IOMemoryMap::getPhysicalAddress (stub
  0x80ca5904), which confirms session 5.

### The doorbell and NMI in AIC terms (VERIFIED)

AppleInterruptController::callPlatformFunction('IPID', param), at around
0x80c9f0ce:

- param high half == 1 (NMI 0x10002): write 1 to AIC + 0x501c + 0x80*idx.
  idx 2 = AIC target 2 = the IOP (#main-cpus = 2), so **NMI = write 1 to
  AIC+0x511c**.
- param high half == 0 (doorbell 3): requires the bit to be set in ipid-mask
  (ADT: word0 = 0xf, so IRQs 0-3), then writes BIT(3) to AIC + 0x4000.
  **Doorbell = SW_SET of IRQ 3**, the same software-trigger bank the
  cascadia AIC1 driver defines (AIC1_SW_SET 0x4000).

### The IOP routes its own IRQs to AIC target bit 2 (VERIFIED)

The IOP firmware has its own AIC driver (alias window 0x2004-0x2020,
TARGET 0x3000, SW_SET/CLR, MASK_SET/CLR). Its register_irq(irq, fn, arg) at
0x231c sets TARGET[irq] = 4 (BIT(2)) for irq <= 0xbf. Callers register:

    3      the doorbell (0xaf82)
    0xc1, 0xc2   above 0xbf, so no TARGET write (core-local sources?)
    two runtime-chosen IRQs (0x39b4, 0xcdb4), presumably peripherals

ADT, for reference: sdio interrupts = <39>; dma-channels = <3, 0x30000020,
0x80004, 0>, i.e. CDMA channel 3 with FIFO = SDIO base + 0x20 (the SDHCI
buffer data port); cdma interrupts start at 0x33; FMI0 = 33, 34.

### CONFLICT with the current Linux AIC1 driver (must fix before any IOP work)

patches/files/drivers/irqchip/irq-apple-aic1.c, at init and in its re-arm
path:

- masks every line and SW_CLRs every bit (lines ~160, ~319);
- writes TARGET_CPU[i] = BIT(0) for **all** i (lines ~169, ~324, ~721).

With the IOP running, that steals IRQ 3 (the IOP would never see its
doorbell) and any peripheral IRQs the IOP has claimed. Needed:

1. Skip a reserved set of hwirqs in mask_all/target_all/rearm. At least 3,
   plus the IOP's runtime-registered ones. A DT property such as
   `apple,iop-reserved-irqs` would do it.
2. Add `.irq_set_irqchip_state` (IRQCHIP_STATE_PENDING -> SW_SET/SW_CLR) so
   an IOP mailbox driver can ring IRQ 3 through the normal API, or export a
   small aic1_sw_set() helper.

This applies only to the IOP route. A direct-SDHCI driver (see "Open
questions for the user") would just take IRQ 39 normally.

## IOP RE session 7: firmware side, gates, flags, memory types, IRQs (2026-11-27, session 13 cont.)

This closes every item left on the "Next" lists of sessions 2-6.

### Firmware endpoint registration and doorbell (VERIFIED, from the firmware)

- Firmware main (0xaf8): mmu_init, doorbell_init(0x10b4), then a loop over a
  built-in endpoint table. Each enabled entry is registered with a pointer
  to cnfg + 0x10 + 8*handle (literal 0x13000 at 0xbb0). That is the reader of
  what the host's registerEndpoint writes (session 4).
- cnfg[4] bit 0 -> one extra endpoint is registered (0x200 slots);
  bit 1 -> 0xe78(1); cnfg[0xc] != 0 -> 0xbb7c(cnfg[0xc]).
- doorbell_init(cb) at 0xaf74: register_irq(3, 0xafa0), configure, unmask.
  The handler SW_CLRs IRQ 3, then calls cb.
- cb = 0x10b4 walks every registered endpoint (32-byte records) and calls
  each handler for which 0x103c(i) reports work.
- 0x103c mirrors the host's receiveMessage exactly: slot = ring + idx*0x40,
  cache-line invalidate (0x1030), pending iff (word0 & 1) == owner, value =
  word0 & ~3.
  **Session 4's "one doorbell, scan the rings" model is CONFIRMED from both
  sides.**

### AppleARMIODevice 0x354 / 0x358 (VERIFIED; class identity INFERRED)

In AppleARMPlatform, the vtable at 0x804d2bb8 (an IOService subclass:
+0x1fc = IOService::mapDeviceMemoryWithIndex) has these slots:

    0x354 (on, idx)         -> clock-gates[idx]  (array at +0x60, count +0x5c)
    0x358 (on, flags, idx)  -> power-gates[idx]  (array at +0x68, count +0x64)

Both forward to the platform expert's vtable 0x350. The init code at
0x804ae354/0x804ae38a fills those two arrays from the "clock-gates" and
"power-gates" properties. So AppleA5IOP::startCPU does **clock gate on,
then power gate on, index 0 of each**, which is PMGR gate 0x56 for both on
k93, before writing the run bit. That 0x804d2bb8 is AppleARMIODevice itself
is inferred from its code sitting with the AppleARMIODevice code; the
behaviour is read directly.

### cnfg flag sources (VERIFIED; now answers session 3's hypothesis)

From EmbeddedIOP::start, with role "iop":

    0x9d sleep-enabled = boot-arg "iop-enable-sleep", else ADT idle-sleep
                         (k93: 1); "iop-debug" != 0 clears it
    0xa0               = boot-arg "iop-deep-idle-us", else 0
    0x9e               = 0 on the default path
    =>  cnfg[4] bit0 = !sleep-enabled,  bit1 = 0x9e,  cnfg[0xc] = deep-idle-us

**k93 defaults: cnfg[4] = 0, cnfg[0xc] = 0.**

### IOP memory types (VERIFIED; table at firmware 0x12898)

Short-descriptor section attributes, no TEX remap:

    0  0x0030  Strongly-ordered, XN
    1  0x0034  Device, XN
    2  0x000c  Normal, write-back (C=1 B=1)
    3  0x400c  Normal, inner write-back / outer non-cacheable (TEX=100)
    4  0x1030  Normal, non-cacheable, XN

So the IOP sees host DRAM at 0xC0000000 as **cacheable** (type 3), and the
identity 0x8xxxxxxx view, plus everything else in the default 4 GB map, as
**strongly-ordered** (type 0). The SDIO endpoint posts physical addresses of
buffers the host allocated uncached, so both sides are uncached there,
which is consistent. The firmware also invalidates each ring slot's cache
line before reading it.

### Which IRQs the IOP claims (VERIFIED)

register_irq callers in the firmware:

    3            doorbell
    0x21 / 0x22  FMI (bank-dependent) = ADT flash-controller0 33/34
    0x32 + ch    CDMA, for each channel the IOP uses (ADT cdma IRQs start at
                 0x33, so SDIO's channel 3 is 0x35 IF channels are 1-based:
                 HYPOTHESIS)
    0xc1, 0xc2   above 0xbf, so no TARGET write

The IOP does NOT register IRQ 39 (sdio). AppleIOPSDIO's own
createCardInterruptSource says **the host keeps the SDIO card interrupt.**
For the Linux AIC1 fix (session 6), the reserved set for the SDIO-only case
is {3, the CDMA channel-3 IRQ}, plus 33/34 only if the IOP's NAND function
is ever used.

### Remaining argument sources (VERIFIED from register flow)

    3 close   +0x0c = SDHC PA (slot+0xf4), +0x10 = handle (slot+0x10c)
    4 reset   +0x04 = 0, +0x0c = SDHC PA, +0x10 = handle, +0x14 = reset mask
    5 setBus  +0x0c = SDHC PA, +0x10 = handle, +0x14 = this+0xcc (base clock),
              +0x18 = clkRate, +0x1c u8 = width, +0x20 = clkMode,
              +0x24 = speed & ~0x30;  reply +0x18 -> slot+0x104
              (field names follow the argument order of the format string)

### Status

The IOP route is now specified end to end, from power-on to an SD command
and its response:

    host: gate 0x56 clock+power -> fill image vars and cnfg -> run bit
    rings: endpoint 0 _ctl ('nop ', 'slep' ...), endpoint 3 sdio (ops 1-7)
    notify: AIC SW_SET 3 both ways round the same scan; IOP -> host on irq 2
    data: CDMA ch 3, 54 x 8-byte segments per message

What is left is implementation, which waits on the open question above
(direct SDHCI vs IOP), plus the AIC1 driver changes from session 6.

## On-device test: the SDIO block is a live SDHCI 3.00 without the IOP (2026-11-28)

Booted Linux on the k93 (kDFU via Legacy iOS Kit, then
`tools/flash.sh --skip-pwn --ibec .../iBEC.k93.patched.autogo.plain.dfu` on
raphael). The probe ran over ssh root@10.55.0.2 with /sbin/peek (mmap of
/dev/mem). The script is raphael:~/sdhci-probe.sh.

### Method

docs/research/p105-pmgr-gates.md: a dead block returns whatever the fabric
last drove, so compare it against a read of 0x38000000, where nothing is
decoded. As booted, the whole SDHCI window read 0x0015006b, identical to
the reference. **Dead.** The IOP control block 0x3f300000 read plain 0, so it
is alive, with its gate 0x3f10107c = 0x300 (off).

### The PMGR map for k93 (fixes scripts/adt-pmgr-map.py, which assumes p105)

The k93 pmgr `device-clocks` entries are **44 bytes**, not 36: 120 entries,
id in byte 3, name at +0x1c, and power-state index at +0x0c, so the register
is 0x3f101000 + idx*4. Calibrated on two known pairs:

    IOP        id 86 (0x56)  idx 0x1f -> 0x3f10107c   (read 0x300, off)
    FMI0       id 59 (0x3b)  idx 0x31 -> 0x3f1010c4   (read 0x2ff, on: NAND in use)
    SDIO-WIFI  id 56 (0x38)  idx 0x2e -> 0x3f1010b8   (read 0x200, off)

SDIO-WIFI's parents are SDIO-CLKs (id 0x13, clock reg 0x3f100050 =
0xa0000003) and PCLK0 (id 0x24, 0x3f10008c = 0xa0000001). Both are plain
clocks with no gate, and both read as running.

### With SDIO-WIFI powered (0x200 -> 0x20f, settled at 0x2ff on the first poll)

    0xfc  0x00020000   host controller version 0x0002 = SDHCI spec 3.00
    0x24  0x1fff0000   card inserted + state stable + CD level, WP high,
                       DAT[7:0] and CMD lines idle-high
    0x40  0x69a530b0   timeout clk 48 MHz, base clk 48 MHz, max blk 1024,
                       8-bit, high speed, suspend/resume, 3.3 V, 64-bit bus;
                       NO SDMA, NO ADMA2
    0x44  0            no SDR50/SDR104/DDR50
    0x48  1            max current
    all others 0       reset state

Every value was the same on two reads, while the dead reference stayed at
0x0015006b. Writing the gate back to 0x200 made the block read dead again,
so **this one PMGR gate is what controls the controller**. The test left the
device as it booted.

### Conclusion, and it reverses the 2026-11-02 "SDIO is behind the IOP" finding

The SDIO host is an ordinary SDHCI 3.00 controller that Linux can drive
directly once gate 0x38 is on. The IOP route (IOP RE sessions 1-7) is not
needed for Wi-Fi. iOS uses the IOP because the controller has no DMA engine
of its own (no SDMA/ADMA2), and the IOP feeds it through CDMA channel 3.
Linux can run it in PIO mode first.

### Plan for the direct driver

1. dts: enable sdio with a new compatible, the clock from the PMGR clock
   driver (gate id 0x38 -> 0x3f1010b8), interrupts <39>, bus-width 4,
   max-frequency 51300000 (ADT bcom.clock.sd-rate), non-removable, and
   mmc-pwrseq-simple on PMU gpio 3 (ADT function-device_reset) for the
   BCM4329 reset.
2. A small sdhci-pltfm glue (drivers/mmc/host/sdhci-s5l8940x.c):
   SDHCI_QUIRK_BROKEN_DMA | BROKEN_ADMA (PIO), base clock 48 MHz from caps,
   plus any quirks the first boot shows.
3. The PMGR clock driver must map id 0x38 with the 44-byte table above.
   Check clk-s5l8940x-pmgr's k93 table.
4. Later, optional: CDMA channel 3 as a dmaengine for throughput, since
   the ADT gives FIFO 0x30000020.
5. brcmfmac on top. Firmware is already extracted (session 9), and the
   Bluetooth btbcm entry is done.

The IOP findings stay in these notes as reference (NAND via the IOP, and the
CDMA ownership constraints if CDMA is used later).

## SDHCI driver, first cut (2026-11-28)

Branch k93-sdhci.

- **0004-k93-sdhci-s5l8940x.patch**, against stock 6.12 (adc218676): adds
  drivers/mmc/host/sdhci-s5l8940x.c, plus a Kconfig entry
  (MMC_SDHCI_S5L8940X, depends on ARCH_APPLE_S5L; ARCH_APPLE is arm64's) and
  a Makefile line. It is sdhci-pltfm glue:
  - PIO (BROKEN_DMA | BROKEN_ADMA, PRESET_VALUE_BROKEN);
  - 32-bit-only register access, with iproc-style shadowing of
    TRANSFER_MODE/COMMAND and BLOCK_SIZE/COUNT;
  - the clock is the PMGR power state, with the base clock taken from caps;
  - it logs version and caps at probe.
  It compiles clean with W=1.
- **dts-k93ap.dts**:
  - new sdio_ps gate (apple,s5l8940x-pmgr-clk-gate @ 0xf1010b8);
  - sdio enabled with clocks = <&sdio_ps> and mmc-pwrseq;
  - wifi_pwrseq (mmc-pwrseq-simple, reset-gpios = <&pmu 3 ACTIVE_LOW>,
    100 ms post-power-on). The PMU driver documents GPIO 3 as the chip's
    REG_ON;
  - wifi@1 drops its reset-gpios (brcmfmac has no such binding).
- **k93ap.config**: MMC_SDHCI, MMC_SDHCI_PLTFM, MMC_SDHCI_S5L8940X.

### Build host: workhorse (192.168.1.130), not splinter

8 cores, 30 GB. Set up 2026-11-28 with gcc-13-arm-linux-gnueabihf 13.4.0
(the deployed kernel is gcc 13.3; the distro default is gcc 15, which the
notes already warn predates nothing in 6.12), flex, bison, libssl-dev,
libelf-dev, bc, cpio, kmod, dtc, build-essential and rsync.

Build with:

    make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- CC=arm-linux-gnueabihf-gcc-13

Tree: ~/k93/linux-sdhci (splinter's build/linux plus 0004). Initramfs:
~/k93/initramfs-root (CONFIG_INITRAMFS_SOURCE points there).

Trap hit on the way: tarring the tree with --exclude="vmlinux*" also drops
arch/arm/kernel/vmlinux.lds.S and 46 other tracked sources. Exclude build
outputs by path, not by that glob.

### The Wi-Fi firmware had fallen out of the initramfs

Session 9 installed brcm/brcmfmac4329-sdio.{bin,txt} and BCM43291A0.hcd into
build/initramfs-root, but the current tree only has K93.mtprops and
mtcal.bin. Re-installed them into workhorse's copy from splinter:~/cascadia/fw-k93
(bcm4329c0-second.bin 282847 B, bcm4329c0-nvram.txt 890 B). brcmfmac is
built in and requests firmware at probe, before the NFS root, so the files
must be in the initramfs.

### Test dtb

splinter:~/k93-iop-re/sdhci/test-k93ap.dtb is the DEPLOYED dts
(splinter:~/cascadia/dts-k93ap.dts, Nov 4, touch branch) plus only this
branch's SDIO hunks (patch applied with offsets 8/8/38). Phandles were
checked: pwrseq -> pmu@3c, sdio clocks -> sdio-ps.

### Test kernel built and installed (2026-11-28)

- Built on workhorse in 530 s (make -j8, gcc 13.4). sdhci-s5l8940x.o
  compiled with no warnings at W=1. zImage is 28,389,888 bytes, and its
  initramfs carries lib/firmware/brcm/{brcmfmac4329-sdio.bin,
  brcmfmac4329-sdio.txt, BCM43291A0.hcd}.
- Bundle: zImage + test dtb (11,503 B) = 28,401,391; build-bundle.sh gave
  DTB_PHYS 0x81b1b200, DTB_SIZE 0x2cef, loader 1932 B, and a bundle of
  28,434,159 B (sha256 db512241f6eede7a...); the loader is 6eb2420555d84153....
- Installed as raphael:~/cascadia/repo/output/staging-{bundle,loader}.bin.
  The previous pair (84b27c7a..., 27bb0112...) is kept in
  output/backup-nov28-pre-sdhci/. To revert, copy those two files back.
- Post-boot check: raphael:~/sdio-check.sh (read-only), run as
  `ssh root@10.55.0.2 sh -s < ~/sdio-check.sh`.

### First boot of sdhci-s5l8940x, and the real bug: the BCM4329 CIS has no FUNCE (2026-11-28)

On the test kernel (bundle db512241...):

- **Works:** the driver probed, the gate went on, version and caps logged,
  mmc0 came up in PIO, and pwrseq drives REG_ON high.
- **Failed:** every SDIO init attempt ended "Timeout waiting for hardware
  cmd interrupt", then -110.

Diagnosis without a reflash: dynamic debug is off in this kernel, so a
debug copy of the driver was loaded as an out-of-tree module (built on
workhorse with KBUILD_MODPOST_WARN=1 after `make modules_prepare`; there is
no MODVERSIONS or signing) and bound after unbinding the built-in driver. It
traced every command write and interrupt mask.

- The hardware is fine. With the driver unbound, the clock register
  behaves exactly per spec: INT_EN reaches STABLE at once, CARD_EN holds
  more than 50 ms, at 400 kHz and 200 kHz, with or without the timeout byte.
  The `Clock: 0` in the timeout dumps was a red herring, because the core
  had already switched the clock off.
- The real sequence: CMD52 reset times out (normal); CMD0 ok; CMD8 times
  out (normal, SDIO-only); CMD5 ok (OCR 0x30ffff00, then 0xb0ffff00 once
  ready); CMD3 RCA 0x0001; CMD7 ok; CCCR reads fine (CIS pointer 0x001000).
  Then the common CIS:

      0x1000  tuple 20 MANFID  d0 02 29 43   -> 0x02d0:0x4329, Broadcom BCM4329
      0x1006  tuple 15 VERS_1  (26 bytes)
      0x1022  tuple 80 vendor  (129 bytes: "DLX14420CXEDDTPD3" ... then zeros)
      0x10a5  END

  **There is no FUNCE (0x22) tuple.** So cis.max_dtr = 0, the core sets
  the clock to 0 after the CIS read, and the next CMD52 (CCCR 7, bus width)
  runs with no clock: no interrupt, a 10 s timeout. The functions' FUNCE
  is missing too, so max_blksize = 0 and byte-mode CMD53 hits
  WARN_ON(blksz == 0) in sdio_ops.c:126, reading 0xffffffff.
  iOS never notices, because it takes the SD clock from the ADT
  (bcom.clock.sd-rate 51.3 MHz), not from the CIS.

Proven live with the debug module:
1. Clock 0 while powered on -> 25 MHz: "mmc0: new SDIO card at address
   0001", with three functions 0x02d0:0x4329 (fn3 class 0x02).
2. Plus MMC_QUIRK_BLKSZ_FOR_BYTE_MODE via init_card: brcmfmac reads
   **F1 signature 0x09944329** (chip 4329 rev 4), picks
   brcm/brcmfmac4329-sdio, and requests the firmware. Under the module test
   that request fails -2 because the NFS root has no /lib/firmware/brcm.
   The firmware is in the initramfs for a cold boot.

After that, hot-reloading the host module left the chip half-attached
(signature 0x30000, "RAM size is undetermined"), so it needs a cold boot to
judge. It is not a regression in the driver.

### The fix: 0005-k93-sdio-missing-funce.patch (mmc core, 23 lines)

A new sdio_missing_funce_quirk() in drivers/mmc/core/card.h, plus an
sdio_fixup_methods entry for SDIO_VENDOR_ID_BROADCOM:SDIO_DEVICE_ID_BROADCOM_4329
in quirks.h. It runs after the common CIS read (sdio.c:842) and before the
clock is set from it (sdio.c:883). It acts **only if max_dtr is still 0**,
so a BCM4329 with a correct CIS is untouched. When it acts, it sets max_dtr
to 25 MHz (SDIO default speed; HS can still raise it to 50 MHz) and adds
MMC_QUIRK_BLKSZ_FOR_BYTE_MODE, the same quirk silabs wf200 uses. It applies
cleanly to stock 6.12 (git apply --check). The host driver is unchanged and
has no clock hack.

Test bundle 2 (326ec92bbaac5e5c..., same loader 6eb2420555d84153...) is
installed on raphael. The original is still in output/backup-nov28-pre-sdhci/.

### Cold boot with 0005: enumeration fixed, firmware download times out (2026-11-28)

Bundle 326ec92b. On a cold boot:

    mmc0: SDIO card 02d0:4329 has no FUNCE tuple, assuming 25000000 Hz
    mmc0: new SDIO card at address 0001
    brcmfmac: F1 signature read @0x18000000=0x9944329
    brcmfmac: using brcm/brcmfmac4329-sdio for chip BCM4329/4
    (the .apple,k93ap.bin and .clm_blob lookups are optional, -2)
    brcmfmac: brcmf_sdio_download_code_file: error -110 on writing 282847 membytes

ios: 25 MHz requested, 24 MHz actual, 4-bit, legacy timing, 3.3 V. There
was no SDHCI software timeout message, and IRQ 39 fired only 284 times.

The download began at about 2.72 s and failed at 5.48 s, so it ran
2.76 s: the controller's maximum data timeout (2^27 / 48 MHz = 2.80 s).
So one CMD53 write never completed, early in the download. HYPOTHESIS:
an interrupt lost in the PIO write path, or a write-path register-access
issue. Not yet determined.

### Hot-reload experiments do not reproduce cold-boot behaviour

After the first hot reload, every re-probe reads a deterministic wrong
signature (0x3434233, five times), with these all ruled out as the cause:

- the clock: 6 MHz and 24 MHz give the same value;
- 1-bit vs 4-bit: not reached, since 4-bit already reproduces it;
- WL REG_ON low for more than 6 s;
- BT_REG_ON (PMU GPIO 2) also held low with a gpio-cdev tool
  (workhorse:~/k93/gpiohold, static ARM).

A cold boot reads 0x9944329 every time. So module hot-reload is not a valid
way to debug the download, and the next step is a cold-boot trace.

Tools left for this (scratch, not part of the port):
- workhorse:~/k93/dbgmod: the debug-module build;
- workhorse:~/k93/sdhci-trace.c: the tracer;
- raphael:~/trace-fetch.sh.

### Trace kernel (bundle 3b65655e..., installed on raphael)

The built-in sdhci-s5l8940x.c on workhorse is TEMPORARILY the tracer.
The real source is in sdhci-s5l8940x.c.real; restore it before any real
build. It logs CMD53/command writes and every interrupt (capped at 3000
lines), plus every error interrupt uncapped ("s5lerr"). The dtb is the test
dtb plus log_buf_len=2M.

## Cold-boot trace #1: where the firmware download stops (2026-11-28)

raphael:~/trace-boot.txt (trace bundle 3b65655e). Everything up to the
firmware download is clean: CIS reads, F1/F2 block sizes (64 / 128), the
backplane window, and dozens of 4-byte CMD53 reads and writes in byte mode.

The first multi-block transfer is the download itself:

    W 04=01ff7040   block size 64, count 0x1ff (511)
    W 0c=353a0022   CMD53 write, F1, block mode, inc, addr 0x8000 (4-byte access, window 0)
    I 00000011      cmd complete + buffer write ready, present 1fff0506 (BWE set)
    I 00000010      buffer write ready again, present 1f0f0106 (BWE clear)
    ... nothing for 2.6 s ...
    I 00108000      data timeout, present 1fef0106, block count 0x1fd

Two blocks went out on the bus and then the transfer froze. At the timeout
the buffer still reported no space (BWE clear), write transfer active, and
DAT[3:0] = 1110: DAT0 low. That is either the card holding busy, or the host
paused mid-block with the lines frozen. The tracer printed to the console
from the IRQ hook (about 7 ms a line), so timing was heavily perturbed and
it is not known how many blocks sdhci_transfer_pio pushed into the buffer.

Also seen: one data CRC error (00208001) on a 4-byte read at 24 MHz, at
8.024 s. The retry succeeded. The bus runs default-speed timing at 24 MHz.
The ADT wants 51.3 MHz, which means high-speed timing.

### TRACE2 kernel (staged on raphael, bundle 1245c568 / loader 44e46b63)

debug/sdhci-s5l8940x-trace2.c: the real driver plus a recorder that does no
printk on the hot path. Per data command it keeps a 48-entry ring of {irq
status, present state, block count, buffer-port words written}. It dumps
that ring with the controller state on any error, or when no interrupt
arrives for 40 ms. brcmfmac and brcmutil are now modules (=m, staged as
raphael:~/brcm{util,fmac}.ko), so the first load still meets a freshly
powered card, but with settings chosen at runtime:

    /sys/module/sdhci_s5l8940x/parameters/max_blk    cap mmc->max_blk_count (brcmfmac reads it at probe)
    /sys/module/sdhci_s5l8940x/parameters/pio_delay  SDHCI_QUIRK_PIO_NEEDS_DELAY

raphael:~/wifi-test2.sh [max_blk] [pio_delay] does the following:
- copies the modules and firmware to /tmp on the device;
- sets the firmware path and the knobs;
- loads brcmfmac once;
- saves everything to ~/wifi-test2-mb*-pd*.txt.

The default is max_blk=1 (one block per CMD53). That is the likely
workaround, and if the single-block path also stalls, the recorder shows
why. Backups on raphael: output/backup-nov28-pre-sdhci (original) and
output/backup-trace1 (trace #1). On workhorse, drivers/mmc/host/
sdhci-s5l8940x.c is the TRACE2 file; the real one is still at .real.

### TRACE2 boot #1: lost (2026-11-28)

The test script was interrupted twice and then re-run. The first run had
already loaded brcmfmac; the next run's `dmesg -c` cleared that log, and the
third run overwrote the saved copy, so the first attempt's record is gone.
Afterwards the card answered nothing: a manual bind got CMD52 timeouts
(int 00018000) and probe -110. That fits a firmware download that stalled
and wedged the chip.

wifi-test2.sh now writes the test to /tmp/wt/run.sh on the device and runs
it there with setsid nohup, so Ctrl-C on raphael cannot stop it. A marker
file means it loads the driver once per boot; a re-run only fetches the
result. It never clears dmesg.

### TRACE2 boot #2: one block per CMD53 fails the same way (2026-11-28)

raphael:~/wifi-test2-mb-1_pd-0.txt, with max_blk=1. The chip ID read
(0x9944329) and the firmware request were fine. The first write of the
download was a single 64-byte block:

    cmd 353a0002 arg 9d000001 blkreg 00017040   CMD53 W F1 block x1 @0x8000
    +10us     int 00000011 present 1fff0506     cmd complete + buffer write ready
              (sdhci writes 16 words = the whole block)
    +2.616 s  int 00108000 present 1fef0006     data timeout

At the timeout, Write Transfer Active is clear: the block went out and its
CRC status came back good, since there was no data CRC error. DAT Line
Active is still set, and DAT[3:0] = 1110: **the card holds DAT0 busy and
never releases it**. So this is not the host's multi-block handling or lost
PIO interrupts. The BCM4329 accepts the write and then hangs inside, on the
backplane write into its RAM. After that the card answers nothing (CMD
timeouts).

The same 4-byte read in chip attach (arg 15015804) gets a data CRC error in
both cold boots, and the retry passes. That is also consistent with a chip
whose backplane access misbehaves.

ADT /arm-io/sdio: sdio.card.speed-mode 0x11, card clock 51.3 MHz, 4-bit,
function-device_reset = PMU gpio 3. Bluetooth's bt_reset is PMU gpio 2.
There is no 32 kHz clock property anywhere in the ADT.

### Next: brcmfmac probe build (debug/brcmfmac-k93w-probe.patch)

Before the real download, brcmfmac (module, raphael:~/brcmfmac.ko, sha
0dc2f9c1) now prints:
- chip/rev, rambase/ramsize, block sizes;
- the clock CSR and chipcommon clk_ctl_st, pmucontrol/status, res_state and
  min_res_mask;
- the SOCRAM, ARM and SDIO-device core state (up, SB tmstate/imstate).

Then it tries RAM writes with readback (4 B @0, 4 B @0x20000, 32 B byte
mode, 64 B block, 128 B, 256 B), stops at the first failure, and dumps F0
CCCR and the state again. The plain TRACE2 module is kept as
~/brcmfmac.trace2-plain.ko.

### Boot procedure (correction, 2026-11-28)

The k93 runs iOS 9.3.5, per ideviceinfo. The 12H321 (8.4.1) folder in
Legacy iOS Kit's log is only the source of the pwned iBSS used for kDFU.
The 9.3.5 jailbreak is semi-untethered: it is gone after every reboot and
must be re-run from the jailbreak app on the iPad before kDFU. kDFU needs it
for SSH and kloader. Full cycle:

1. Reboot into iOS (Linux powers off; press Power).
2. Run the jailbreak app on the iPad and wait for the respring.
3. raphael: ~/boot-k93.sh --test. This runs kDFU (iPad root password from
   ~/.ipad-root-pass, via a local LIK_DEVICE_PASS hook in restore.sh), then
   flash.sh, then wifi-test2.sh.

### TRACE2 boot #3: chip already dead at 48 s (2026-11-28)

wifi-test2.sh ran before dropbear was up. Its copies failed, and I re-ran
it by hand at 48 s uptime. By then brcmfmac's probe got CMD52 timeouts
(-110) on all three functions, before any brcmfmac I/O. The card had
enumerated fine at 2.56 s and nothing touched it in between. Boot #2 loaded
brcmfmac at 12.6 s and talked to the chip; the lost boot #1 loaded around
38 s; the old hot-reload tests were all minutes in.

**Something kills the chip between ~13 s and ~38 s after boot.** Ruled out:
the regulator core's 30-s unused-regulator cleanup (no "disabling" lines),
and the early "clk: Disabling unused clocks" at 2.75 s (boot #2 still
worked at 12.6 s). Noted: the iPad's own EHCI (36400000.usb) is removed
and re-added every ~16 s from 22.8 s, with the USB PHY driver logging
"host PHY on". The cause is not found yet; it is a candidate, since it
toggles PMGR states.

The script now waits for the device's sshd and starts at once, and result
files carry a timestamp. Boot #2's result file was overwritten by boot #3;
its findings are recorded above.

### TRACE2 boot #4: the backplane dies right after the CSR clock switch (2026-11-28)

raphael:~/wifi-test2-mb-1_pd-0-1128-2009.txt. ssh came up at 8 s and
brcmfmac loaded at 15.5 s. The signature read and chip attach worked:
BCM4329 rev 4, rambase 0, ramsize 0x60000, F1/F2 block size 64/128;
cores: SOCRAM rev 12 @18003000, ARM CM3 rev 4 @18002000, SDIO dev rev 6
@18011000.

Then brcmf_sdio_download_firmware calls brcmf_sdio_clkctl(CLK_AVAIL). With
alp_only, that rewrites the clock CSR from 0x21 (FORCE_HW_CLKREQ_OFF |
FORCE_ALP, as set at attach) to 0x08 (ALP_AVAIL_REQ, hardware clock
requests). The CSR then reads 0x48, ALP available. **The very next
backplane access hangs**: the probe's 4-byte read of chipcommon
clk_ctl_st (0x1e0). The card took the CMD53, never sent the data, and the
host hit its data timeout. The next two reads did the same, and after that
the card answered nothing. In boot #2 the 64-byte write also hung within
about 0.1 s of that same switch.

Hypothesis: once the chip is on hardware clock requests, its PMU cannot
keep or sequence the backplane clock. A missing 32 kHz LPO/ILP is the
classic cause. There is no 32 kHz property anywhere in the ADT, and the
D1946 PMU's clock outputs are not modelled in Linux; the touch path only
switches "pmuclk" (PMU GPIO0 @ 0x61).

### Probe v2 (raphael:~/brcmfmac.ko sha 00cdfdca; v1 kept as brcmfmac.k93w1.ko)

- It skips the CLK_AVAIL switch in brcmf_sdio_download_firmware, so the
  chip stays on the forced ALP clock as during attach, and re-forces it in
  the probe.
- The PMU register offsets in the state dump are fixed: res_state is
  0x60c, not 0x61c.
- It adds res_pending, max_res_mask and **pmutimer (0x614) read twice,
  50 ms apart**. pmutimer counts ILP (32 kHz) cycles, so if it does not
  move, the chip has no sleep clock.

### TRACE2 boot #5: dead at 40 s with no brcmfmac at all (2026-11-28)

boot-k93.sh got "--test." (a stray dot), so no test ran. I started it at
38 s uptime: brcmfmac's probe got CMD52 timeouts on all functions before any
of its own I/O. So the chip dies on its own sometime between ~16 s and
~38 s, whether or not brcmfmac ever touched it. That leaves open whether
boot #4's hang right after the CSR switch was the clock switch, or the same
death landing then.

PMU (regmap debugfs) at ~80 s vs the boot dump at 1.45 s: several changes.
- 0x61/0x63/0x64 bit 1: PMU GPIO 0/2/3 driven high (pmuclk, BT, WL_REG_ON).
- 0x20 bit 5 and 0x22 bit 1: z2-boot (touch) writes these at ~7.5 s.
- 0x3d 0x02 -> 0x48: the charger input limit; power_supply reports 1 A.
- Assorted status/ADC bytes.
Battery is full (4.18 V, charging), so a supply brown-out is unlikely.

### Observation boot (TRACE3, bundle 5cb01b04; trace2 kept in output/backup-trace2)

debug/sdhci-s5l8940x-trace3.c = trace2 plus a liveness monitor: a CMD52
read of CCCR 0 every 200 ms from probe to 90 s, logged on every state
change and every 25th poll ("s5ltr live t=... ALIVE/DEAD").
raphael:~/wifi-observe.sh does not load brcmfmac. It samples the PMU
regmap every second up to 95 s, logs every change, and saves both logs to
~/wifi-observe-*.txt. boot-k93.sh now takes --test, --observe or nothing,
and rejects anything else.

### Observation boot: the chip dies when EHCI is unbound (2026-11-28)

raphael:~/wifi-observe-1128-2031.txt. The liveness monitor answered every
200 ms poll until 22.09 s; from the next poll on, CMD52 timed out:

    22.486  ehci-platform 36400000.usb: remove, state 4
    22.509  first failed CCCR read -> DEAD, and it never came back

**Cause: the k93 device tree inherited p105's HSIC Wi-Fi wiring.** The USB
host PHY (otgphy) took hsic-supply = wlan_reg_on (PMU 0x64 bit 1, the same
pin wifi_pwrseq drives as REG_ON) and lpo-supply = wlan_lpo (PMU 0x6c, the
32 kHz sleep clock). Its power_off drops both. p105's /usr/bin/wifi
(started by p105-stage2 as `wifi chip`) waits 15 s for wlan0, then
power-cycles "the chip" by unbinding and rebinding EHCI, twice. That is
every later death: 22 s and 38 s in each boot, and the bad 0x3434233
signature in the old hot-reload tests.

It does **not** explain the firmware-download hang. That came at 8.4 s
(trace #1) and 15.7 s (boot #4), before the first EHCI unbind. That
remains open, and probe v2 (forced ALP, pmutimer/ILP check) has still not
met a live chip.

A trap for the fix: Bluetooth also takes wlan_lpo, as vddio-supply, and
releases it whenever hci0 is down. So the LPO needs a holder on the SDIO
side.

### Fix (TRACE4, bundle 6ba776c9; trace3 kept in output/backup-trace3)

- dts-k93ap.dts:
  - the sdio node gets lpo-supply = <&wlan_lpo>;
  - otgphy loses hsic-supply and lpo-supply;
  - EHCI loses apple,hsic-ports and the wifi@3 (usba5c,bd1a) child.
  bundle/trace4.dts is the same change on the decompiled trace dts.
- debug/sdhci-s5l8940x-trace4.c: enables the optional "lpo" supply at
  probe, before the card is powered, and holds it while bound. The same
  thing needs to go into 0004's real driver once this boot confirms it.
- The stale comment on wlan_reg_on ("the host PHY takes it as
  hsic-supply") is left for now; nothing consumes wlan_reg_on any more.

### TRACE4 boot: the LPO fix holds; the download still hangs (2026-11-28)

raphael:~/wifi-test2-mb-1_pd-0-1128-2110.txt.
- "lpo-supply (32 kHz sleep clock) on" at 2.31 s, and the liveness monitor
  saw the card alive through 13 s; no death at 22 s any more.
- brcmfmac (probe v2) loaded at 15.4 s. The signature read was fine, and
  the usual data CRC error came on chipcommon capabilities_ext (0xac),
  which brcmfmac reads unconditionally.
- Probe v2 skipped CLK_AVAIL: the CSR read 0x40 and was re-forced to 0x61.
  **The first backplane read (cc clk_ctl_st) still hung**, as did all the
  rest. So the CSR switch in download_firmware is not the trigger: the
  backplane is already broken when the download starts. Unexplained.

Earlier in brcmf_sdio_probe_attach (trace #1 order), after chip attach:
- pmucontrol read and write (RES_RELOAD);
- F0 CCCR 0xf1 (BRCM card control, WLANRESET);
- IOEN;
- **CSR = 0x00**, which drops FORCE_ALP and HW_CLKREQ_OFF.

### Hot-reset experiments on the same boot (after the hang)

- Host unbind/bind: PMU 0x64 bit 1 (REG_ON) really drops to 0x09 while
  unbound and gpio-515 goes low. BT_REG_ON (0x63, gpio-514) stays high.
- REG_ON cycled with BT on: the signature was right (0x9944329), but "RAM
  size is undetermined", meaning SOCRAM is still stuck. BT and WL both off
  for 8 s, then WL on with BT off: the signature read 0x3434233. The same
  with BT re-bound before WL: 0x3434233 again.
- The trace driver leaks its LPO enable on unbind (a regulator_put
  WARNING); the real driver needs a devm action to disable it.
Hot resets after a hang are not a clean test; only cold boots count.

### Probe v3 (raphael:~/brcmfmac.ko sha af48f0f8; v2 kept as brcmfmac.k93w2.ko)

debug/brcmfmac-k93w-probe.patch now covers sdio.c, bcmsdh.c and sdio.h:
- brcmf_sdiod_writeb() goes through k93_csr_fix(). Every CSR write keeps
  FORCE_HW_CLKREQ_OFF | FORCE_ALP (parameter k93_force_alp, default on),
  except the 0x28 init write, which brcmfmac reads back and checks.
- A k93w_state("after-attach") dump runs before the pmucontrol write, while
  the backplane is known good: PMU registers, plus **pmutimer twice, 50 ms
  apart** (a 32 kHz sanity check).

### 2026-11-28 22:47 cold boot, probe v3: the pmucontrol RES_RELOAD write kills the backplane

Result file: raphael:~/wifi-test2-mb-1_pd-0-1128-2247.txt (TRACE4 bundle 6ba776c9).
- Attach was good as before: the signature read 0x9944329, and the 0xac
  capabilities_ext read had its usual one-off data CRC error.
- **after-attach (15.41 s):** the backplane is healthy. **The ILP is running**:
  pmutimer went 0 -> 0x6749f in 50 ms. That rules out the 32 kHz clock.
  - CSR 0x61 (ALP available, forced); clk_ctl_st 0x21cc3606.
  - pmucontrol 0x00010000; pmustatus 0x01770180.
  - res_state 0x2a; min_res = max_res = pending = 0x2661e. The PMU still
    has every minimum resource pending, and only bits 1, 3 and 5 are up.
  - SOCRAM rev 12 tmlow 0x00010000 (clock on, not in reset); ARM CM3 rev 4.
- The CSR = 0x00 write that follows was rewritten to 0x21 by k93_csr_fix,
  so ALP stayed forced.
- **pre (15.53 s):** CSR still reads 0x61, yet **the first CMD53, a
  chipcommon read, times out**. Every backplane read after it fails (-110).
- Between the two dumps, brcmfmac's only backplane access is
  `pmucontrol |= RES_RELOAD << RES_SHIFT` (0x4000) at the end of
  brcmf_sdio_probe_attach. The CSR/clock theory is out: **the RES_RELOAD
  write is the trigger.** It probably makes the PMU reload its POR resource
  masks while minres resources are still pending.

### Probe v4 (raphael:~/brcmfmac.ko sha cf58a8b6; v3 kept as brcmfmac-k93w3.ko)

- New module parameter `k93_no_reload` (default on) skips the RES_RELOAD
  write and logs "k93w skipping pmucontrol RES_RELOAD write".
- With `k93_no_reload=0`, the write goes ahead, followed by a "k93w wrote
  pmucontrol" line and a k93w_state("after-reload") dump.
- The forced-ALP CSR fix from v3 is still on.

### 2026-11-28 23:26 cold boot, probe v4: no hang; block-mode CMD53 data is corrupt

Result file: raphael:~/wifi-test2-mb-1_pd-0-1128-2326.txt.
- With the RES_RELOAD write skipped, **the backplane survives**. The
  "pre" dump is all good reads, the ILP is running, and the chip stays
  ALIVE until the end of the test, past 45 s.
- RAM write/readback: 4 B @0, 4 B @0x20000, 32 B and 64 B all match.
  **128 B MISMATCHES**: the first 16 bytes are right, but a later 4-byte
  chipcommon read (clk_ctl_st) returns e6e7e4e5, which is **bytes 64..67 of
  that 128 B pattern**. Then brcmf_sdio_verifymemory says "Downloaded RAM
  image is corrupted, block offset is 0", and the download fails.
- 128 B is the first size above the F1 block size (64), so it is the first
  **block-mode** CMD53 (count 1 each, since max_blk=1). Byte-mode CMD53s
  of 64 B or less are fine. Block-mode data ends up out of step with the
  command: the tail of a block stays in the host buffer and shows up in
  the next read.
- Live retries on the same boot:
  - Reloading brcmfmac with pio_delay=1: the signature read 0x10000 (the
    SOCRAM tmlow value read just before). The stale-data lag persists
    across rmmod.
  - Rebinding the SDHCI host to re-enumerate the card: the signature read
    0x3434233 (as in the earlier hot resets). Not usable.

### Probe v5 (raphael:~/brcmfmac.ko sha de834709; v4 kept as brcmfmac-k93w4.ko)

- bcmsdh.c has a new parameter `k93_byte_mode` (default on). It clears
  `card->cccr.multi_block` in brcmf_ops_sdio_probe, so sdio_io_rw_ext_helper
  sends every CMD53 in byte mode, in chunks of at most min(F1 max_blksize,
  512). The max block sizes are logged.
- RES_RELOAD skip and forced ALP are as in v4.
- brcmf_sdiod_sglist_rw (glom, used after the firmware is up) still builds
  its own block-mode requests. That path needs the real host fix later.

### 2026-11-28 23:36 cold boot, probe v5: byte mode fails the same way; >64 B transfers are the problem

Result file: raphael:~/wifi-test2-mb-1_pd-0-1128-2336.txt.
- With block mode off, the result is identical: 4/32/64 B match, 128 B
  mismatches, and the next 4 B read returns bytes 64..67 of the 128 B
  pattern (e6e7e4e5).
- In byte mode, 128 B is a single 128 B CMD53, so **block mode is not the
  cause. Any CMD53 data phase over 64 bytes loses its second half.**
- **Working theory:** sdhci_read_block_pio() reads the whole blksz (128) on
  one BUF_RD_READY. The S5L8940X host probably makes only 64 bytes
  available per ready, so the core reads ahead of the data and the real
  tail stays in the buffer for the next transfer. That is also why every
  read after a failure is shifted, even across an rmmod.
- The real fix belongs in the host driver (per-64-byte PIO chunks, or a
  64-byte max_blk_size along with a smaller F2 block size).

### Probe v6 (raphael:~/brcmfmac.ko sha cfc7f2f1; v5 kept as brcmfmac-k93w5.ko)

- sdio.c has a new parameter `k93_max_bytes` (default 64). At the top of
  k93w_probe, after brcmfmac has set the F1/F2 block sizes, it sets
  `host->max_blk_size = 64`. sdio_max_byte_size() then caps every
  byte-mode CMD53 at 64 bytes.
- Byte mode, forced ALP and the RES_RELOAD skip are as in v5.
- A live try on the 23:36 boot was not usable: the stale tail was still
  in the host buffer, and the signature read 0x10000.

### 2026-11-28 23:46 cold boot, probe v6: 64-byte cap, still fails; the trigger is back-to-back transfers

Result file: raphael:~/wifi-test2-mb-1_pd-0-1128-2346.txt.
- The cap took effect ("capping host max_blk_size 1024 -> 64"). The
  128 B test is now two 64 B byte-mode CMD53s, and the failure is
  unchanged: the 128 B readback mismatches, clk_ctl_st reads e6e7e4e5,
  and the download verify fails.
- So **transfer size is not the cause**. Every passing test in k93w_try
  alternates one write and one read. The 128 B test is the first with
  **two writes back to back** (0x100, then 0x140) and then **two reads back
  to back**. The leaked e5e4e7e6 is byte 64, the start of the *second* half.

### Probe v7 (raphael:~/brcmfmac.ko sha c38a3cf5; v6 kept as brcmfmac-k93w6.ko)

- bcmsdh.c has a new k93w_seq(), called right after the "pre" dump. It
  issues raw sdio_memcpy_toio/fromio CMD53s to SOCRAM through kmalloc
  buffers, with no CMD52 between them (the window is set once).
- After each one it logs the SDHCI host's present state (RD_EN/RD_ACT),
  int status, block register and cmd/transfer-mode word. The host is
  ioremapped at 0x30000000 for this.
- Sequence (failures poison what follows, so the safe cases go first):
  1. 32 B: alternating write/read, then back-to-back reads.
  2. 64 B: the same.
  3. 64 B: back-to-back writes, then reads.
- Each bad read logs the first mismatch and the whole 64 B buffer.

### 2026-11-29 00:38 cold boot, probe v7: CMD53 READS RETURN THE PREVIOUS READ'S DATA

Result file: raphael:~/wifi-test2-mb-1_pd-0-1129-0038.txt.
- The sequence test settles it. A read right after a write is correct. A
  read right after a read returns **the data of the previous read**, at 32 B
  and at 64 B alike. Writes are always fine: data written back to back reads
  back correctly once it is the read after a write.
- The cold-boot "pre" register dump fits the same rule, value for value:
  each 4 B readl returned the previous readl's register. clk_ctl_st showed
  the pmucontrol word, pmucontrol showed pmustatus, and so on.
  **Most register values logged before v8 are lag artifacts**: maxres ==
  pending == minres, tmlow == tmhigh, "socram up 0".
- That also explains the old backplane hang. brcmfmac's pmucontrol
  read-modify-write for RES_RELOAD read a stale word and wrote garbage
  into the PMU.
- The lag is not timing on the bus: it is still there at 6 MHz and at
  400 kHz. The host's present state never shows RD_EN/RD_ACT after a
  transfer. Host side or chip side is still open: in the live runs where
  the lag showed, the DAT-reset step didn't separate the two.

### Live on the same boot, probe v8..v13: Wi-Fi scans

All of this was done on the 00:38 boot, with no further cold boots.
- **v8 `k93_dbl_read` (default on)**: every F1 CMD53 read (brcmf_sdiod_readl
  and the F1 skb read) is issued twice, and the second result is used.
  Whatever the lag, a read straight after a read of the same address is
  right.
  - Chip attach now enumerates the cores correctly. RAM tests at
    4..256 B all match.
  - Sane PMU values at last: clk_ctl_st 0x00010000 (ALP available),
    res_state == min_res 0x2661e, pmucontrol 0x01770180.
  - **The firmware download verifies** and the ARM comes out of reset.
    The forced ALP is dropped there (`k93_force_alp` cleared after
    set_active).
  - The 64 B host cap (k93_max_bytes) is no longer needed; it now
    defaults to 0, and probe restores max_blk_size 1024 if an earlier
    load capped it.
- **Reload artifact:** a load straight after a load whose firmware ran
  fails the 128 B test and the verify; the next load then works. This
  only affects rmmod/insmod cycles, not the first load after a cold boot.
- **F2 enable timed out (-62).** The v9 firmware console dump (rte_console
  ring via sdpcm_shared at 0x337fc) said:
  `RTE (SDIOCDCIR) 4.221.139 on BCM4329 r4 @ 37/80/80 MHz` …
  `Failed to init wireless side, err: 21`.
  The NVRAM has no `macaddr=`; iOS supplies the MAC at load time.
  Appending `macaddr=02:10:5a:05:00:10` (locally administered test
  address) to the device copy fixed it: **F2 enabled**. The ADT dump on
  workhorse has all MAC properties zeroed (not a live-boot copy).
- **6.12 needs the vendor module brcmfmac-wcc.ko.** request_module fails
  because the initramfs has no /lib/modules, so it is insmodded right
  after brcmfmac.
- **The firmware is Apple's "minioctl" build**, so many commands return
  BCME_UNSUPPORTED. Made non-fatal:
  - common.c: SET_SCAN_CHANNEL_TIME and SET_SCAN_UNASSOC_TIME;
  - cfg80211.c: per_chan_info in brcmf_construct_chaninfo, and
    SET_FAKEFRAG (frameburst) in brcmf_config_dongle;
  - cfg80211.c: BSS info **version 108** is accepted alongside 109.
    v108 is v109 without the SNR field, and IEs are found via ie_offset.
- **Result:** `wlan0` (HWaddr 02:10:5A:05:00:10), `ifconfig wlan0 up`
  works, and `iw dev wlan0 scan` returned **42 BSS, 26 on 5 GHz**, with
  signals from -48 to -90 dBm. No association tried yet: that needs
  network credentials.

### State for the next cold boot

- raphael: ~/brcmfmac.ko = v13 (47d837f9); ~/brcmfmac-wcc.ko f3f88b3c;
  brcmutil ed97d4d8; older probes kept as brcmfmac-k93wN.ko.
- ~/wifi-test2.sh (copy in debug/wifi-test2.sh; the old one is kept as
  wifi-test2.sh.pre-wcc) now does the following:
  - copies the wcc module and appends the test macaddr to the device
    NVRAM copy (the raphael original is untouched);
  - loads brcmutil, brcmfmac, then wcc;
  - waits for wlan0, brings it up and scans, logging only the BSS counts.
- The staged bundle is still TRACE4 (6ba776c9).

### Still to do for a real (non-debug) Wi-Fi

1. **Root-cause the read lag** in the S5L8940X host or the BCM4329 SDIO
   core, and fix it there (or turn the double read into a proper,
   documented quirk). The F2 frame path (sdio_readsb / sglist) is not
   double-read; frames work, which hints the lag is F1/backplane-specific.
2. Keep the RES_RELOAD skip, or re-test it now that reads are correct.
   Forced ALP is probably unnecessary once the lag is handled.
3. MAC address: put a `local-mac-address` on a brcm,bcm4329-fmac child of
   the sdio node in the dts (brcmfmac adds `macaddr=` to the NVRAM from
   it), using the device's real Wi-Fi MAC from syscfg.
4. Build brcmfmac-wcc into the initramfs /lib/modules, or as built-in.
5. Fold the minioctl tolerances into a clean brcmfmac patch: an
   "old 4329 firmware" quirk instead of blanket err = 0.
6. The real sdhci-s5l8940x: restore .real on workhorse, then add the LPO
   enable with a devm disable action.

### 2026-11-29 01:10 cold boot, v13: the lag is chip-side; the double read has to be per CMD53

Result file: raphael:~/wifi-test2-mb-1_pd-0-1129-0110.txt.
- With the double read, every register value was right from the first
  read of the boot.
- The raw sequence test lagged on this boot. **Seq 5, right after the SDHCI
  DAT-line reset, still returned the previous read's data.** A DAT reset
  clears the host buffer, so **the stale word comes from the BCM4329 SDIO
  core**, not the S5L8940X host. CMD52s between reads change nothing.
- The 128 B RAM test and the firmware verify still failed. v13 doubled the
  whole sdio_memcpy_fromio, and for >64 B that is several CMD53s (A0 A1 A0
  A1), so the second A0 follows A1 and gets A1's data.
- **v14 (raphael:~/brcmfmac.ko 037bd2b8): k93_f1_read()** reads F1 in
  chunks of <= 64 B, each one CMD53, and issues each chunk twice.
  - Live on the same boot: every RAM test matched (4..256 B), the
    download verified, F2 enabled, wlan0 appeared, and the scan found 30
    BSS.
  - The next cold boot should confirm v14 from a first load, with no
    reloads.

### 2026-11-29 01:20 cold boot, v14: wlan0 from a first load, but F2 frames corrupt

Result file: raphael:~/wifi-test2-mb-1_pd-0-1129-0120.txt.
- First load after the cold boot: the download verified, F2 enabled, wlan0
  appeared after ~6 s and came up, but the scan returned 0 BSS. The dmesg
  shows `brcmf_sdio_hdparse: HW header checksum error`,
  `escan_handler: invalid event data length` and "scan aborted".
- **The lag hits F2 frame reads too.** F2 is a FIFO and can't be read
  twice, so the double read doesn't cover it.

### Live on the same boot (dozens of reloads): what turns the lag on and off

Raw-read sequence results per load ("+" = correct, "-" = previous read's
data; X = SDHCI DAT reset, A = SDHCI RESET_ALL with clock/irq setup
restored, B = CCCR I/O abort F1, D = F1 disable+enable, E = F1 set block
size again, K = CMD52 write of SBADDRLOW with its own value, C = CMD52 read).
- `pio_delay=1` (100 us before each PIO block) does not stop the lag, so it
  is not an early BUF_RD_READY. Reading the data port 0x20 after a
  transfer returns the last word over and over.
- The F0 CCCR, the F1 0x10000-0x1001f registers and the SDIO core
  registers are **identical in lagging and clean loads**.
- **v18 skips the chipcommon capabilities_ext (0xac) read** that got a data
  CRC error on every boot (`k93_skip_capext`). Six loads in a row were
  then deterministic: `+ + X - - - A + - - X + - - A + - - …`
  - Reads are clean until the first DAT reset; **X switches the lag on**.
  - After that, A, X, B or K make *only the next* read correct.
  - D and E do nothing, and neither do C reads.
  - The lag mode survives even RESET_ALL, yet every new module load
    started clean in those six runs.
- `SDHCI_QUIRK2_CLEAR_TRANSFERMODE_REG_BEFORE_CMD` (`k93_clr_tm`, now
  opt-in) made no difference.
- **But:** v21 has the capext skip and no diagnostic sequence, so no DAT
  reset at all, and full loads *still* got 70+ F2 header checksum errors
  and 0 BSS. By the end of this boot even the first raw reads lagged. So
  the DAT reset is one trigger, not the only one, and the boot's state
  was drifting.
- Note: the v13/v14 "scan worked" live runs (42 and 30 BSS) happened
  in loads that turned out clean. The diagnostic sequence's own X step
  probably put the 01:20 cold load into lag mode before the download.

### Staged for the next cold boot

- raphael: ~/brcmfmac.ko = v23 (f1e7c2b9). It has:
  - the per-CMD53 double read (k93_dbl_read=1) and the capext skip;
  - the diagnostic sequence off (k93_seq=0) and k93_clr_tm=0;
  - RES_RELOAD skip and forced ALP until set_active, as before;
  - all the minioctl tolerances.
- The question for that boot: from a cold boot with **no** data reset
  anywhere, do F2 frames stay clean long enough to scan?
- Open: what the lag really is. Prime suspects:
  - the S5L8940X data buffer pointer handling, set off by a DAT reset;
  - an F1/F2 read-ahead in the BCM4329 SDIO core.
  - Next diagnostic idea: log the SDHCI interrupt order for one read
    in each mode (trace ring dump on demand).

### 2026-11-29 01:52 cold boot, v23: **Wi-Fi scans from a clean first load**

Result file: raphael:~/wifi-test2-mb-1_pd-0-1129-0152.txt.
- capext skipped, so there was no data CRC error and no SDHCI data reset;
  the diagnostic sequence was off.
- The RAM tests (4..256 B) matched, the download verified, and wlan0
  appeared ~2 s after insmod and came up.
- **First scan: 26 BSS, 18 on 5 GHz.** **0 F2 header checksum errors, 0
  rxfail.** Three more scans at ~50 s uptime: 31, 41, 50 BSS, still with
  0 errors.
- The remaining warnings are the expected minioctl ones
  (SCAN_*_TIME, rxchain, frameburst, PROMISC).
- **Working rule so far:** keep the SDHCI host from ever doing a data
  reset, and F1 + F2 stay clean. The F1 double read stays on as a
  safety net. Any data error, and the reset that follows it, will
  probably bring the lag back.
- Not tested yet: association, traffic, and long-run stability. The
  real root cause is still open (see the previous entry).

### 2026-11-29 ~02:00, same boot: association work (WPA2-PSK network)

Credentials lived only in /tmp/wpa.conf on the iPad (mode 600, RAM).
They are not in the repo.
- **wpa_auth / auth unsupported as iovars**, so connect failed. fwil.c now
  has `k93_legacy_retry()`: on a firmware error for a 4-byte bsscfg-0
  value it retries "wpa_auth"/"wsec"/"auth" as the numbered ioctls
  WLC_{GET,SET}_WPA_AUTH 164/165, WSEC 133/134 and AUTH 21/22.
  The firmware accepts all of these.
- **Events dropped:** SET_SSID, PSK_SUP and ROAM arrive with bsscfgidx 255
  ("invalid bsscfg index: 255"). fweh.c maps 255 -> 0 when ifidx is 0.
- **SET_SSID with status 4 (ABORT)** comes first (the firmware cancelling
  the scan), then SET_SSID/SUCCESS. brcmf_is_nonetwork took the ABORT as
  the result; it now ignores it.
- The firmware now **associates** (LINK up, SET_SSID success). Then the
  WPA2 4-way handshake fails:
  - **firmware supplicant (sup_wpa=1):** PSK_SUP status 8 / reason 14, then
    DEAUTH reason 15. It fails the same way with the PMK as 32 raw bytes
    (accepted), as 64 hex chars + WSEC_PASSPHRASE (accepted; flags 0 gives
    BCME_BADARG), and with the plain passphrase (`k93_passphrase` test
    param, mode 0) so that the firmware derives the PMK itself.
    brcmf_set_pmk now sends 32-byte PMKs as 64 hex chars + PASSPHRASE,
    as DHD does.
  - **host supplicant** (`feature_disable=8192` = FWSUP off; brcmfmac now
    sets sup_wpa=0 when not offloading): wpa_supplicant -d shows RX msg
    1/4, then TX msg 2/4, then the AP resends msg 1/4 again and again
    -> "4-Way Handshake failed - pre-shared key may be incorrect", reason 15.
  - Two independent supplicants failing the same way after a good
    association looks like a **passphrase mismatch**. The config was checked
    byte for byte against what we were given.
  - Not yet excluded: the AP rejecting M2 for a different reason. The
    target is plain WPA2-PSK CCMP, no PMF, and a mesh (several BSSIDs).
- Also seen: `brcmf_get_assoc_ies: could not get assoc req (-52)` (the
  assoc_req_ies iovar is missing; harmless so far).

### 2026-11-29 ~02:15: **Wi-Fi connected, with traffic**

- The handshake failure above was a wrong passphrase in what we were
  given; with the corrected one, wpa_supplicant (host supplicant, loaded
  with `feature_disable=8192`) reports
  `Key negotiation completed [PTK=CCMP GTK=CCMP]` and CONNECTED (5180 MHz).
- udhcpc got a lease on the LAN, and the default route goes via wlan0.
- ping 1.1.1.1 4/4 (avg 9 ms); 40x 1400 B pings to the gateway 40/40
  (avg 3.9 ms).
- 4 MiB random file from raphael over HTTP: 2.0 s (~17 Mbit/s), **sha256
  matches, 0 F2 header checksum errors**.
- Not yet re-tested: the firmware-supplicant path (sup_wpa=1) with the
  right passphrase.
- Known harmless: `brcmf_cfg80211_get_station: GET STA INFO failed, -52`
  (sta_info iovar missing), `get_assoc_ies -52`.
- **To reproduce:** v30 module; then wpa_supplicant -D nl80211 + udhcpc.
  The test script hasn't been updated to associate yet.

### 2026-11-29 02:28 cold boot: **automatic connect works**

Result file: raphael:~/wifi-test2-mb-1_pd-0-1129-0228.txt (v30 module,
`feature_disable=8192`, config from raphael:~/.k93-wifi.conf, not in the repo).
- wlan0 after ~2 s; scan 35 BSS / 18 on 5 GHz.
- **Connected after ~7 s** (5180 MHz, PTK=CCMP GTK=CCMP); DHCP ok;
  gateway ping 10/10, 0% loss.
- **0 F2 header checksum errors.** The firmware verified on the first load.
- The run log had two gateway-ping summaries run together, which I could
  not reproduce by hand. The script now writes ping output to a file and
  prints one line of each.

### 2026-11-29 ~02:40-03:10: soak test; clean build; Wi-Fi at boot; trace6 prepared

**Correction: the iPad must stay cabled.** Its root is NFS from raphael over
the USB link (`10.55.0.1:/srv/cascadia-root`, hard mount); Wi-Fi only
carries traffic. SSH over Wi-Fi works (same host key, `HostKeyAlias=10.55.0.2`).

**Soak** (debug/soak.sh; raphael ~/k93-soak.sh): 30 min on the device:
- gateway ping every 1 s;
- a 4 MiB download from raphael with a sha256 check every 2 min;
- link and error counters every minute.
Result: **PASS** -- 15/15 downloads sha256-ok (2.0-3.7 s each), 1840 gateway
replies in ~1840 s (1/s, essentially no loss), link up throughout, 0 F2 header
checksum errors, 0 CRC errors, 0 rxfail.  (The final ping summary is blank:
busybox ping prints no statistics when killed with SIGTERM.)

**Clean bundle, staged as the default** (raphael output/staging-bundle.bin
2e492fb6 + staging-loader.bin 05f92b7f; copies in output/clean1/; the
TRACE4 pair is in output/backup-trace4/):
- **Real sdhci-s5l8940x + LPO** (0004 regenerated). devm_regulator_get_optional("lpo")
  is enabled before sdhci_add_host, and disabled again by a devm action,
  so the regulator_put WARNING on unbind is gone. No trace code.
- **DT MAC:** `local-mac-address = [02 10 5a 05 00 10]` on mmc@0/wifi@1
  (trace5.dts; repo dts too). It is a PLACEHOLDER until the iPad's real
  Wi-Fi address is known. brcmfmac writes it into the NVRAM, so the
  NVRAM-append hack is no longer needed.
- **brcmfmac cleaned** (0006-k93-brcmfmac-bcm4329-apple.patch, against the
  6.12 originals). The diagnostics are gone: state dumps, RAM tests,
  seq/regdump/hregs + SDHCI ioremap, max_bytes, clr_tm, the passphrase test
  param and the max_blk_size restore. Every functional change is kept.
  Behaviour is v30's.
- **Wi-Fi at boot** (0007-k93-initramfs-wifi.patch):
  - the initramfs gets /lib/modules/6.12.0 (brcmutil, brcmfmac,
    brcmfmac-wcc, depmod'd) and etc/modprobe.d/brcmfmac.conf
    (feature_disable=0x2000);
  - init copies these, plus the 4329 firmware and BCM43291A0.hcd, into
    the NFS root at switch_root;
  - usr/bin/wifi for k93: chip_load = modprobe; reset = a driver reload,
    not an EHCI cycle.
  - The NFS root has /etc/wifi/auto and one remembered network, stored as
    a PSK and mode 600, in the wifi tool's format. So stage 2 runs
    `wifi up` at boot.
- wifi-test2.sh detects an image with Wi-Fi built in and only *observes*
  (no insmod). It logs module and option state, the MAC, connect/ping,
  and the boot wifi log with names and addresses masked.
- Note: older bundles (TRACE4) booted with /etc/wifi/auto present would
  run p105-era `wifi up` alongside the test script. Remove
  /srv/cascadia-root/etc/wifi/auto before going back to them.

**trace6 for the read-lag root cause** (alternate bundle, NOT staged:
raphael output/trace6/ b3e84f5a + loader 972be926;
debug/sdhci-s5l8940x-trace6.c):
- trace4 plus data-port *read* accounting per command: count, first word,
  and the time + present state of the first read;
- `dump_data=N` dumps the full interrupt record of the next N data
  commands.
- To use: copy trace6/* over staging-*.bin, boot, then run
  raphael:~/k93-trace6-run.sh. It swaps in the k93w22 probe module with
  k93_seq=1, so the X step turns the lag on, and captures a clean and a
  lagged read side by side.

### 2026-11-29 ~03:15: real Wi-Fi MAC in the staged bundle

- The real Wi-Fi MAC (Apple OUI 70:de:e2, which the user read off their
  router) is set **only** in workhorse ~/k93/bundle/trace5.dts. The repo's
  dts-k93ap.dts keeps the placeholder 02:10:5a:05:00:10, so a device
  identifier stays out of anything that might get pushed.
- The staged default is now raphael output/staging-bundle.bin **edead060**
  (copy in output/clean2/). The zImage is clean 768462da, the loader is
  unchanged (05f92b7f). clean1/ = the same build with the placeholder MAC.
- wifi-test2.sh's observe mode checks only that wlan0's address matches the
  device tree; it doesn't print the address.

### 2026-11-29 03:39 cold boot, clean bundle (edead060): **Wi-Fi at boot works**

Result file: raphael:~/wifi-boot-1129-0339.txt (observe mode, no insmod).
- Real sdhci-s5l8940x ("version 0x0002 caps 0x69a530b0"), mmc-pwrseq; no
  trace code.
- Stage 2's `wifi up` joined on its own: firmware verified at 9.2 s, F2
  enabled, **connected by 21 s uptime** (5180 MHz) with a DHCP address.
  brcmfmac and brcmfmac-wcc were loaded from the image's /lib/modules
  (request_module worked).
- **wlan0 uses the DT MAC** (local-mac-address, real address).
- Gateway ping 10/10; **0 F2 header checksum errors**.
- `feature_disable` reads empty only because the parameter is mode 0. The
  host-supplicant handshake shows that the modprobe.d option took effect.
- Next: the trace6 boot for the read-lag root cause. After that, re-test
  k93_force_alp / k93_no_reload off.

### 2026-11-29 03:57 cold boot, TRACE6: interrupt-level view of a stale read

Result files: raphael:~/wifi-boot-1129-0357.txt and ~/k93-trace6-1129-0358.txt.
- Wi-Fi at boot worked on the trace kernel too: connected by 20 s, ping
  10/10, 0 errors. This boot ran with **max_blk_count 65535** (no
  max_blk=1 cap).
- (The first trace run failed: `modprobe -r brcmfmac` also unloaded
  brcmutil. k93-trace6-run.sh now does `modprobe brcmutil` first.)
- k93w22 sequence (W 0x300 p1, W 0x320 p2, r 0x300, r 0x320, X, ...):
  **only seq 2 was bad**. The first read after the two writes returned
  p2, the data of the last *write*. Every later read was right, including
  after the DAT reset.
- **The trace of that bad read is identical to a good one:**
  - CMD complete at +8 us;
  - BUF_RD_READY (0x20) at +13 us, present 1fff0a02 (RD_EN + RD_ACT);
  - the CPU reads its 8 words at +15 us, *after* READY;
  - XFER complete at +18 us.
  No error and no early or missing interrupt: the host serves the
  previous transfer's block, and nothing marks it as wrong. That rules out
  early-READY or PIO-timing explanations.
- v31/v32 host-vs-chip test, 4 + 3 loads:
  - a CMD53 write of A, then a CMD52 byte-write of B to another address
    (the chip's F1 path; never through the host data buffer), then a
    CMD53 read of C.
  - In every load **only the very first read after module load was bad
    (it returned zeros)**. Every later read was right, across 6 triplets,
    with or without a DAT reset (v32). With no persistent lag, the test
    had nothing to separate. Not concluded.
- **New correlation:** every session where the lag *persisted* had the
  trace driver's max_blk=1 cap set (wifi-test2.sh legacy mode sets it
  before insmod). The two uncapped boots (clean 03:39, trace6 03:57) never
  showed it, and X no longer turns it on.
  - Suspect: the max_blk=1 path (brcmfmac max_request_size 128, so every
    F2 frame is split into 128 B requests) interacting with the S5L data
    buffer. To test: an uncapped vs mb=1 A/B on one boot.
- The clean bundle is the staged default again (edead060 / 05f92b7f).

### 2026-11-29 05:39 cold boot, TRACE6: max_blk cap A/B -- no difference

Result file: raphael:~/k93-cap-ab-1129-0539.txt (debug/k93-cap-ab.sh).
(The 05:34 boot before it was the clean bundle again, because staging
landed a minute after the flash started: another clean pass, joined in
20 s, 0 errors.)

| | A: uncapped | B: max_blk=1 |
|---|---|---|
| raw probe (k93w32, X + CMD52-write triplets) | 1/15 bad: only #1, the first-read-after-load zeros | 0/15 bad |
| 3 x 4 MiB downloads, sha256 | 3/3 | 3/3 |
| 60 gateway pings | 60/60 | 60/60 |
| F2 header checksum errors | 0 | 0 |

- **The cap is not the trigger.** Across all of the night's boots, the
  *persistent* stale-read mode appeared only on boots where the
  chipcommon capabilities_ext (0xac) read took its data CRC error, and
  the SDHCI CMD|DATA reset that follows. Since the capext skip (v18
  onward) no boot has shown it: not with the cap, not after deliberate DAT
  resets, not in the 30-min soak.
- What is left is one stale block on the first CMD53 read after each
  module load (zeros, or the last written block). The double read covers it.
- **Root cause still open.** Leads:
  1. why the 0xac read gets a CRC error at all (that register may not
     exist on ccrev 29; what the chip drives on the bus);
  2. what the S5L host's buffer state is after that error-path reset.
  Making the lag mode reappear on purpose would need the capext read back
  (k93_skip_capext=0) on a trace boot.
- The clean bundle is the staged default again.

### 2026-11-29 ~05:45: the clock workarounds are not needed (live); clean3 staged

- New parameter `k93_skip_clkavail` (was hard-coded). debug/k93-clk-test.sh
  reloads brcmfmac with given params, then `wifi up`, 3 x 4 MiB sha256
  downloads and 60 pings.
- **All three off** (`k93_force_alp=0 k93_no_reload=0 k93_skip_clkavail=0`),
  live on the 05:39 trace6 boot: loaded on try 1, wlan0 in ~2 s, firmware
  verified. 0 forced-ALP rewrites, 0 RES_RELOAD or CLK_AVAIL skips
  (they really were off). 3/3 downloads ok, 60/60 pings, 0 F2 header
  errors, 0 backplane errors. Result: raphael:~/k93-clk-1129-054414.txt.
- brcmfmac's stock clock handling (CSR -> 0 after attach, PMU RES_RELOAD,
  CLK_AVAIL before the download) is fine. Those failures were all the
  read lag.
- **clean3** = clean with all three defaulting OFF (0006 regenerated),
  real-MAC DTB. Staged default: raphael output/staging-bundle.bin
  **7c642367** + loader 05f92b7f (copy in clean3/; clean2 edead060 is the
  fallback). A cold boot of clean3 is still to come.

### 2026-11-29 05:54 cold boot, clean3: **clock workarounds confirmed unnecessary -> removed**

Result file: raphael:~/wifi-boot-1129-0554.txt (bundle 7c642367).
- Joined at boot in 20 s, DT MAC, ping 10/10, 0 F2 header errors, and
  **0 workaround markers in the whole dmesg** (no forced-ALP CSR
  rewrites, no RES_RELOAD or CLK_AVAIL skips).
- So all three are **removed from the code**, not just off by default:
  - k93_csr_fix + the brcmf_sdiod_writeb override (sdio.h is now stock);
  - the k93_force_alp clear after set_active;
  - the CLK_AVAIL skip and the RES_RELOAD skip;
  - plus the leftover mmc/host.h include and stray comments.
  0006 now covers 7 files; it applies to the 6.12 originals and reproduces
  the built sources exactly.
- **clean4** = this source (module ae52800f): staged default raphael
  output/staging-bundle.bin **72ca87a2** + loader 05f92b7f (copy in
  clean4/; clean3 7c642367 is the fallback). Its code paths are the ones
  clean3 ran with the knobs off.
- What 0006 still carries for the read lag: the F1 double read, byte mode
  and the capext skip. Then the minioctl/old-firmware tolerances and the
  F2-failure console dump.

## Final phase TODO: root cause of the SDIO read lag (deferred 2026-11-29)

Wi-Fi works without it. The workarounds in 0006 (F1 double read per CMD53
chunk, byte mode, skipping chipcommon capabilities_ext) keep it from
showing up. A real fix would let them go.

**Known**
- Symptom: a CMD53 read returns the *previous* transfer's block: the last
  read, or the last write. In the "persistent" mode, every read
  after a read lags, and F2 frames break (header checksum errors).
- At the interrupt level a stale read is identical to a good one: CMD
  complete, BUF_RD_READY, CPU reads after READY, XFER complete. No error.
  The data port simply serves the old block (trace6, 03:57 boot).
- The persistent mode has only ever appeared on boots where the
  capabilities_ext (0xac) read took a **data CRC error**, followed by the
  SDHCI core's CMD|DATA reset. With that read skipped (v18 onward), no
  boot has shown it: not with the max_blk=1 cap, not after deliberate DAT
  resets, not in the 30-min soak.
- Left over: one bad block on the first CMD53 read after each module load
  (zeros or the last written block). The double read covers it.
- Ruled out: bus clock (400 kHz to 24 MHz), PIO timing (pio_delay), early
  READY, CLEAR_TRANSFERMODE quirk, the max_blk cap, chip-side register
  config (F0/F1/SDIO core identical in both modes), and the three clock
  workarounds.

**Open questions**
1. Host or chip? Is the stale block held by the S5L8940X data buffer or by
   the BCM4329 SDIO core's F1 path? v31/v32 (CMD53 write A, CMD52 write
   B, CMD53 read C) answers this, but only while the lag mode is on.
2. Why does the 0xac read get a CRC error at all? (Does capabilities_ext
   exist on ccrev 29? What does the chip drive?)
3. What exactly does the error-path SDHCI reset leave behind, and what
   recovers from it? Every module load starts clean; RESET_ALL fixes only
   the next read.

**How to pick it up**
1. Stage output/trace6/ (TRACE6 kernel: data-port read accounting,
   `dump_data=N`).
2. Boot, then reload with the capext read back on so the lag mode comes
   back: the v32 probe module built with `k93_skip_capext=0`, or insmod
   that param.
3. Run raphael ~/k93-trace6-run.sh with the v32 probe. Compare a clean
   and a lagged read, and read the A/B/C triplets for host vs chip.
4. Candidate fixes, depending on the answer:
   - host side: a full SDHCI reset plus buffer re-sync after data errors,
     in sdhci-s5l8940x's .reset;
   - chip side: an F1 abort or dummy read after error recovery, in
     brcmfmac.

## Bluetooth (2026-11-29)

- State on the clean4 boot: hci0 up as "BCM4329C0", "BCM (003.001.013) build
  0000", and **no patchram**. btbcm asked for brcm/BCM.apple,k93ap.hcd and
  brcm/BCM.hcd, i.e. it didn't know the chip. **0003-k93-btbcm.patch had
  never been applied to the workhorse tree** (the 0x610d entry was missing).
- Live check, no reboot: BCM43291A0.hcd copied to the requested name
  (BCM.hcd), then hci_uart_bcm serial0-0 unbind/bind. Result: "BCM
  'brcm/BCM.hcd' Patch", then **"BCM43291A0 37.4 MHz Class 1.5 Olympic
  Second Module", "build 0221"**. The patchram works as extracted, and
  the pre-patch subversion **is 003.001.013 = 0x610d** (session 10's
  hypothesis confirmed). The temporary BCM.hcd was removed again.
- `/usr/bin/bluetooth on` (dbus + bluetoothd): powered. `bluetooth scan 10`:
  **2 devices found**.
- The address is the Broadcom default **43:29:1A:0A:00:00** (patched chip),
  which btbcm did not know, so it was used as-is: every k93 would share it.
- **0003 updated** (applied to the workhorse tree now, on top of 0001):
  - the 0x610d -> "BCM43291A0" entry, comment now "confirmed";
  - BDADDR_BCM43291A0_APPLE (43:29:1A:0A:00:00) in btbcm_check_bdaddr's
    defaults, so HCI_QUIRK_INVALID_BDADDR -> hci_bcm sets
    USE_BDADDR_PROPERTY -> the DT `local-bd-address` is used.
- The DT bluetooth node already has `local-bd-address = [04 00 05 5a 10 02]`
  (= 02:10:5A:05:00:04, a locally administered placeholder). Waiting on
  the iPad's real Bluetooth address from iOS; it will go only into the
  bundle dts, like the Wi-Fi MAC.
- **clean5** = clean4 + the new 0003: staged default raphael
  output/staging-bundle.bin **e5888dea** + loader 05f92b7f (copy in
  clean5/). Expected at next boot: "BCM 'brcm/BCM43291A0.hcd' Patch",
  "Using default device address", then hci0 on 02:10:5A:05:00:04.
- Not set: `bluetooth auto on` (starting bluetoothd at boot) -- the user's call.

### 2026-11-29 ~07:15: real Bluetooth address in the staged bundle (clean6)

- The clean5 boot (07:00) confirmed the 0003 fix. "BCM43291A0
  'brcm/BCM43291A0.hcd' Patch", build 0221, then "BCM: Using default device
  address (43:29:1a:0a:00:00)", which makes hci_bcm take the DT address.
  Wi-Fi joined at boot, 0 errors.
- The real BT address (read over USB from iOS lockdown, `ideviceinfo -k
  BluetoothAddress`; it is the Wi-Fi MAC + 1) is set **only** in workhorse
  ~/k93/bundle/trace5.dts, as `local-bd-address` (byte-reversed). The repo dts
  keeps the 02:10:5A:05:00:04 placeholder.
- Staged default: raphael output/staging-bundle.bin **949de074** + loader
  05f92b7f (copy in clean6/; clean5 e5888dea is the fallback). Same zImage as
  clean5.

## Battery (2026-11-29)

This already works on k93 with no k93-specific change. It uses the drivers
carried over from the iPad mini 1 port:
* `apple-hdq-battery` reads the TI **bq27540** gauge over HDQ (32a00000.hdq)
  into `/sys/class/power_supply/battery`. At first read: 98 %, 4.149 V,
  5772 of 5919 mAh (design 6583, so ~90 % health), 306 cycles, 29.6 C. The
  values are live (voltage moves between 5 s refreshes). `current_now` is
  the gauge's average current, 0x14. It reads 0 with USB in at 98 %: neither
  the FC nor the DSG flag is set, so the charger is carrying the load and
  the battery is idle (status "Not charging").
* `apple-pmu-charger` (armed on the kernel command line) raises the USB
  input limit, PMU 0x3d, from iBEC's 0x02 (~100 mA) to 1000 mA. Live,
  0x3d = 0x48, ~975 mA. `apple-pmu-usb` reports online.
* The desktop shows it: tint2's battery item on the top panel (touch
  worktree root-files/etc/k93/tint2rc).

Not yet verified on k93: an actual charge from a lower level (current
positive, status Charging) and a full discharge curve. Both need the
battery away from 98 %.

## Audio: survey (2026-11-29)

The k93 is a different design from the p105 (iPad mini 1), so
sound/soc/apple/s5l-audio.c does not apply as is. p105 drives two CS35L19
smart amps from MCA0. The k93 ADT has **no amps and no MCA**: a single
codec on classic I2S.

| part | where (ADT) | notes |
|---|---|---|
| CS42L63 codec | i2c0 0x4a (`audio-control,cs42l63`) | reset PMU GPIO 13 (active low), spkr_mute SoC GPIO 0x407 = 39 (active low), IRQ GPIO 15, `lineout2-spkr` (speaker on line-out 2), spkr-gain-db 6 |
| audio data | i2s0, 0x34190000 (`i2s-1,samsung`, v3) | DMA via CDMA (dma-parent 0x14000000), clock gate 115, `function-mclk_frequency` |
| i2s-switch | 0x3fa01000 | routes i2s0 to the codec pins (`function-i2s_route`) |
| headset switch | i2c0 0x3b (ts3a8235) | |
| i2s1/2/3 | | BT (highland-park), voice, reference; not needed for playback |

Live on Linux: the codec answers at 0x4a even in its current reset state
(PMU 0x6e = 0xc8; iOS has 0x0a). The device ID is regs 0x01-0x03 =
`42 a6 30`, i.e. **0x42A63 rev 0x30**. That is the CS42L73's ID scheme
(0x42A73, also at 0x4a, mainline cs42l73.c), but the register map is not
the same. The 0x15 "master clock ctl" defaults sit at 0x0c/0x0e/0x10 here
and at 0x0d/0x0f/0x11 on the L73, and power ctl 0x06-0x08 differ. So
cs42l73.c is a template, not a driver.

The current dts declares the p105's CS35L19 amps at 0x40/0x41. They don't
answer (-ENXIO), which leaves s5l-audio-card deferred. They should go.

iOS: AppleCS42L63Audio (on AppleCSEmbeddedAudio / AppleEmbeddedAudio).
AppleEmbeddedAudio has `registerDump` and a `CodecRegisterData` property
(CodecRegisterDisplayBase 0x10). Plan: read it with `hwread prop`, idle
and during playback, for iOS's working codec state. A minimal Linux codec
driver can then start by replaying it.

### iOS's live audio state (2026-11-29, debug/audio/)

`hwread prop AppleCS42L63Audio CodecRegisterData` returns 250 bytes, 125
16-bit LE entries for codec registers 0x01-0x7d (entry 0 = reg 0x01 =
0x42). It is **live**. Speaker playback started at ~t=80 s in
ios-codec-play.txt, and from then on (diff: debug/audio/codecdiff.py):

| reg | idle | playing |
|---|---|---|
| 0x07 | 7f | 63 |
| 0x08 | fc | 7c |
| 0x1f, 0x20 | 19 | 00 |
| 0x21, 0x22 | 40 | 06 |
| 0x3b | 03 | 01 |
| 0x45 | 3f | 00 |
| 0x49 | 7f | 40 |
| 0x63 | 00 | 04 |

SoC side during playback (hwread dump through iOS's own mappings,
ios-audio-mmio-playing.txt):
* I2S0 0x34190000: CLKCON 0x181, TXCON 0x03000081, TXCOM 0x01feca06.
* i2s-switch 0x3fa01000: +0x00 = 0x44, +0x30 = 1, the rest 0.
* CDMA channel 0x1f (0x3701f000, I2S0 TX per the ADT dma-channels):
  CSR 0x02010018 (running), DCR 0x000100a6, DAR 0x00190010 (I2S0 +0x10,
  TX FIFO).
* PMGR NCOs (0x3f100110 ...): NCO 0 = 90000c00 002b1100 ebc88f80 is the
  only one on; I2S0's function-mclk_frequency names NCO index 0.
* AE2 MCS 0x341e0000: +0x10.. = 0,1,2,3,4. ACS 0x341a0000: +0x10 = 0
  (lane 0 = I2S0 ungated), lanes 1-4 = 1.

Headphones plugged in, still playing (ios-codec-headphones.txt; t=20 caught
the speaker state again):

| reg | speaker | headphones |
|---|---|---|
| 0x07 | 63 | 3b |
| 0x1d | 19 | 00 |
| 0x1f, 0x20 | 00 | 19 |
| 0x21, 0x22 | 06 | 40 |
| 0x23 | 40 | 65 |
| 0x3b | 01 | 00 |
| 0x3d | 3f | 00 |
| 0x41 | 7f | 40 |
| 0x45 | 00 | 80 |
| 0x49 | 40 | bf |
| 0x70 | 01 | c1 |
| 0x74 | 03 | 1f |
| 0x77 | 16 | 96 |
| 0x79 | 80 | 00 |
| 0x7a | ff | fc |

(0x75 9f -> b6 in both after the first plug.) So the outputs are exclusive:
line-out 1/2 vol for the speaker, 0x1d + 0x23 for headphones. 0x70-0x7a
look like jack-detect / status.

### First sound: a 440 Hz tone from the speaker, from userspace (2026-11-29)

debug/audio/i2stone.c + codecspk.sh, on clean9 Linux with no driver:
1. **I2S0 power state is PMGR 0x3f1010a0.** The k93 ADT pmgr
   device-clocks table has 44-byte entries: byte 0 = clock-gates id,
   word 3 = PS index. Gate 0x73 (I2S0) is index 0x28; its parent, gate
   0x2e, is index 0x27 (0x3f10109c, already on). The "id - 10" pattern
   that holds for SPI1/SDIO/PWM does not hold here (devclk.py prints the
   table).
2. NCO0 = 1411200 Hz (32 fs at 44.1 kHz) via s5l_nco_set's sequence. It
   reads back iOS's exact words, 90000c00 002b1100 ebc88f80.
3. AE2 ACS/MCS lane 0 = 0; i2s-switch +0x00 = 0x44, +0x30 = 1; I2S0
   CLKCON 0x181, TXCON 0x03000081, TXCOM 0x01feca06, all iOS's values.
4. GPIO 39 (spkr_mute, active low) driven HIGH.
5. Codec: iOS's speaker-playback values from CodecRegisterData, except
   0x70+ (status) and power regs 0x06-0x08, which go last (08, 07, 06).
   0x63 = 04 did not stick (reads 00).
6. CPU writes of `L16 << 16 | R16` to I2S0 +0x10, paced by the clock to
   44.1 kHz. That is a **tone heard from the speaker** (user, 2026-11-29),
   with dropouts: the pacing is blind to the FIFO. STATUS 0x00080021
   before data, 0x000800a0 while fed.

So the whole analog/digital path is understood. What's left is a kernel
driver: I2S0 DAI + CDMA channel 0x1f (s5l-audio's CDMA code), and a
CS42L63 codec driver that starts from these register values.

### Kernel driver plays (2026-11-29, clean10)

clean10 (clean9 kernel + audio DTB). `insmod snd-soc-cs42l63.ko`
("CS42L63 rev 0"), then `insmod snd-soc-apple-k93-audio.ko`, gives card 0
"iPad2", device 0 "Speaker cs42l63-0". `speaker-test -D hw:0,0 -t sine -f
440 -c 2 -r 44100 -F S16_LE -l 2` plays a tone from the speaker (user),
through CDMA channel 0x1f at real-time pace (6.0 s per period). Still to
do: autoload, a volume control, headphones/jack detect, other rates.

### Volume, rates, autoload (2026-11-29)

* **Volume = codec 0x21/0x22**, the speaker's analog gain in the CS42L73
  line-out format (SX 7-bit, 0x41 = -76 dB .. 0x0b = +12 dB). By ear:
  06 > 7a > 70, and 40 silent. 0x19/0x1a (0xe0 on iOS) change nothing
  audible. iOS's 0x06 = +6 dB matches the ADT's spkr-gain-db. ALSA
  control: "Speaker Playback Volume", 0..75, default 69 (+6 dB), set once
  at probe and no longer rewritten by prepare/shutdown.
* **Rates**: 44.1 and 48 kHz play (NCO = 32 fs); 22.05 kHz is silent. The
  hardware offers 44.1/48 only; plughw/default resample anything else.
* **Autoload**: both drivers built in (=y), bound from the DT. That is
  bundle **clean11** (sha256 a04b570c…), staged. To reload modules during
  development: unbind 34190000.audio-controller from k93-audio first (the
  card pins its own module), then rmmod.
* **Headphones: not yet.** With earphones in, codec 0x70-0x7d, the
  TS3A8235 headset switch (i2c0 0x3b: `ff 00 00 00 ff`) and GPIO 15
  (0x381) read the same as unplugged. iOS's headphone codec values give
  silence in the earphones (the speaker cuts out, as it should). The jack
  path presumably needs the switch set up; iOS has
  AppleTS3A8235HeadsetSwitch for it.

### Headphones and jack detect (2026-11-29)

* **TS3A8235 headset switch** (i2c0 0x3b; regs 0-4 read `ff 00 00 00 ff`
  on Linux, so open). AppleTS3A8235HeadsetSwitch (0x534 bytes of code,
  disassembled) writes only **register 2**: 0x40 | mode, where 1 = 0x42,
  2 = 0x43, 3 = 0x46 for our ADT (no switch-config). The chip derives
  reg 3 itself (92/61/c3, the companion values the kext computes) and
  reads reg 2 back without bit 6. By ear with plain earphones, all three
  play in both ears; mode 2 (0x43) is very quiet, presumably the headset
  (mic) wiring. **0x42** is used.
* **Jack detect**: write iOS's 0x70=01, 0x71=e0, 0x73=c0, 0x75=9f,
  0x76=8f, 0x79=80. Then **0x77 bit 7** is the jack: 0x96 in, 0x16 out.
  GPIO 15 (the codec IRQ) follows it too: 0x381 in, 0x380 out.
* cs42l63.c now polls 0x77 every 500 ms and reports an ALSA "Headphone
  Jack". On a change while playing it re-routes, with iOS's headphone
  values plus the switch at 0x42 plus the speaker muted, or the reverse.
  Tested by ear: plug in during a tone and it moves to the earphones;
  unplug and it is back on the speaker. "Headphone Playback Volume" is on
  0x23 (iOS 0x65), assumed to use the line-out format; not yet checked by
  ear.
* The switch is found by a "cirrus,headset-switch" phandle or, as now
  (no DT node), as a dummy client at 0x3b.

Bundle **clean12** (sha256 3c97a045…): both drivers built in, DT with
codec + I2S0 audio. Repo dts-k93ap.dts carries the same audio nodes
(drivers-wip/dtsaudio-src.py). The kernel sources live on workhorse
~/k93/linux-sdhci (sound/soc/apple/k93-audio.c, sound/soc/codecs/cs42l63.c,
Kconfig/Makefile via drivers-wip/kbuild-audio.py); copies in drivers-wip/.

## Buttons (2026-11-29)

The dts gpio-keys had Volume Up / Volume Down / Side Switch on GPIOs 2/3/4,
carried over from p105. The k93 ADT's /buttons node says 0x701 / 0x703 /
0x602, i.e. port*8+pin = **57 / 59 / 50**. Home (0x000 = 0) and Hold
(0x001 = 1) were already right. Polled on Linux with
tools/hwread/btnwatch.sh (touch worktree): each reads 1 at rest and 0
while pressed, so all are active low; the side switch is low in one
position. Fixed in dts-k93ap.dts and the bundle dts: **clean13**
(sha256 9057eeae…).

Also in clean13, for the X desktop: the headphone jack's input device
(registered at probe) became event0 and moved the touchscreen to event1,
which broke touch in X's hard-coded xorg.conf. p105-stage2 now runs
/etc/k93/pre-x before X, which links /dev/input/k93-touch and k93-buttons
by name, and xorg.conf uses those. /etc/k93/volkeys (started from
xsession) maps KEY_VOLUMEUP/DOWN to 3 dB steps on the live output's
control.

### Button actions, accelerometer (2026-11-29)

* Home -> openbox ToggleShowDesktop (X sees it as XF86HomePage; the binding
  is in /root/.config/openbox/rc.xml). Verified: hides and restores.
* Hold: a short press does nothing (verified). Held 2 s it powers off
  (/etc/k93/volkeys -> busybox poweroff -> p105-stage2's USR2 trap). Not
  yet tested.
* **Accelerometer = ST LIS331DLH at i2c2 (Linux i2c-1) 0x19**, the ADT's
  i2c2/accelerometer ("accelerometer,lis331dlh", WHO_AM_I 0x32). The dts
  had p105's LIS3DSH at 0x1d, which failed Who-Am-I at boot. Bound live
  with `echo lis331dlh 0x19 > .../i2c-1/new_device`, st_accel gives
  iio:device0: 1 g ~ 1000 raw. Held by the user: console upright +y,
  90 CW -x, upside down -y, 90 CCW +x, face up +z. So the chip's axes are
  the 1024x768 screen's, and the mount matrix is identity. dts fixed (next
  bundle). Live auto-rotate waits for a compositor: X's fbdev driver only
  rotates at server start.
* i2cdetect on i2c-1 shows every odd address "present". That is an artefact
  of the controller with -r, not devices (0x19 answers real reads; 0x1d
  does not).
* **Power long-press, first try: no shutdown.** volkeys ran `poweroff`
  three times, and busybox signalled PID 1 (p105-stage2, USR2 trapped).
  But in the X path PID 1 idles in a foreground `sleep 3600`, and sh runs
  a trap only after the foreground command returns. Killing that sleep
  (pid1kids.sh) made the queued poweroff run, and the iPad shut down
  cleanly. Fix in **clean14** (sha256 2c3a94a4…): `sleep 3600 & wait $!`.
  wait returns on a signal. clean14 also carries the LIS331DLH dts.

### iOS's mic state (2026-11-29, Camera app recording video)

iPad iOS 9 has no Voice Memos, so the Camera app was used in video mode.
From t=20 s in debug/audio/ios-codec-camera-video.txt the codec holds a
play+record state (the speaker values plus):

| reg | idle | recording |
|---|---|---|
| 0x06 | 1e | 0e |
| 0x08 | fc | 3c |
| 0x14 | 00 | 10 |
| 0x15 | 00 | c0 |
| 0x16-0x18 | 34 | 00 |
| 0x19-0x1b | e0 | 00 |
| 0x40, 0x48, 0x50, 0x58 | 7f | 3f |
| 0x54 | 3f | 00 |
| 0x5e | 00 | 20 |
| 0x63 | 00 | 0c (speaker-only: 04) |

SoC side during recording (debug/audio/ios-audio-mic-mmio.txt):
* I2S0 RXCON (+0x30) 0x1000, RXCOM (+0x34) 0x01feca06 (= TXCOM),
  STATUS 0x00024600.
* CDMA channel 0x20 (0x37020000, the ADT's second i2s0 dma-channels
  entry): CSR 0x02010018 (running), DCR 0x000000a4 (request 0,
  device -> memory, 16-bit), DAR 0x00190038 = I2S0 +0x38, the RX FIFO.

### Mic works (2026-11-29)

* k93-audio.c now runs both directions: playback CDMA 0x1f req 1 (DCR lo
  0xa6) to I2S0 +0x10, and capture **CDMA 0x20 req 0 (DCR lo 0xa4) from
  I2S0 +0x38**, with RXCON 0x1000 and RXCOM 0x01feca06 while running. The
  I2S0 clocks are shared and refcounted (they stay up while either is
  open; one rate for both, symmetric_rate).
* cs42l63.c applies the whole state from (playing, capturing, jack). The
  mic is cs42l63_cap (0x14 10, 0x15 c0, 0x16-0x1b 00, 0x40/48/50/58 3f,
  0x54 00, 0x5e 20), then after the route's power, 0x08 3c, 0x06 0e,
  0x63 0c.
* Test: `arecord -D hw:0,0 -f S16_LE -c 2 -r 44100` delivers real-time
  frames. **The built-in mic is mono on the LEFT slot** (right always 0).
  Silent room: mean |x| 7. Speech: mean 87, peaks ~3200 (-20 dBFS). Played
  back, the user heard their voice "audible and clear" (plus a vacuum
  cleaner).
* Gain: a tone-loopback sweep of 0x14 and 0x16 was swamped by room noise,
  so it is not yet known which register is the analog/digital mic gain.
  Meanwhile /etc/asound.conf (touch worktree root-files/) makes the default
  capture device left -> both channels through a softvol "Mic Capture
  Volume" (-10..+30 dB), and xsession sets +15 dB at login.
* Development trick: with the drivers built in, test modules need other
  driver names (k93t-audio, k93t-audio-card, cs42l63t; ~/k93/audmod on
  workhorse, sed from the real sources). Unbind the built-in devices, then
  insmod.

Bundle **clean15** (sha256 9671612b…): the capture drivers built in. Same
DT as clean14.

### Charging verified (2026-11-29)

No unplugging needed: USB input limit 1000 -> 100 mA via
/sys/class/power_supply/apple-pmu-usb/input_current_limit (PMU 0x3d
0x48 -> 0x02). The battery went to -600 mA "Discharging" (97 -> 96 % in
~10 min; log in /root/chglog.txt on the NFS root, chglog.sh in the touch
worktree tools/hwread/). Back at 1000 mA (0x3d 0x48, ~975 mA), within 10 s
it was **+340 mA "Charging"**, with voltage 4.088 -> 4.102 V over 2 min
and 96 -> 97 %. So VBUS in, the charger's input limit and the bq27540
gauge all work on k93. +340 mA into the battery at a 1 A input matches
~600 mA of system load.
* **Power long-press verified on clean14+**: held 2 s, the iPad shuts down
  by itself (user, 2026-11-29).

## First Wayland compositor (2026-11-29)

`apk add eudev seatd seatd-launch sway foot wvkbd swaybg`, then
touch worktree tools/hwread/waytest.sh. It stops X, starts udevd plus
trigger/settle, runs `seatd-launch -- sway` with WLR_RENDERER=pixman for
60 s, then restores X.
* modetest (libdrm-tests, `-M apple_sgx`): 1 connector (Unknown-1,
  connected, 1024x768@60, 159x119 mm), 1 CRTC, 1 primary plane (XR24/AR24).
  That is apple_sgx's KMS on the boot framebuffer.
* **sway runs**: the wlroots DRM backend on /dev/dri/card0 (apple_sgx)
  modesets 1024x768, with the pixman renderer. A foot terminal shows on
  screen (user).
* udev tags event1 ID_INPUT_TOUCHSCREEN. libinput (through sway) adds the
  touchscreen and gpio-keys to seat0.
* wvkbd-mobintl connects (virtual keyboard, 2 layer surfaces, "Found 2
  layers") but never draws. To debug: WAYLAND_DEBUG.
* Xwayland is not installed (needed only for X11 apps).
* seatd-launch is its own Alpine package.

### The screen was the GPU microkernel: sway displays (2026-11-29)

The first runs "showed" the frozen fbcon console. sway's commits were fine,
but apple_sgx's KMS has no display-controller code: iBoot's pipe scans
out the simple-framebuffer (0x9f6fc000), and a flip is a **copy by the
SGX 2D engine** onto it. At boot the driver logged "no apple/sgx543.fw ...
microkernel did not start: -2". With no microkernel every copy failed
("the 2D engine's copy to the screen: -19", 55 of them).

Fix: `scripts/extract-sgx-firmware.py` (cascadia repo on splinter) on the
user's iPad2,5 8.4.1 12H321 IPSW gives sgx543.fw, 92164 bytes, sha256
5f929f35…. That is p105's GPU kext, but it is the same SGX543MP2. Put in
/lib/firmware/apple/ and started with `echo 1 >
/sys/kernel/debug/apple-sgx/boot`: "microkernel is up: host[0]
0x00000001", the 2D engine on the 1024x768 framebuffer. debugfs `cmd`
fills (colour needs 0x: `fill X Y W H 0xAARRGGBB`) draw white/green/blue
blocks correctly (user photo).

**sway then shows on the panel**: the foot terminal with focus border,
the wvkbd keyboard along the bottom, typing works (69 key events; user
photo, "That worked"). Still pixman rendering on the CPU; only the
copy-to-screen is on the GPU.

Bundle **clean16** (sha256 c7894bfc…): sgx543.fw in the initramfs
(/lib/firmware/apple, which /init already lists; the file stays out of the
repo, like the Wi-Fi firmware), and the k93 /etc/asound.conf in the
initramfs. `apk add font-dejavu` for foot's monospace font.

## Sxmo (2026-11-29)

Sxmo 1.18.1 (Alpine sxmo-utils + sxmo-utils-sway + sxmo-utils-udev) runs
on the k93 as user k93 under seatd, on sway with the pixman renderer.
Photos from the user: wallpaper, clock, status bar; swipe down from the
top opens the Sys menu; swipe up from the bottom brings wvkbd; taps work.
* The first run had no gestures: lisgd recognised them, but every action
  is `setsid -f`, which busybox lacks (44 usage errors in
  ~/.local/state/superd/logs/sxmo_hook_lisgd.log). Fixed with
  util-linux-misc.
* "No deviceprofile found apple,k93ap": now
  /usr/bin/sxmo_deviceprofile_apple,k93ap.sh.
* "couldn't get bus": no system dbus. /etc/k93/session starts one.
* Date 1970: no RTC. /etc/k93/session runs ntpd once Wi-Fi answers.

**clean17** (sha256 5da33452…): p105-stage2 runs /etc/k93/session (Sxmo)
in place of X, with X as the fallback. Plus clean16's sgx543.fw and
asound.conf.

### clean17 boots into Sxmo (2026-11-29)

From a cold boot with no hands on it:
* apple-sgx: "microkernel is up" at 2.1 s, from sgx543.fw in the initramfs.
* P105: "starting /etc/k93/session" at 9.6 s. Sxmo loads
  sxmo_deviceprofile_apple,k93ap.sh. Running: sway, seatd, udevd, system
  plus session dbus, volkeys (POWER_ONLY) on gpio-keys. No Xorg.
* The clock comes from ntpd as soon as Wi-Fi answers (2026-11-29 22:20 UTC
  by 77 s of uptime).

GPU rendering next: Cascadia's Mesa SGX driver (cascadia repo mesa/, M12-M45
of docs/research/p105-mesa.md) is being built for armv7 Alpine 3.24 on
workhorse (a copy of the repo in ~/k93/cascadia; docker plus binfmt arm,
set up by the user). The GPU pack from `./cascadia gpu` (template frame,
sgx2d demos; made at p105's 768x1024 by mkpack.py's W, H) is installed in
/usr/local/lib/sgx2d.

### The GPU renders: Sxmo on wlroots gles2 (2026-11-29)

Cascadia's Mesa SGX driver (Mesa 26.1.8, cascadia repo `mesa/`, the p105
work) runs **unchanged** on the k93. It was built for armv7 Alpine 3.24 on
workhorse: a copy of the repo in ~/k93/cascadia, docker after the user added
the user to the docker group and registered tonistiigi/binfmt arm, about 50 min
under qemu. It lives in /usr/local/lib/sgx-mesa on the NFS root. The GPU
pack is made by `./cascadia firmware` + `./cascadia gpu` from the iPad2,5
12H321 IPSW (mkpack's W, H = 768x1024, p105's; fine so far).
* `sgx-gl glclear 3`: "PowerVR SGX543MP2 / OpenGL ES 2.0 Mesa 26.1.8 /
  Project Cascadia", 185 ms a clear with read-back, 0 wrong.
* gltri 11/11, glfs 40/40, gltex 14/14.
* sway with WLR_RENDERER=gles2 and LD_LIBRARY_PATH=/usr/local/lib/sgx-mesa/lib
  maps Cascadia's libEGL / libGLESv2 / libgallium / dri_gbm. Sxmo draws on
  the GPU ("Looks good", user photo). /etc/k93/session now makes this the
  default (/etc/k93/renderer = pixman for the CPU).

## tofi as Sxmo's menu, with touch (2026-11-30)

tofi was suggested as a faster menu than bemenu. It is faster, but tofi
0.9.1 has **no touch or click input**: it binds wl_pointer only to hide the
cursor. On the k93 (no keyboard but wvkbd) it could not be tapped. So it is
patched: `sxmo/tofi/0001-tofi-touch.patch` (+219 lines).
* Both text backends (pango, harfbuzz) record where each drawn result
  starts along the list (`entry->result_pos[]`, `result_end`).
* A `wl_touch` listener (seat v7, all 7 events): lifting the finger within
  24 px of where it went down is a tap; the result under it is selected and
  submitted. A row's hit area runs from half a `result-spacing` above it to
  half above the next. A tap on the prompt/input does nothing. A drag of
  60 px or more along the list turns the page (up = next).
* A left click (pointer) works like a tap.

Built for armv7 Alpine 3.24 on workhorse in docker (`sxmo/tofi/build-in-docker.sh`;
needs musl-fts-dev), installed as **/usr/local/bin/tofi** (+ tofi-run,
tofi-drun links) so Alpine's /usr/bin/tofi (apk add tofi) stays and an
upgrade does not overwrite it. Note busybox `pkill -x tofi` does not match
it (argv[0] is the full path); use `kill $(pidof tofi)`.

Tested with injected touches (`sxmo/tofi/evgest.c`, /usr/local/bin/evgest:
writes MT events into /dev/input/event1; ABS 0..4096 maps 1:1 to the
1024x768 surface) and `tofitest.sh`. tofi prints its pick:
* taps on 10 heights: input line -> nothing; each row -> its item; the last
  row runs to the bottom edge;
* swipe up then tap row 1 -> item 11 (page 2); swipe down on page 1 -> stays;
  a 15 px drag is still a tap.

Sxmo: `/usr/local/bin/sxmo_dmenu.sh` comes before /usr/bin on the session's
PATH. With SXMO_MENU=tofi it runs tofi with `/etc/k93/tofi.conf`
(sxmo/tofi/tofi.conf: full screen, Sxmo's colours, rows ~56 px apart, and the
DejaVuSansM Nerd Font *file*, so tofi uses harfbuzz directly and has Sxmo's
icon glyphs). It translates Sxmo's flags: -p -> --prompt-text, -l ->
--num-results; -i, -I/--index, -H, -L are dropped. Otherwise it execs Sxmo's
own script. **The switch is /etc/k93/menu** (first word: `tofi`, or
`bemenu`), read by the wrapper on every call, so it takes effect at once
with no session restart. (A first version set SXMO_MENU=tofi in the device
profile instead; that needs a new session, so it was taken out again.)
`livetest.sh` opens the main menu with the running session's environment
and reports which menu came up.

**Hazard:** Sxmo's own `sxmo_dmenu.sh close` runs `pkill "$SXMO_MENU"`. With
SXMO_MENU empty that is `pkill ""`, which kills every process of the user.
A broken test did exactly that and ended the Sxmo session (2026-11-30
14:51, "Sxmo exited (143)"). Always import the session's environment before
calling Sxmo scripts by hand.

Restarting Sxmo by hand, as root: kill the last manual start's volkeys
(POWER_ONLY), then `setsid /etc/k93/session </dev/null >/dev/null 2>&1 &`.
stage2 had already fallen back to X at boot (+2174 s) and is only sleeping,
so nothing else competes for the display.

Timing to the first full-size frame (`e2e.sh` + `firstframe.awk`; tofi
first commits a 1x1 dummy surface to learn the scale, so "first attach"
undercounts it; an earlier measurement made that mistake):

| | bemenu | tofi (patched) |
|---|---|---|
| menu alone, 30 items | 610-660 ms | 185-205 ms |
| Sxmo main menu (sxmo_appmenu.sh), end to end | 940-1400 ms | 640-685 ms |

About 300 ms saved on every menu. Most of what is left (~450 ms) is Sxmo's
shell scripts before the menu starts.

grim fails here ("no supported format found", screencopy under the gles2
renderer), so no screenshots; a photo is needed for the look.

## Every Sxmo menu item mapped, or hidden when there is no hardware (2026-11-30)

The user tapped Bluetooth in the (tofi) main menu and gestures stopped. The
Bluetooth menu ran `bluetoothctl list` with no bluetoothd: it waits forever,
and the open gesture chain (inputhandler -> sxmo_appmenu.sh ->
sxmo_bluetoothmenu.sh) held every later gesture. Killing that chain freed
them. The user asked for Bluetooth to work, and for every menu item that can
map to map.

Tested without hands: a stub `sxmo_dmenu.sh` (sxmo/tofi/stub_dmenu.sh) on
PATH logs each menu (prompt and items) and answers menu N with `PICK_N`.
`menutry.sh [PICK_1=..] -- CMD` runs CMD with the live session's environment.

**Bluetooth**
* `apk add bluez`. The /usr/bin/bluetoothctl already there belonged to no
  package (kept as /root/bluetoothctl.unowned.bak).
* /etc/k93/session starts /usr/lib/bluetooth/bluetoothd after the system bus
  (sxmo/system/session.diff-2026-11-30). The controller comes up powered on
  70:de:e2:xx:xx:x6, the real address from the DT. k93 may use it (bluez's
  default D-Bus policy allows sending to org.bluez).
* There is no OpenRC (stage2 is init), so sxmo_bluetoothtoggle.sh's
  `rc-service bluetooth start|stop` failed. /usr/local/sbin/rc-service is a
  k93 shim that handles only `bluetooth` (bluetoothd start/stop/restart/status);
  /usr/local/sbin/rc-update is a no-op (sxmo/system/). doas's PATH has
  /usr/local/sbin first. Config > Bluetooth toggle: off -> rfkill blocked,
  bluetoothd stopped; on -> unblocked, bluetoothd running, Powered: yes.
* sxmo-utils-audio-bluetooth-pipewire (pipewire-spa-bluez) for audio.
* The menu opens; Discovering starts a scan. **No devices found** in a 20 s
  scan: BCM4329 is Bluetooth 2.1 (classic only, no BLE), so it sees only
  devices in pairing mode. RX not proven yet: needs a device in pairing mode.
* Do not test sxmo_bluetoothtoggle.sh with an argument it doesn't know (e.g.
  `--help`): anything else toggles. That blocked Bluetooth once and hid the
  menu entry, which shows only while rfkill says unblocked.

**Other fixes**
* All Apps: `j4-dmenu-desktop` (the entry appears when it is installed).
* Files opens files: `xdg-utils`. Help (`man sxmo`): `mandoc sxmo-utils-doc`.
* Binaries: Sxmo's sxmo_brun.sh has no tofi case (it did nothing).
  /usr/local/bin/sxmo_brun.sh (sxmo/tofi/sxmo_brun.sh) runs tofi-run with
  /etc/k93/tofi.conf, following /etc/k93/menu like the dmenu wrapper.
* Change Timezone: `alpine-conf tzdata` (setup-timezone). Set Etc/UTC through
  the script: /etc/localtime -> /etc/zoneinfo/Etc/UTC.
* Autorotate: /etc/k93/session starts /usr/libexec/iio-sensor-proxy. The
  lis331dlh has no trigger, so the buffer driver fails, but polling works
  ("Has accelerometer ... tilt: face-up" lying flat, z ~ 1 g). Claiming it
  needs polkit's net.hadess.SensorProxy.claim-sensor; Sxmo's rule allows group
  plugdev, so `addgroup k93 plugdev` (polkit reads /etc/group per request; no
  restart needed).
* Hidden for no hardware, by a device hook
  (~k93/.config/sxmo/hooks/apple,k93ap/sxmo_hook_contextmenu.sh,
  sxmo/hooks/): it runs Sxmo's own hook and drops entries by the command
  they run: Dialer, Texts, Contacts, Modem (no modem); Flashlight (no torch;
  Sxmo's check is always true because the status is cut's); Stylus; Adaptive
  Brightness (no light sensor); Auto-suspend (no suspend: /sys/power/state
  empty); Switch WM (only sway's Sxmo installed).

**Checked working** (in the session environment): Scripts, Apps, All Apps,
Binaries, Files, Audio (pipewire card, volume, mute), Windows, Config,
Power, Help; Brightness up/down (2047 -> 1945 -> 2047 on apple-pmu-wled);
Rotate (sway transform normal -> 90 -> normal); Lock, Screen off (backlight
0), Unlock (back to 2047); Timezone; Bluetooth toggle.

**Not mapped yet**
* Networks: Sxmo's menu is NetworkManager (nmcli). The k93's Wi-Fi is
  wpa_supplicant + udhcpc from the initramfs, and the NFS root runs over
  usb0. The user's call: NetworkManager on wlan0 only (usb0 unmanaged), or a
  k93 Networks menu on wpa_cli.
* Screenshot: grim fails ("no supported format found", screencopy under the
  gles2 renderer).
* Web Search: no browser installed.

**Need the user's hands:** Bluetooth pairing (a device in pairing mode),
Autorotate (tilt), whether Rotate shows on the panel, waking from screen off
with the power button.

### Wedged again: gestures off, Home not closing tofi (2026-11-30)

Bluetooth RX confirmed: the user's phone showed up in Discovering.

Then the user reported gestures dead and Home not closing menus. Two k93
scripts still assumed bemenu:
* ~k93/.config/sxmo/hooks/sxmo_hook_inputhandler.sh dropped swipes only while
  `pidof bemenu`; with tofi open, swipes reached the menu behind it. A stray
  one landed on Config > **Gestures**, which stopped lisgd (superd) and set
  ~/.cache/sxmo/sxmo.nogesture. Restored with `rm` of the file and
  `superctl start sxmo_hook_lisgd`. Now `pidof tofi bemenu`.
* /usr/local/bin/k93_home.sh closed a menu only if bemenu ran; with tofi it
  fell through to `swaymsg kill` (closed the window under the menu). Now it
  kills `$(pidof tofi bemenu)` directly. It doesn't use `sxmo_dmenu.sh close`,
  whose `pkill "$SXMO_MENU"` kills everything with an empty SXMO_MENU. The
  wrapper puts sway back in its default mode when tofi exits.
Copies: sxmo/hooks/sxmo_hook_inputhandler.sh, sxmo/system/k93_home.sh.

Tested in the live session: hook "downtopedge" -> tofi, sway mode menu; a
second swipe while it is open returns in 61 ms with still one tofi;
k93_home.sh -> tofi gone, mode default, lisgd still up.

Gestures and Touch are now hidden from Config too (the k93 context-menu
hook): on a device with no keyboard, either one switched off has no touch
way back on.

### Simple menus: no command-line windows (2026-11-30)

The user: "Can we remove any menu item that opens as a CLI other than if there
is a 'Terminal' menu item. I want that to be a very deliberate choice. lets
keep the menus simple." The k93 context-menu hook
(sxmo/hooks/sxmo_hook_contextmenu.sh) now drops every entry whose command
runs sxmo_terminal.sh, plus the menus that lead to CLIs (Binaries, Files,
Hooks, Scripts), and adds one **Terminal** entry to the main menu. A k93
sxmo_hook_apps.sh drops terminal apps; Apps disappears when nothing is left
(today it had only Vim).

Menus now (checked with the stub):
* Sys: Bluetooth, Networks, Audio, Windows, Terminal, Config, Power
* Config: Brightness up/down, Toggle Bar, Bluetooth, Change Timezone,
  Auto-screen-off, Autorotate, Rotate
* Power: Lock, Lock (Screen off), Logout, Reboot, Poweroff

Home and terminals: Sxmo shows the keyboard with every terminal, and
k93_home.sh dealt with the keyboard before the window, so closing a terminal
took two presses. Now: menu -> close it; a focused window (`swaymsg -t
get_tree | jq`, type con/floating_con) -> close it and put the keyboard
away; no window -> put the keyboard away. Tested: terminal + keyboard -> one
press, both gone; keyboard only -> gone.

Still opening a terminal, pending the user's call: the Bluetooth menu's
connect/pair/trust/remove (expect scripts in sxmo_terminal.sh), and Change
Timezone (shows its result in a terminal).

### Bluetooth, Networks, Timezone without a terminal (2026-11-30)

The user chose: rewrite Bluetooth without the CLI, Timezone without the
terminal, and a k93 Wi-Fi menu (not NetworkManager). Each is a k93 script in
/usr/local/bin that comes before Sxmo's on PATH (sxmo/menus/):
* **sxmo_bluetoothmenu.sh**: "Bluetooth (off)" -> Turn on; else Scan (12 s,
  notification) and the named devices (· connected / · paired). A device:
  Connect/Disconnect, Pair, Trusted on/off, Remove, each one bluetoothctl
  command; the result is a notification. Pair uses `--agent NoInputNoOutput`
  (SSP just works: confirm on the phone). Unpaired devices drop off the list
  ~30 s after a scan (bluez's temporary-device timeout).
* **sxmo_networks.sh** + root helper **/usr/local/sbin/k93-wifi**
  (sxmo/system/, via doas): status line (SSID · IP), Scan & connect (signal
  bars, lock, · saved), Forget (asks Yes/No). A new secured network asks
  for its password in a one-line tofi at the top (`--hide-input`,
  `--require-match=false`), with wvkbd below it. k93-wifi works on the boot
  bundle's wpa_supplicant (wpa_cli -p /run/wifi/ctrl): add_network,
  select_network, wait up to 25 s for COMPLETED on that SSID, `enable_network
  all`, then udhcpc renew (SIGUSR1). A network that fails is removed again.
  Networks added are kept in /etc/k93/wifi-networks.conf (0600: hex SSID, TAB,
  wpa_passphrase's 64-hex PSK or NONE; never the typed passphrase).
  /etc/k93/session runs `k93-wifi restore` at start. Forgetting the boot
  network lasts until the next boot.
* **sxmo_timezonechange.sh**: region, then zone (Back), `doas setup-timezone
  -z`, notification; the prompt shows the current zone.

Tested (stub menus and direct):
* Wi-Fi: status HomeWiFi · 192.168.1.47; the scan lists 11 networks.
  Rejoining saved HomeWiFi: 3 s, same address. A nonexistent SSID with a
  password: "could not join" after 25 s, the network removed, back on
  HomeWiFi (gateway ping OK). Store -> restore -> forget of a test entry.
  The password prompt starts and waits, the keyboard opens and closes with it.
* Bluetooth: Scan runs (nothing discoverable at the time); off -> "Turn
  Bluetooth on" -> unblocked, bluetoothd running, Powered: yes.
* Timezone: Europe -> Back -> UTC: notification, /etc/localtime ->
  /etc/zoneinfo/UTC, no terminal opened.

Not tested yet (the user's hands): pairing/connecting the phone; typing a
password for a new network.

Seen in passing: /run/wifi/wpa_supplicant.conf (from the bundle) is mode
0644, so any user can read the boot network's PSK hash.

### Wi-Fi lost after Forget; Autorotate died (2026-11-30)

* The user tested Forget on HomeWiFi (the boot network), then rejoined it:
  both joins failed after 25 s ("could not join", sxmo.log 09:43/09:44), and
  wpa_supplicant was left INACTIVE with no networks (no DNS: apk failed).
  Restored without the password: the boot config's hex SSID and hashed PSK
  went into /etc/k93/wifi-networks.conf, then `k93-wifi restore` + `connect`:
  joined in seconds, DNS fine. So the join code works with the right key; the
  likely cause is a mistyped hidden password on wvkbd. HomeWiFi is now in the
  store as well, so it survives a Forget plus reboot.
* tofi asserts on a keymap that is not XKB_V1 (main.c:145, wl_keyboard_keymap)
  when wtype types into it; wvkbd typing reached k93-wifi, so wvkbd is not
  affected. Not fixed yet.
* Autorotate: the user's job had died (job file pid gone, no monitor-sensor).
  Restarting it and toggling it through the Config menu both keep it alive;
  the sensor claim works as k93. A logger (/tmp/rotwatch.sh -> /tmp/rotwatch.log)
  records orientation, sway transform and job liveness while the user tilts.
* Settings app: Python + GTK3 (py3-gobject3 installed): 2.4 s to the first
  frame warm, 5.3 s cold.

## Settings app (2026-11-30)

The user: "is there a way to have this as a settings app and not a menu. I
really do not like how the menu disappears, has the little popup while its
thinking, looks wedged, and then pops back up when its done". Built with
Python + GTK3 (py3-gobject3, py3-cairo), preloaded, as chosen.

* sxmo/settings/k93_settings.py -> /usr/local/lib/k93-settings/; launcher
  sxmo/settings/k93-settings -> /usr/local/bin/. One window (app_id
  k93-settings, dark theme, touch-sized CSS), a sidebar of pages:
  - Wi-Fi: status, Scan, networks (bars, Connected/Saved/Secured), Connect;
    a new secured network opens a password box in its row (hidden, with
    Show; focusing it opens wvkbd), Forget (tap twice). Backend k93-wifi.
  - Bluetooth: on/off switch (sxmo_bluetoothtoggle.sh), Scan (12 s),
    devices with Pair / Connect / Disconnect / Remove (bluetoothctl;
    pairing with a NoInputNoOutput agent).
  - Display: brightness slider (brightnessctl, 5-100 %), Auto-rotate switch
    (sxmo_jobs autorotate), Normal/Left/Right/Upside down, screen off when
    idle (~/.cache/sxmo/sxmo.noidle).
  - Sound: output and microphone volume + on/off (wpctl).
  - Time zone: region -> zone list, doas setup-timezone -z.
  - Power: Lock, Screen off, Restart (two taps; the page warns it goes back
    to iOS), Power off (two taps).
* No blocking: every command runs in a thread; the working row shows a
  spinner and then the result in place.
* Preload: `exec k93-settings --hidden` at the end of ~/.config/sxmo/sway.
  Python + GTK take 2.4 s warm / 5.3 s cold to the first frame. The window
  stays mapped; "hidden" is sway's scratchpad. The launcher signals the
  running app (SIGUSR1), and the app runs `scratchpad show, floating disable,
  focus`. Close (its button, or Home's swaymsg kill -> delete-event) moves it
  back to the scratchpad. **Open: 130-220 ms** (unmap/map was 0.5-1.1 s).
  RSS ~36 MB.
* Main menu (k93 context-menu hook): Audio, Windows, Settings, Terminal,
  Power. Settings replaces Networks, Bluetooth and Config.
* Checking without grim: SIGUSR2 makes the app draw its window into
  $XDG_RUNTIME_DIR/k93-settings.png; SIGHUP shows the page named in
  $XDG_RUNTIME_DIR/k93-settings.page (sxmo/settings/settings-shot.sh). All
  six pages rendered with live data (the user's Pixel 9a under Bluetooth).
  Injected taps (evgest) on the sidebar switch pages. A snapshot taken right
  after a resize comes out blank (gtk_widget_draw: alloc_needed); take it
  again.

### Portrait layout; Autorotate direction (2026-11-30)

* The user: autorotate works now but turns the screen upside down from how
  the iPad is held. The lis331dlh reports an identity mount_matrix and the
  hwdb has no k93 entry. A udev rule sets ACCEL_MOUNT_MATRIX
  "-1, 0, 0; 0, -1, 0; 0, 0, 1" (x and y flipped), which iio-sensor-proxy
  reads (/etc/udev/rules.d/61-k93-accel-mount-matrix.rules,
  sxmo/system/). Proxy and autorotate job restarted. The user confirmed: rotation
  is correct in every direction.
* "the menus do not reformat well when in portrait": tofi is fine (rotated
  output: set_size 768x1024). The Settings app was not: its minimum width
  was ~876 (sidebar 230 + four rotation buttons in a row), so on the 768-wide
  portrait screen sway clipped its right side. Now a 170 px sidebar and the
  rotation buttons as a 2 x 2 grid: minimum width 675 (Wi-Fi page 464).
  Checked on the rotated screen: the window lays out at 768 (808 with GTK's
  shadow). The snapshot (SIGUSR2) now logs the window's and page's minimum
  widths to /tmp/k93-settings.log.

### clean18: the Wi-Fi config is root-only (2026-11-30)

/run/wifi/wpa_supplicant.conf was 0644: `wifi` (initramfs /usr/bin/wifi,
copied onto the root at every boot) wrote it under the default umask, so any
user could read the boot network's PSK hash. Fix (0008-k93-wifi-conf-0600.patch):
`rm -f $CONF; ( umask 077; ... > $CONF )` (the rm because an existing file
keeps its mode). Tested: an old 0644 file is replaced by a 0600 one with
the same content.

**Bundle clean18** (sha256 0c3c6d17…, loader linux-boot.bin 6c61d553…;
workhorse ~/k93/bundle/clean18): clean17 plus only that change.
* `make ... zImage` in ~/k93/linux-sdhci (35 s; GEN usr/initramfs_data.cpio).
  The wifi pulled back out of usr/initramfs_data.cpio matches the fixed
  source (b3930866…).
* The DTB is clean17's own: the last 11181 bytes of its output/zImage-dtb
  (zImage unchanged since clean17, so zImage-dtb - zImage = the DTB; magic
  d00dfeed).
* build-bundle.sh calls the unversioned arm-linux-gnueabihf-gcc, which
  workhorse does not have: run it with PATH=/tmp/armgcc:$PATH, where
  /tmp/armgcc/arm-linux-gnueabihf-gcc links to arm-linux-gnueabihf-gcc-13.
  (A run without it fails at line 47, and `| tail` hides the failure.)
* The loader changed too (DTB_PHYS 0x81b45200: the smaller zImage moved the
  DTB).
* **Staged on raphael**: ~/cascadia/repo/output/staging-bundle.bin +
  staging-loader.bin = clean18; clean17 kept in output/clean17/ (5da33452… +
  df93aa95…) to roll back.

Live (no reboot yet): the running config chmod 0600 and the root's
/usr/bin/wifi replaced with the fixed one; k93 can no longer read the
config, and k93-wifi (root, through doas) still works. clean18 is not booted
yet: the next boot (the user's) runs it.

### Menus "gone" after the reboot: Sxmo's config migration (2026-11-30)

After booting clean18 the user found the menu work gone. Nothing was lost:
at session start Sxmo runs `sxmo_migrate.sh sync`, which disables any hook
that overrides a default without the default's `# configversion: <hash>` in
its first 5 lines (renamed to *.needs-migration, notification "Config needs
migration"). The two k93 device hooks had no such line. Fixed: sxmo/hooks/
sxmo_hook_contextmenu.sh carries 8ab90a06…, sxmo_hook_apps.sh f1282bb3…
(the defaults' hashes, sxmo-utils 1.18.1). `sxmo_migrate.sh state`: "All
configuration files are up to date"; `sync` keeps them. **Any new hook that
overrides a Sxmo default needs that line.** (A Sxmo upgrade that changes a
default's hash will disable the k93 hook again until the hash is updated.)

### The -52 in the boot Wi-Fi log: no sta_info in the BCM4329 firmware (2026-11-30)

/tmp/wifi.log had "command failed: No error information (-52)" before
"Connected". -52 is -EBADE, brcmfmac's "the firmware refused". It came from
`iw dev wlan0 link` in /usr/bin/wifi (stderr not silenced): iw prints the
link, then asks for station info, and brcmf_cfg80211_get_station failed on
the firmware's missing "sta_info" iovar ("GET STA INFO failed, -52", 13
times by then). Effect: no signal or bitrate for the connected network from
iw or anything else; the link itself was fine. (/proc/net/wireless is absent
for another reason: no wireless extensions in this kernel.) The other -52s at
probe (scan channel/unassoc/assoc time, frameburst, promisc) are firmware
features this version lacks; brcmfmac logs and continues.

* 0009-k93-brcmfmac-legacy-station-info.patch: as a connected client, on
  -EBADE fall back to GET_RSSI (127) / GET_RATE (12) / GET_PKTCNTS, as the
  driver's IBSS path does. Built as a module (11 s) and tested live: wifi
  down, rmmod brcmfmac_wcc brcmfmac, the new module into /lib/modules,
  modprobe (so /etc/modprobe.d options apply), wifi up. `iw link`: signal
  -21 dBm, tx bitrate 65.0 MBit/s, no error; no new GET STA INFO lines.
  `wifi status` now shows the signal too. (`iw station dump` takes another
  path and prints nothing.)
* 0010-k93-wifi-quiet-iw-link.patch: `2>/dev/null` on the two iw link calls
  in /usr/bin/wifi ("up" and "status").

**Bundle clean19** (sha256 dbbeca34…, loader 6c61d553… = clean18's: same
zImage size): clean18 + the stripped fixed brcmfmac.ko in the initramfs
(76c7e6f0…, checked in the cpio; clean18's was 87422351…) + the quieted
wifi. Built as clean18 was (clean17's DTB, PATH=/tmp/armgcc for
build-bundle.sh). **Staged on raphael**; clean18 kept in output/clean18/.
Live on the device already (module and script); clean19 not booted yet.

### clean19 booted (2026-11-30)

Checked after the user's boot: the initramfs brcmfmac.ko is the fixed build
(76c7e6f0…); /tmp/wifi.log is only "Joining a remembered network..." and
"Connected: HomeWiFi, 192.168.1.47/22" (no -52); `iw dev wlan0 link`:
signal -20 dBm, tx bitrate 65.0 MBit/s, no error; 0 "GET STA INFO failed"
since boot; wpa_supplicant.conf 0600; both Sxmo device hooks kept (menu:
Audio, Windows, Settings, Terminal, Power); sway, lisgd, bluetoothd,
iio-sensor-proxy up, Settings preloaded. The clock is wrong for the first
seconds (no RTC) until ntpd sets it.

ROADMAP.md (new) holds what works and what is next; README.md's status is
brought up to date.

## Linux's own root on the NAND; iOS goes (started 2026-11-30)

The user: "My goal is to have IOS gone. its useless to me". They have a
Raspberry Pi Pico for checkm8, and a three-way cable (male micro-USB to the
Pico, female USB-A for the iPad's cable, female micro-USB to raphael for
power).

Cascadia's NAND work (splinter ~/cascadia/repo, docs/research/p105-nand.md,
README "Where Linux keeps its files") sets the terms:
* p105: two Hynix PPN packages, H2FMI at 0x31200000/0x31300000; Linux reads
  them from userspace (`tools/nandctl.c`, an allowlist of read-only
  opcodes), 14.6 MB/s PIO; `iosnand` serves iOS's System partition
  read-only. iBEC carries the whole read stack (h2fmi, SVFL, SFTL, HFS).
* Keeping iOS and writing the NAND is ruled out: the FTL's map is global and
  only the read path is known; a mistake takes iOS and kDFU with it.
* "Give up iOS" = checkm8 from a Pico, then the NAND as MTD + UBI/UBIFS,
  block 0 (syscfg, NVRAM, bootloaders) never touched. Not written for any
  device yet.
* Correction to ROADMAP.md: the A5 does have a boot-ROM exploit (checkm8-a5,
  driven by a Pico or Arduino + USB host shield). Every boot still starts
  from DFU over the cable.

The k93's static ADT (splinter ~/cascadia/work/adt-k93ap.bin) has
flash-controller0/disk with ce-bitmap, device-readid, ppn-device all 0 and
ppn-ftl-ver 1: iBoot fills them at boot, so the NAND type is not known yet.

### Step 1: boot from the Pico (prepared)

* Pico firmware: Legacy iOS Kit's checkm8-pico.zip (8940/8942/8945.uf2) in
  raphael ~/pico-checkm8/; **8940.uf2** (sha256 f6a10409…) is the k93's.
* The images were already built on splinter by build-firmware-k93.sh:
  iBSS.k93.patched (raw, sha256 3ef013fa…) and the ENCRYPTED iBEC
  iBEC.k93.patched.autogo.dfu (05ea1a0f…), right after checkm8 (the GID key
  is still there). Copied to raphael ~/cascadia/build/firmware-k93/ (only
  the plain kDFU iBEC was there).
* raphael ~/boot-k93-pico.sh (repo boot-k93-pico.sh): checks irecovery shows
  DFU, CPID 0x8940 and PWND, then `primepwn iBSS.k93.patched`, then
  cascadia's tools/flash.sh --skip-pwn --ibec <encrypted iBEC> (bundle +
  loader + host link as usual). flash.sh's own primepwn route is not used:
  it hardcodes the p105's build/firmware/iBSS.patched.

### Step 1 done: Linux boots from the Pico, no iOS involved (2026-11-30)

* The first attempts never pwned: the Pico's LED kept the 1 s on / 1 s off
  "waiting for a device" blink (Legacy iOS Kit wiki, checkm8-a5). Cause: a
  bad three-way (OTG Y) cable; with another one the LED flashed fast.
* One attempt failed partway (LED: two blinks, pause = "sees a device, not in
  DFU"): the iPad stayed on USB as 05ac:1227 but with garbled strings
  (iProduct "Љ", iSerial "Apple Inc.") and irecovery hanging. A force restart
  into DFU and another Pico run fixed it.
* Then: DFU with iSerial PWND:[checkm8], ~/boot-k93-pico.sh (primepwn
  iBSS.k93.patched, flash.sh --skip-pwn with the encrypted iBEC, clean19
  bundle). Linux came up: stage1, USB gadget, NFS root; in a minute Sxmo,
  Wi-Fi (HomeWiFi, -21 dBm), Bluetooth, iio-sensor-proxy, Settings
  preloaded, the menu hooks in place.
* raphael ~/k93-dfu-check.sh (repo k93-dfu-check.sh), with --watch: not
  connected / normal (05ac:129f) / recovery (05ac:1281) / DFU clean (CPID in
  iSerial) / DFU PWNED / DFU garbled / Linux running (gadget 0525:a4aa).
  Never prints ECID or serial number.

The way in no longer depends on iOS. Next: identify the k93's NAND, read-only.

### Step 2: the k93's NAND identified, read-only (2026-11-30)

Tool: Cascadia's tools/nand/nandctl.c + ppn.c (splinter ~/cascadia/repo,
unmodified; sha256 31ffd55c… / 70642b8f… / ppn.h 0bafc741…), built static on
workhorse (~/k93/nand, arm-linux-gnueabihf-gcc-13 -static, no warnings), run
as /root/nandctl on the iPad booted from the Pico. Only allowlisted read
opcodes; nothing programmed or erased.

**The controller** is the p105's: k93 ADT flash-controller0 compatible
"fmi,s5l8940x" + "fmi,s5l8920x", the same reg windows (FMI 0x31200000 /
0x31300000, FMC +0x40000, ECC +0x80000), interrupts 0x21/0x22, reset
functions 0x2f/0x31. PMGR gates 0x3f1010c4.. read 0x2ff (on).

**iBEC leaves the bus in SDR**: FMC_ON = 1 on both buses (p105: 5, DDR);
Toggle registers +0x70.. = 01ff0000 00000000 00000808 (p105 00c40000
03020100 01011d0b); CE_CTRL 0; last CMD 0x3777 (PPN 77/37). In SDR the host
clocks data, so the p105's "absent CE wedges the bus" trap (DDR, DQS) does
not apply.

**PPN, v1.0.6**: READ ID (addr 0 and 0x20) `50 50 4E 01 00 06` on CE0 of
both buses (p105 v1.5.5). Firmware (feature 0x9080) "020076P". Device
parameters ("PPN Device Info", identical on both buses):

| field (u32 at) | value |
|---|---|
| CAUs (0x10) | 4 |
| cau bits (0x14) | 3 |
| blocks / CAU (0x18) | 2048 |
| block bits (0x1c) | 11 |
| pages / block (0x20) | 256 MLC |
| SLC pages / block (0x24) | 128 |
| page-address bits (0x28) | 8 |
| bits-per-cell bits / default (0x2c, 0x30) | 1, 2 (MLC) |
| page size (0x34) | 0x2020 = 8192 + 32 spare |
| 0x38, 0x3c, 0x40 | 2, 16, 3 (not decoded) |
| timings (0xa0, ns) | tRC 20 tREA 12 tREH 5 tRHOH 20 tRHZ 100 tRLOH 4 tRP 8, tWC 20 tWH 5 tWP 8 |
| queues (0xe0) | 16 16 16 0x200 |
| 0xf0 | tRST 18 ms, tPURST 10, tSCE 1, tCERDY 10 us |

Raw size: 4 x 2048 x 256 x 8 KB = 16 GiB per package, 2 packages = 32 GiB:
a 32 GB iPad 2. Row address as on p105 (page | block << 8 | cau << 19).
nandctl's page/dump commands assume 16 KB pages (PPN_PAGE_RAW 16448): they
need 8224 for the k93 before any dump.

**Flash partition table** (`nandctl bootpage 0 0 0`, block 0 page 0 of FMI0;
status 0x40, readable in SDR): "ndrG" header; at 0x20: 0x2000 (8192 blocks
per CE = 4 CAUs x 2048); spare/remap lists at 0x30.. (pairs: 0..3, block
0x38f/0x390/0x7fa..0x7ff; not decoded yet); entries at 0x400 (tag, start,
count, flags):

| tag | partition | start | blocks | flags |
|---|---|---|---|---|
| boot | Boot Block | 0 | 1 | 0x002 |
| plog | Effaceable | 1 | 1 | 0x102 |
| nvrm | NVRAM | 2 | 6 | 0x102 |
| firm | Firmware | 8 | 8 | 0x302 |
| fsys | Filesystem (iOS's FTL) | 16 | 8176 | 0x006 |
| scfg / diag / fbbt | in the boot block | 0 | 0 | 0x001 |

So blocks 0-15 of each CE (boot, Effaceable, NVRAM, firmware; syscfg inside
block 0) are never to be written; blocks 16-8191 are iOS's FTL and will be
Linux's. Step 3 (backup): blocks 0-15 above all -- this iPad's unique data.

### Step 3: the reserved blocks backed up (2026-11-30)

nand-k93/ (repo): Cascadia's nand tools with the k93 geometry behind
-DPPN_K93 (4 CAUs, 2048 blocks, 8224-byte pages; dump's bounds from those
constants), built as /root/nandctl-k93. A test read of 8224-byte pages
(block 16 and block 2, CAU0): status 0x40, data. The p105's 4112-byte chunk
layout (metadata at 1024 of every 4 KB) does NOT hold on the k93: offset 5136
is ARM code, and the spare bytes at the end look like whitened metadata
(ADT metadata-whitening = 1). Not needed for a raw backup.

nand-k93/backup-reserved.sh, run on the iPad (Pico boot): blocks 0-15 of
every CAU on both buses (a superset of ndrG's blocks 0-15 whichever way they
map onto CAUs), block 0 boot pages 0-1 per bus, id.txt (regs, READ ID,
firmware, parameters), SHA256SUMS. 258 MB in 2 minutes, ~7.5 MB/s (PIO,
written over NFS). No read failed.

* Status bytes over 32 768 pages: 2916 x 0x40 (data), 29 340 x 0x49
  (erased), 512 x 0x45 = block 0 of CAU1 on both buses, every page retired
  (the same spot on both packages: likely deliberate).
* Repeatable: FMI0 CAU0 read again is byte-identical (sha256 ff275e7b…).
* Copies: raphael /srv/cascadia-root/root/nand-backup (the NFS root) and
  workhorse ~/k93/backups/nand-backup-k93-2026-11-30, checked 21/21 against
  SHA256SUMS (manifest sha256 6c5e2f06…).

Next, step 4: a Linux NAND driver that can program and erase -- only inside
fsys (blocks 16-8191), tried on a scratch range first.

### Step 4, part 1: PPN erase and program, read out of the k93's iBEC (2026-11-30)

Source: the k93's decrypted iBEC (splinter ~/cascadia/build/firmware-k93/
iBEC.dec, sha256 8c033bd9…), scratch work in splinter ~/k93-iop-re/nandwrite
(ibecdis.py: capstone, Thumb). **Load address 0x9ff00000** (as p105): each
function-name string has exactly one pointer to it at that base, none at
0x5ff00000/0x4ff00000. drivers/apple/h2fmi/H2fmi_ppn.c carries
h2fmi_ppn_erase_blocks, h2fmi_ppn_write_bootpage, h2fmi_ppn_process_error_list,
h2fmi_ppn_set_features; the device-parameter field names confirm the decode
in step 2 and name 0xe0..0xec: read / program / erase queue sizes (16 each),
prep_function_buffer_size (0x200).

Register offsets in the helpers (FMI base + 0x40014 CMD, +0x40018/1c ADDR0/1,
+0x40020 ADDRNUM, +0x40010 RW_CTRL, +0x40044 FMC_STATUS) are Cascadia's map.
Helpers (all addresses 0x9ff0xxxx):

| fn | what |
|---|---|
| 077fc | select CE (cached at +0x1e4) |
| 07a60 | cmd1, address, cmd2: CMD = c1 \| c2<<8, ADDR0 = row bytes, ADDRNUM = n-1, RW_CTRL 0xb, wait 0xb |
| 07e60 | cmd1 + address: RW_CTRL 9, wait 9 |
| 0788c | one command: RW_CTRL 1, wait 1 |
| 07ba4 | `79`, then 0806c |
| 0806c | status poll: FMI INTEN 0x100, STATUS_MASK 0x4040, INTMASK 0x20, RW_CTRL 0x50, wait, byte at FMC+0x48 (bit 0x10 = error) |
| 07824 | `77 7D` (RW_CTRL 3), then 0806c: per-operation status |
| 059e0 | deselect CE |
| 054c4 | h2fmi_pio_write_sector: wait FMI+0x1c & 0x18, then words to FMI_DATA (+0x14) |
| 051dc | the FIFO wait (FMI+0x1c & 0x18, with timeout) |

**Erase** (h2fmi_ppn_erase_blocks, 07ee8), per CE: for each block of a batch
(<= erase queue size) `67 <row> D7` (`6A <row> D7` for the last one), then
`79` + poll; then per block `77 7D` + poll (status bit 0x10 = failed); then
`77`; deselect. Address = a little-endian u32 row from a 12-byte entry (row
at +0, CE at +4 in h2fmi_ppn_process_error_list) -- taken to be the read row
(page | block << 8 | cau << 19) with page 0.

**Program** (h2fmi_ppn_write_bootpage, 07c..): select CE, `8A <row>`
(RW_CTRL 9), data, `17`, `79` + poll (bit 0x10 = program failed), deselect.
Boot pages add FMI_CONFIG 0xf5 (FMI BCH) and DMA, 3 x 512-byte sectors with
FMI_CONTROL 5 each. **Data in by PIO** (h2fmi_ppn_set_features, 076ca..0772e),
per chunk <= 1 KB: FMI_CONFIG 5, FMI_PIO_CONFIG (bytes << 8 & mask) | 1,
FMI_CONTROL 5, words to FMI_DATA after the FIFO wait, wait FMI_STATUS bit 1,
clear it -- the mirror of Cascadia's data out (CONFIG 5, CONTROL 3).

Opcode pattern: `0A`/`8A`/`6A` single or last operation, `07`/`67` queue
more (Cascadia saw `07` for multi-page reads); `37`/`17`/`D7` close the
address phase; `79` waits for the array; `77 7D` reads the operation status;
`77` ends.

### Step 4, part 2: the first write -- erase, program, read back all work (2026-11-30)

nand-k93/nandwr (Cascadia's ppn.c + a PPN_WRITE section: erase 6A ROW D7,
program 8A ROW <data> 17, 79 + status poll, all from the k93's iBEC; nandctl
built without PPN_WRITE still refuses them). Guards tested on the device
first: block 15 refused, CAU 4 refused, no --yes = usage only.

`nandwr test 0 0 3 2000 --yes` on FMI0 CE0 CAU3 block 2000 (deep in fsys;
read-only look first: all 256 pages erased, 0x49), with the user's go-ahead:

| step | result |
|---|---|
| save (fmi0-cau3-blk2000.before) | 0 data, 256 erased, 0 retired |
| erase | status 0x40, ok; then 0 of 256 pages not 0x49 |
| program page 0, 8224 bytes (word = offset ^ 0x6b393300 ^ blk << 16) | status 0x62 after 79 (bit 4 clear: ok) |
| read back page 0 | status 0x40, 0 of 8224 bytes differ |
| page 1 | 0x49, still erased |
| erase again | status 0x40; 0 of 256 pages not 0x49 |

TEST PASSED. The block ends as it began (erased). Program status is 0x62
(ready + bits 5 and 1), erase 0x40; bit 4 = failure, per iBEC.

The same test on FMI1 (CE0 CAU3 block 2000, also all erased before): the
same results -- erase 0x40, program 0x62, 0 of 8224 bytes differ, page 1
still 0x49, erased again after. Both packages take writes from Linux.

**Decision (user, 2026-11-30): MLC** (256 pages/block, the full ~31.75 GiB
of fsys) to maximize space; SLC mode (128 pages/block, the row's bit 23,
~half the space, no paired-page risk on power loss) is the fallback.

Next: a kernel MTD driver (H2FMI + PPN: read, program, erase, PIO first),
exposing fsys (blocks 16-2047 of each CAU, both buses) to UBI.

### Step 4, part 3: a full MLC block programmed and read back (2026-11-30)

`nandwr fullblock 0 0 3 1999 --yes` (FMI0 CE0 CAU3 block 1999, all erased
before): erase; all 256 pages programmed in order (MLC's paired pages share
cells, so order matters), each with its own pattern (word = offset ^ page<<16
^ block<<24 ^ 0x6b39); every page read back and compared; erase again.

| | result |
|---|---|
| program 256 pages (2 MiB + spare) | 0.57 s, 3.70 MB/s, 0 failed, status 0x62 every page |
| read back + compare | 0.24 s, 8.91 MB/s, 0 pages differ, all status 0x40/0x42 |
| erase before / after | 0x40; 0 of 256 pages not 0x49 after |

FULL-BLOCK TEST PASSED. Userspace PIO through /dev/mem, one page at a time:
a kernel driver (and DMA later) has this as its floor. MLC works for whole
blocks; next is the kernel MTD driver.

### Step 4, part 4: a kernel MTD driver -- k93-nand works through MTD (2026-11-30)

drivers-wip/ppn-mtd/k93-ppn-mtd.c (out-of-tree module, built on workhorse
~/k93/ppn-mtd against ~/k93/linux-sdhci; no warnings; vermagic 6.12.0).
MTD, UBI, UBIFS (LZO, ZSTD) are already built into the kernel (Cascadia
planned for this); UBI fastmap is not. mtdchar exists (/dev/mtdN).
* One mtd_info "k93-nand": iOS's old FTL area, blocks 16-2047 of every CAU
  on both buses = 16256 erase blocks of 2 MiB (31.7 GiB), writesize 8192,
  no OOB (spare written 0xff). eb -> (bus, CAU, block): bus = eb / 8128,
  CAU = (eb / 2032) % 4, block = 16 + eb % 2032. Blocks 0-15 are not mapped.
* Sequences as ppn.c / nandwr (read 0A..37 + 77 7D + 7A; program 8A..17 +
  79; erase 6A..D7 + 79 + 77 7D + 77), readl/writel, polling with ktime
  timeouts, one mutex. Read status 0x40 ok, 0x49 erased (0xff), 0x42 data
  + -EUCLEAN (UBI scrubs), anything else -EBADMSG. isbad = page 0 status
  0x45 (cached); markbad in memory only.
* Probe refuses unless READ ID = PPN v1.0.6 and the parameter page =
  4/2048/256/8224 on both buses, and the FMI clock gates are on. Loaded on
  clean19: "bus 0/1: PPN v1.0.6, 4 CAUs x 2048 blocks x 256 pages of 8224
  bytes; 16256 erase blocks of 2048 KiB: 32512 MiB".

**Trap found: Cascadia's read-only p105 driver is built in too**
(drivers/mtd/devices/mtd-apple-h2fmi.c, CONFIG_MTD_APPLE_H2FMI=y). The k93
dts carries the p105's node (flash-controller@1200000, "apple,s5l8940x-fmi"),
so it binds at boot as mtd0-3 "apple-nand0..3" with the p105's geometry (4
MiB erase blocks, 1064 blocks/die) -- wrong for the k93, and a second driver
with its own lock on the same controller (Cascadia's "two processes on one
bus" wedge). It is read-only and has no background work. Unbound at runtime
(echo 31200000.flash-controller > /sys/bus/platform/drivers/apple-h2fmi/unbind);
the node has to be disabled (or taken over by k93-nand) in the next bundle.

Test through MTD (mtd-utils: flash_erase, nandwrite, dd from /dev/mtd4) on eb
8079 = FMI0 CAU3 block 1999: read 10.7 MB/s (was all 0xff); erase; nandwrite
2 MiB of random data in 558 ms (~3.8 MB/s); read back identical (sha256
845b7e64…); erase again -> all 0xff. No kernel errors.

### Step 5: UBI + UBIFS on the NAND, the root filesystem copied over (2026-11-30)

**iOS's FTL area is erased: iOS is gone** (blocks 0-15 untouched and backed
up; iOS can be restored from DFU).

* `ubiformat /dev/mtd4 -y`: 85 s for 16256 blocks. 0 valid erase counters
  (iOS's data, not UBI), all set to 0. **26 bad blocks** (the PPN retired
  them, page 0 status 0x45): eb 2026-2031, 4058-4063, 10154-10159,
  12186-12191 = blocks 2042-2047 of CAU0 and CAU1 on both buses (looks
  reserved by Apple's FTL, not wear), plus eb 2927-2928 (bus 0 CAU1 blocks
  911-912).
* `ubiattach` refused: "ubi: refuse attaching mtd4 - MLC NAND is not
  supported" (UBI policy since 5.x, paired pages). **User decision: keep
  MLC, declared as plain NAND** (mtd.type = MTD_NANDFLASH), accepting that a
  hard power loss during a program can also corrupt its paired page; SLC
  mode is the fallback.
* Reloaded (now mtd0, the old apple-nand0..3 gone): ubiattach -p /dev/mtd0
  in 23 s: 16230 LEBs (31.4 GiB), 15934 available (30.8 GiB), LEB 2080768
  bytes, VID header offset 8192, data offset 16384; good PEBs 16230, bad 26,
  corrupted 0; 292 PEBs reserved for bad-block handling.
* `ubimkvol /dev/ubi0 -N rootfs -m` (30.8 GiB, dynamic); `mount -t ubifs
  ubi0:rootfs /mnt/nand` in 1 s: LZO, journal 31 MiB, media format w5/r0.
  64 MiB random: write + sync 20.6 s (~3.1 MB/s), cold read 21.6 s (~3.0
  MB/s), sha256 identical. (Reads well below the raw 10.7 MB/s: UBIFS reads
  small pieces and the driver reads a whole 8 KB page each time -- to
  optimize later: multi-page reads, DMA.)
* The NFS root (1.1 GB on raphael) copied with `rsync -aHAXx` (minus
  /root/nand-backup and /root/nandwr-test) in 229 s: 362 MB on UBIFS (LZO).
  Checksum dry run: only rootcopy.log differs (written after); 19920 files.

Booting from it (bundle clean20, next): k93-nand built in + `ubi.mtd=k93-nand`
on the cmdline (dts bootargs), the p105 flash-controller node disabled, init
trying `ubi0:rootfs` before NFS (NFS the fallback; a use-nfs file as the
escape hatch), stage2 / rescue checked for NFS assumptions (nfswatch);
later UBI fastmap.

### Bundle clean20: boot from the NAND (built and staged 2026-11-30)

Changes against clean19 (diffs in drivers-wip/ppn-mtd/clean20/):
* Kernel: k93-ppn-mtd.c into drivers/mtd/devices (Kconfig MTD_K93_PPN,
  "bool", =y; the only .config change). UBI attaches at late_initcall
  (ubi_init_attach), after the driver's device initcall.
* DTB: clean19's decompiled and recompiled with two changes only:
  bootargs + `ubi.mtd=k93-nand`; flash-controller@1200000 (the p105 node,
  "apple,s5l8940x-fmi") status "okay" -> "disabled", so the read-only
  apple-h2fmi driver no longer binds. 11181 -> 11205 bytes.
* initramfs init: a NAND-root block before the NFS block -- if
  /sys/class/ubi/ubi0 exists, `mount -t ubifs ubi0:rootfs /newroot`; it is
  the root when it has /sbin/p105-stage2 and no /etc/k93/use-nfs (the escape
  hatch); then the NFS block's post-mount steps run for it (ROOTKIND=nand
  skips the NFS mount loop). Anything else: NFS, then RAM, as before.
* stage2: the motd's root line gains a ubifs case. nfswatch (stage2) only
  writes /run/nfs-stall.txt if `stat /` hangs 30 s: harmless on UBIFS.
* The NAND root's /etc/fstab has only noauto entries.

Bundle **clean20**: staging-bundle.bin sha256 0c1fcec0…, loader e3f0b0cc…
(the DTB grew 24 bytes, so DTB_PHYS moved). zImage built in 37 s, no
warnings. Staged on raphael; clean19 kept in output/clean19/. Before the
reboot the NAND root was unmounted and UBI detached (clean).

### clean20 booted from the NAND (2026-11-30)

Pico boot of clean20. Kernel: k93-ppn at 1.2 s (both buses identified),
UBI scan, "ubi0: attached mtd0 (k93-nand)" at 25.6 s (good 16230, bad 26,
corrupted 0), UBIFS mounted at 27.5 s. Stage 1 (25.8 s -- it waits for the
UBI scan; fastmap would cut this): "P105: NAND root mounted (ubi0:rootfs)",
"switching root to ubi0:rootfs (the NAND)", "stage2 on ubifs root"; dropbear,
udev, touch, Wi-Fi, /etc/k93/session.
* / = ubi0:rootfs, ubifs rw, 364M of 30G; no NFS mounts at all.
* Sxmo up (sway, lisgd, bluetoothd, iio-sensor-proxy), Settings preloaded;
  Wi-Fi HomeWiFi 192.168.1.47, -23 dBm; motd: "the root is UBIFS on the
  iPad's own NAND".
* apple-h2fmi no longer binds (node disabled): /proc/mtd has only k93-nand.

**Untethered (2026-11-30):** the user unplugged the cable with clean20 up.
raphael no longer sees the iPad on USB; it answers over Wi-Fi (192.168.1.47,
0% loss; ssh through raphael with -o HostKeyAlias=10.55.0.2), / still
ubi0:rootfs, battery 96% Discharging, Sxmo still running. **Linux runs from
the iPad's own NAND; the cable is only needed to boot (Pico + boot chain).**

Open: UBI fastmap (the boot waits ~23 s for the UBI scan); NAND speed
(~3 MB/s through UBIFS; multi-page reads, DMA); markbad is in memory only;
the NFS root on raphael is now a stale fallback (it diverges from the NAND
root from here on).

## Pico boot dongle, phase 1 -- shelved (2026-11-30)

Goal: the Pico (RP2040; the user's boards are all RP2040s) does checkm8 and
also sends the boot chain, so raphael is not needed to boot.
* Size, measured (a throwaway build; the tree restored to clean20's config
  after -- note `touch .config` after copying a config back, or make keeps
  the old build): current zImage 28.6 MB (37.6 MB of it, uncompressed, is the
  old full initramfs); with a minimal initramfs (static busybox, init,
  sgx543.fw, BCM43291A0.hcd, brcmfmac4329 firmware: 1.7 MB) 12.0 MiB gzip,
  **8.2 MiB XZ** -> boot chain ~8.6 MB: fits a 16 MB RP2040 board, not 2 MB
  (Pico) or 8 MB.
* The 8940 Pico UF2 is Elcomsoft's "picom8" with synackuk's checkm8-a5
  payload; no published source found for that Pico build (the Arduino
  checkm8-a5 is open source). Extending it to send our files needs source.
* The user's idea: a USB stick on the dongle holding the boot chain (no
  flash-size limit, updates = copy a file). With the three-way cable that
  means a hub on its USB-A (iPad + stick); first test (not done): does the
  current firmware still pwn through a hub? Fallback: a second USB port on
  the Pico in software (PIO-USB) for the stick.
* Other options noted: a two-chip dongle (Pico pwns; a Pi Zero 2 W sends the
  chain with primepwn/irecovery), and loading the kernel from a raw NAND area
  (only iBSS + iBEC ~370 KB to send).

## Apps in the menu (2026-11-30)

The user installed jellyfin-mpv-shim and wanted to launch it from the menu.
Sxmo's Apps list is a fixed list of programs it knows.
* sxmo/hooks/sxmo_hook_apps.sh (k93 device hook) now also lists every app
  with a .desktop entry (~/.local/share/applications,
  /usr/local/share/applications, /usr/share/applications; the first of a
  file name wins), skipping Terminal=true, NoDisplay/Hidden, non-Application
  types and the X11/desktop plumbing (openbox, tint2, x11vnc, foot, xterm,
  ...). Each entry starts the app with `setsid -f`: sxmo_appmenu.sh runs a
  command with eval in the foreground, so a long-running app would hold the
  menu and the gesture lock. Apps shows in the main menu again (Jellyfin,
  mpv Media Player).
* jellyfin-mpv-shim (Alpine 2.10.0) has no .desktop file: added
  sxmo/apps/jellyfin-mpv-shim.desktop (-> /usr/local/share/applications) and
  sxmo/apps/k93-jellyfin (-> /usr/local/bin). Package gaps found: no Pillow
  (its GUI import fails: "No module named 'PIL'" -> py3-pillow installed), no
  pystray (not packaged; without it the GUI's tray process sends "die" and
  the app quits; no tray host on Sxmo's bar anyway), no shader pack ("Could
  not find default shader pack", non-fatal). conf.json: enable_gui false,
  shader_pack_enable false (original kept as conf.json.before-k93).
* With no saved login (cred.json) the console prompt gets EOF in a thread and
  the process stays: so k93-jellyfin only starts it when cred.json has a
  login, and otherwise notifies "log in once first" (Terminal ->
  jellyfin-mpv-shim). A pgrep guard ([j]ellyfin, so it does not match
  itself) stops a second copy. Menu path tested without a login: notifies,
  starts nothing.
* Test-env trap: a script that copies sway's /proc environ gets no DISPLAY /
  WAYLAND_DISPLAY (sway sets those for its children); real menu taps come
  from lisgd, which has DISPLAY=:0, WAYLAND_DISPLAY=wayland-1.

### Jellyfin: logged in by Quick Connect, cast target "iPad" (2026-11-30)

* The user's console login attempts failed (error text not captured). The
  console login itself works on the iPad: tested against Jellyfin's public
  demo server (connected, authenticated, websocket, "Successfully added
  server"; the demo login was removed again and the config restored). The
  iPad has no mDNS (`hosts: files dns`, no Avahi), so `.local` server names
  cannot work here.
* jellyfin-mpv-shim 2.10 and its API library have no Quick Connect.
  sxmo/apps/k93-jellyfin-quickconnect (-> /usr/local/bin) does it over the
  REST API with the shim's own identity (USER_APP_NAME / CLIENT_VERSION, and
  client_uuid / player_name from conf.json): /QuickConnect/Enabled,
  /QuickConnect/Initiate (code), poll /QuickConnect/Connect, then
  /Users/AuthenticateWithQuickConnect; saves cred.json (0600) as the shim
  does: the API library's record (address, Name, Id, Version,
  DateLastAccessed, UserId, AccessToken) + uuid + username. No password on
  the iPad.
* Server https://jellyfin.example.com (Jellyfin 10.11.9): the user approved the
  code on their phone; "logged in as root". k93-jellyfin started through
  sway (a real tap's environment): "User is authenticated", websocket
  connected.
* conf.json player_name "p105ap" (the hostname, inherited from the p105
  port) -> "iPad"; the server's /Sessions shows DeviceName "iPad", client
  "Jellyfin MPV Shim", SupportsRemoteControl true.

### Home did nothing with mpv in front -- Home now handled by volkeys (2026-11-30)

The user opened Apps -> mpv Media Player (an empty "No file" window) and Home
did nothing. Traced:
* evtest on event2 saw every press (KEY_HOMEPAGE, with bounce: press /
  release / press / release within ~90 ms), but sway ran no binding:
  /tmp/k93_home.log stayed empty, and `swaymsg -t subscribe '["binding"]'`
  logged nothing. (A wtype-typed XF86HomePage did trigger it -- virtual
  keyboards behave differently.)
* `bindsym --inhibited` (mpv may inhibit shortcuts) fired once, then not
  again for real presses. Not pursued further inside sway.
* Fix: /etc/k93/volkeys (the evtest reader the session starts with
  POWER_ONLY=1 for the power button) now handles KEY_HOMEPAGE itself under
  Sxmo: debounced (ignores presses within 0.4 s of the last), it runs
  /usr/local/bin/k93_home.sh as k93 with the session's XDG_RUNTIME_DIR,
  SWAYSOCK, WAYLAND_DISPLAY and KEYBOARD. Copy in sxmo/system/volkeys.
  sway's XF86HomePage bindings removed (both modes; live with unbindsym,
  commented out in ~/.config/sxmo/sway) so a press is never handled twice.
* k93_home.sh: logs every press to /tmp/k93_home.log; after the polite
  `swaymsg kill`, if the app's window (by pid) is still there ~1 s later it
  sends SIGTERM (never to the preloaded Settings app, which only hides).
* Tested by the user: Home closes mpv.
* swaymsg trap: `swaymsg unbindsym --inhibited X` fails (swaymsg takes
  --inhibited as its own option); quote the command as one argument.

### Tray icon: a dead end on swaybar (2026-11-30)

pystray (appindicator backend, libayatana-appindicator) registers with
swaybar's tray, but: the icon is a file path (/tmp/tmpXXXX, no extension;
pystray patched on the iPad to add .png, still the missing-icon face), and
appindicator menus are dbusmenu, which swaybar does not implement (no
dbusmenu in the binary; tray_bindsym ContextMenu only calls the item's own
ContextMenu, which appindicator items lack). So taps do nothing. The shim's
GUI stays off (enable_gui false); the Jellyfin browser replaces it.

### App drawer (2026-11-30)

sxmo/drawer/k93_drawer.py + k93-drawer: a GTK3 grid of the installed apps
(same .desktop rules as sxmo_hook_apps.sh, plus Settings and Terminal),
preloaded hidden like Settings (`exec k93-drawer --hidden` in
~/.config/sxmo/sway), shown by SIGUSR1 in ~60 ms. The main menu's Apps entry
opens it (sxmo_hook_contextmenu.sh). Home only hides it (k93_home.sh never
TERMs k93-settings / k93-drawer). Icons are read from the hicolor dirs
directly: GTK's theme lookup missed mpv's and the shim's. SIGUSR2 writes a
snapshot to $XDG_RUNTIME_DIR/k93-drawer.png (no screenshot tool works).
Jellyfin icon: the shim's logo.png installed as hicolor jellyfin-mpv-shim.

### Jellyfin browser (2026-11-30)

sxmo/apps/k93_jellyfin_browse.py (+ k93-jellyfin-browse, .desktop "Jellyfin";
the shim's own entry is NoDisplay now): text-only lists -- Continue Watching,
Next Up, libraries -> series -> seasons -> episodes, Back, a filter box. A
tap on a video casts it to the iPad's own shim session (POST
/Sessions/{id}/Playing PlayNow, from the resume point), starting the shim
(nice 10) if it is not running. Uses cred.json's token with the shim's exact
identity (client/device/device id/version): the server would move a token
used under another device id. No icons at all: a GtkSearchEntry's SVG
magnifier aborted the app when glycin's (bwrap-sandboxed) SVG loader failed.

### Video playback is CPU-bound -- 480-wide transcodes (2026-11-30)

No hardware decoding and software (Mesa) OpenGL. Measured in the session,
16 s of a 720x480 h264 episode: vo=gpu 86% busy, 307/384 frames dropped;
wlshm no better; mpv's fast settings 100 dropped. A server transcode to
480x318 dropped ~2%. With the CPU saturated, taps and Home presses reached
apps seconds late (one late tap cast a second episode; three Home presses
handled within a second). Now:
* shim conf.json: local_kbps/remote_kbps 700, thumbnail_enable false,
  check_updates/notify_updates false, transcode_warning false
* the shim's device profile patched to ask for Width <= 480
  (sxmo/apps/jellyfin-mpv-shim/k93-width-480.patch, applied to
  /usr/lib/python3.14/site-packages/jellyfin_mpv_shim/utils.py; an apk
  upgrade undoes it; original /root/jellyfin-mpv-shim-utils.py.orig).
  700 kbps alone kept 720x478.
* ~/.config/jellyfin-mpv-shim/mpv.conf: sxmo/apps/jellyfin-mpv-shim/mpv.conf
* the shim runs at nice 10; the browser ignores taps while a cast is sent
  and for 8 s after
Result: 480x318, ~56% busy, no A/V desync warnings.
Test trap: a shim started from an ssh shell has no WAYLAND_DISPLAY/DISPLAY
and libmpv aborts silently -- run tests through `swaymsg exec`.

### The home screen: a terminal UI (k93-dash) replaces the GTK apps (2026-11-30)

sxmo/dash/ (README there: build, preview, adding a screen). A Go + tcell
program full screen in foot on sway workspace "home", in the dryviq-tools
style (purple header art, green frame and fused rules, red sections, blue
labels, yellow status line, reverse video only under a finger).
* Why not the Bash dashboard it imitates: measured on the iPad, a Bash repaint
  of an 85x32 frame took ~1.0 s (clear 0.19, widgets ~0.6, write 0.23;
  Alpine's armv6 bash on the A9). tcell: milliseconds. UI ~9 MB + foot ~8 MB,
  against ~38 MB per preloaded GTK app.
* Touch: foot 1.27 reports taps as mouse clicks once mouse tracking is on
  (tested by the user). Targets act on release over the same target; sliders
  use drag events.
* Header: art (header.txt, or ~/.config/k93-dash/header.txt) beside or above
  the status -- Time, Battery, Wi-Fi + signal, Bluetooth, Volume, Mic
  (wpctl), Display (backlight), Location (geoclue running), Alerts (Sxmo
  notifications) -- whichever layout is shorter.
* Screens: the apps grid (.desktop apps; mpv and the shim hidden), Jellyfin
  (browse, server search, cast to jellyfin-mpv-shim, which it starts at
  nice 10), Processes (the user's processes; the UI, session, services and
  Sxmo/k93 scripts and their helpers protected; stop = TERM then KILL after
  3 s, confirmed first), Settings (Wi-Fi, Bluetooth, Display, Sound, Time
  zone, Power -- the old GTK app's pages and tools).
* Windows: apps used to open after a switch to workspace 1, showing the empty
  desktop until their window came up. Now they start on "home" and the
  watcher (sway.go, swaymsg subscribe) moves each new window to workspace 1
  and follows it; a workspace emptying (app quit, video ended) goes back home.
* Home (k93_home.sh): closes the app in front, then home if nothing is left;
  on the home screen itself it signals SIGUSR1 (back to the apps grid).
  k93-settings (the Sxmo menu's Settings) signals SIGUSR2. Sxmo's Apps entry
  runs k93-dash (which only switches to home when it is running).
* Removed: the GTK app drawer, the GTK Jellyfin browser, the GTK Settings app,
  the k93-jellyfin launcher and the shim's .desktop entry; their preloads are
  gone from ~/.config/sxmo/sway. Memory in use 222 MB -> ~118 MB.
* Built on raphael with Go in ~/sdk/go (go1.27.4, installed there for this):
  sxmo/dash/build.sh. bash was installed on the iPad (apk) only to time the
  Bash dashboard.
* Not done: the volkeys home() leaves a zombie per press (su backgrounded,
  never waited); harmless, reaped when volkeys restarts.

### The old desktop gone (2026-11-30)

"I still see it when going home from the terminal app": workspace 1 empty
showed Sxmo's wallpaper and conky clock until home came up.
* Home (k93_home.sh): when the window it closes is the last on its
  workspace, it switches to "home" FIRST and closes the window by con_id
  after -- one focus change, straight home (tested: terminal -> home).
* Wallpaper: SXMO_BG_IMG=/usr/local/share/k93-dash/background.png (16x16
  #303030, foot's background colour) in ~/.config/sxmo/profile, read by
  sxmo_hook_wallpaper.sh; pushed live with `superctl set-env` + restart
  sxmo_bg. An app quitting by itself now shows at most a moment of plain dark
  background before the watcher brings home back.
* conky: ~/.config/sxmo/conky.conf text emptied (configversion line kept, so
  sxmo_migrate leaves it); backup /root/conky.conf.before-k93.
* Tried first and dropped: superd service overrides in ~/.config/superd/
  services and /usr/local/share/superd/services -- `superctl reload` kept
  loading /usr/share's files; restarting superd would take audio down.

### Sxmo trimmed: no top bar, no gestures, the home screen's own keyboard (2026-12-01)

The user: the top bar duplicates the header; gestures are not needed (the
menu is the home screen); "can we make a widget ... that can replace the
keyboard? ... rotation no longer works and the switch does not bring up the
keyboard". Prepared while the iPad was off:
* Keyboard (sxmo/dash/keyboard.go): a 4-row grid docked above the status
  line, its lines fused with the frame; letters / 123 symbols, one-shot ⇧, ⌫,
  space, Done. Screens open it with a target (u.kbOpen). Jellyfin search and
  the Wi-Fi password use it; wvkbd stays only for apps (the Terminal, which
  Sxmo opens with wvkbd up). Why the old way broke: k93_kbswitch.sh with the
  switch off closed any open keyboard every 2 s -- including the one a
  search asked for.
* Side switch -> rotation lock (/etc/k93/volkeys): on = autorotate job
  stopped, off = started; applied at start once sway is up.
  ROTLOCK_INVERT=1 swaps. volkeys' session commands are now detached (no
  zombie per Home press).
* sxmo/system/k93-trim-session.sh (root, once): comments out the bar block in
  ~/.config/sxmo/sway and stops swaybar; ~/.cache/sxmo/sxmo.nogesture + stops
  lisgd; retires k93_kbswitch.sh. Backups *.before-trim.
* After the reboot (2026-12-01): rotation did not work because the autorotate
  job volkeys started had 15 environment variables, not the session's ~60 --
  sxmo_rotate.sh decides by $SXMO_WM and did nothing. volkeys' in_session now
  sources sway's whole environment (/proc/$(pidof sway)/environ, written to
  /run/user/1000/k93-session.env, 0600). The user confirmed: rotation works.
* The Terminal had no keyboard: nothing opened wvkbd for it once
  k93_kbswitch.sh was gone (sxmo_terminal.sh never did). The Terminal tile now
  runs `sxmo_keyboard.sh open; exec sxmo_terminal.sh`; going home (Home, or the
  watcher when the workspace empties) closes it. Tested with injected taps.
* The home screen's keyboard, tested with injected taps (evgest; portrait,
  transform 90: panel x = 1024 - screen y, panel y = screen x): Search opened
  it, keys typed into the query.
* k93-dash-ui: SIGHUP writes the frame on screen as text, plus a state line,
  to $XDG_RUNTIME_DIR/k93-dash.txt (debugging without a screenshot tool).
* The iPad's Wi-Fi address: .90 for one lease, then reserved at 192.168.1.47
  on the router (MAC 70:de:e2:xx:xx:x5).

### Terminal as a screen; foot window and wvkbd retired (2026-12-01)

The user: one terminal, remove foot and wvkbd. sxmo/dash/term.go: a shell
(`$SHELL -i`, TERM=xterm-256color, PS1 \h:\w\$) on a pty (creack/pty
v1.1.24), parsed by hinshun/vt10x, drawn under the header; repaint at most
every 30 ms. Keyboard: a terminal row (Esc Tab Ctrl | ~ / arrows; arrows
follow app-cursor mode), Done shows as ⏎. The size follows the screen (pty
resized). Back/Home leave the shell running; on exit, "New shell".
* Not a login shell: `-l` ran Sxmo's profile ("Detected the Sway
  environment ... deviceprofile ... loaded" on every start); the home screen
  already carries the session's environment.
* Tested with injected taps: `ls /` and `pwd` typed and answered. Keys
  typed in the shell's first second are lost (it is still starting).
* foot stays: the home screen runs in it. wvkbd stays installed because
  sxmo-utils-wayland depends on it, but nothing starts it any more (Home,
  the watcher and volkeys no longer call sxmo_keyboard.sh).
* Test helper (scratch): taps follow the rotation -- transform 90: panel
  (1024 - sy, sx); transform 270: panel (sy, 768 - sx).

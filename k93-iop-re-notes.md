
## IOP reverse engineering, session 1 (2026-11-02, session 8)

### Symbols: there are none, and that is settled

`kcsyms.py` (new) parses LC_SYMTAB out of the kernelcache. 4344 entries, all
of them base-kernel: the range is 0x80008da8 to 0x80405b98, and the kernel
__TEXT/__DATA ends at 0x80408000. Kexts live in __PRELINK_TEXT from
0x80460000, and prelinking stripped their symbols. Confirmed by searching for
_ZN...AppleA5IOP directly: not present anywhere in the file.

So AppleA5IOP / EmbeddedIOP / AppleIOPSDIO are raw Thumb with no names. The
earlier "4715 _ZN strings" figure was the whole-file count, essentially all
base-kernel C++ -- it did not mean the kext symbols were there.

### The firmware is linked at address 0

`armdis.py` (new) disassembles a flat ARM image or a Mach-O __text.

Startup at 0x40 is a textbook self-relocator:

    00000040  sub  r0, pc, #0x48       r0 = where we are actually running
    00000044  ldr  r1, [pc, #0x2c4]    r1 = where we are linked  -> literal
    00000048  cmp  r0, r1
    00000050  beq  #0x78               already in place
    00000054..68   copy loop r0 -> r1
    0000006c  dsb sy / isb sy
    00000074  bx   r1                  jump to the relocated copy

The literal at 0x310 is **0x00000000**: the firmware is linked at IOP address
0. Other literals in that pool (0x129f4, 0x13000, 0x133c0, 0x13bc0, 0x13fc0,
0x147c0, 0x14fc0, 0x23428) look like section/stack/heap bounds; 0x23428 sits
just under the 0x24000 image size, so the image occupies 0..0x24000 of IOP
space.

Exception vectors are indirect through a literal table at 0x20-0x3c:
handlers at 0xc474, 0xc4bc, 0xc504, 0xc53c, 0xc574, 0xc5b0, 0xc5e8.

### The IOP sees the same physical peripheral map as the host

Scanning the image for constants in 0x30000000-0x40000000 and discarding the
ASCII/Thumb false positives (there are many -- this is a text-heavy image),
the genuine bases are the ones with clustered register offsets:

| constant            | bus-local  | ADT node                     |
|---------------------|------------|------------------------------|
| 0x31200000 (x18)    | 0x1200000  | flash-controller0 (FMI0)     |
| +0x14, +0x18, +0x210|            | its registers                |
| 0x31300000          | 0x1300000  | FMI1 (second flash bus)      |
| 0x31400014/18, 0x31500014/18 |   | further FMI banks            |
| 0x37000004..0x3700002c | 0x7000000 | **cdma** reg[0], size 0x2d000 |
| 0x37800010..0x3780003c | 0x7800000 | **cdma** reg[1], size 0x9000  |
| 0x3f101008..0x3f101204 | 0xf101000 | pmgr (clock/power gates)     |
| 0x3f200010..0x3f204180 | 0xf200000 | aic (interrupt controller)   |

So the IOP is a bus master on the same fabric, not an island: it drives the
NAND controller, the central DMA engine, the clock gates and the interrupt
controller directly, with the same addresses the main CPU would use.

The cdma identification closes a loop: /arm-io/sdio carries
`dma-parent = <0x14000000>`, and that phandle resolves to /arm-io/cdma. The
SDIO data path is CDMA, driven by the IOP.

Notably there is NO clear literal for the SDIO block itself (bus-local 0x0,
absolute 0x30000000). Either its base arrives in a message from the host, or
it is computed rather than loaded from a literal. Worth resolving.

### What this gives the eventual Linux driver

Concretely: the host must place a 144 KB image at IOP address 0 and start the
core. The firmware then expects to own FMI, CDMA, PMGR and AIC. A Linux
driver therefore cannot casually also drive CDMA or the FMI clock gates while
the IOP is running -- the two would fight over the same registers. That is a
real constraint on how an SDIO driver coexists with the NAND work.

### Still unknown (the actual remaining work)

1. Where IOP address 0 maps from the host's point of view -- a dedicated SRAM
   window, or a DRAM buffer the host points the IOP at.
2. How the core is taken out of reset and the running handshake.
   ADT /arm-io/iop: reg 0xf300000 size 0x1000, interrupts 2 (AIC),
   function-doorbell AIC "IPID" 3, function-nmi AIC "IPID" 0x10002,
   function-device_reset phandle 0x10000000 "ARST" 22.
3. The message format (AppleIOPSDIOEndpoint / AppleIOPSDIOMessage).

Items 1 and 2 are host-side and live in AppleA5IOP (12 KB) and EmbeddedIOP
(32 KB) -- which have no symbols, so the route in is the "AppleA5IOP" string
and its OSMetaClass registration, then the vtable.

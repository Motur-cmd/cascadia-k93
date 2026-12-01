#!/usr/bin/env python3
"""Derive a first-cut k93ap.dts (iPad 2) from Cascadia's p105ap.dts (iPad mini 1).

Both boards run iBoot-2261.30.37 and the ADT diff is small, so the committed
p105 device tree is the right template. Every substitution is asserted, so a
silent no-op is impossible: if upstream edits the file, this fails loudly.

All values come from diffing adt-p105ap.bin against adt-k93ap.bin, both
decrypted from the user's own 8.4.1 IPSWs and dumped with adt_dump.py.

GPIO encoding: the ADT writes GPIOs as (port << 8) | pin, eight pins to a
port, so the Linux pin number is port * 8 + pin. Confirmed against four
independent p105 values that upstream already hard-codes, before being
trusted for k93:
    p105 touch function-reset     0x0205 -> 21   (upstream reset-gpios 21)
    p105 touch function-enable_cs 0x0c07 -> 103  (upstream cs-gpios 103)
    p105 bt    function-bt_wake   0x0101 ->  9   (upstream device-wakeup 9)
    p105 uart1 function-tx        0x0500 -> 40   (upstream comment "TX 40")
"""
import sys

SRC = sys.argv[1] if len(sys.argv) > 1 else "repo/dts/p105ap.dts"
DST = sys.argv[2] if len(sys.argv) > 2 else "dts-k93ap.dts"

# ---------------------------------------------------------------- touch ---
OLD_TOUCH = """\t\t\t\thv-supply = <&touch_ana>;
\t\t\t\tcore-supply = <&touch_ldo>;
\t\t\t\t/* The ADT writes GPIOs as (port << 8) | pin, eight
\t\t\t\t * to a port: function-reset 0x0205 is pin 21,
\t\t\t\t * function-enable_cs 0x0c07 is pin 103.  The ATTN
\t\t\t\t * interrupt is already a plain number, 22. */
\t\t\t\treset-gpios = <&gpio 21 0>;
\t\t\t\tcs-gpios = <&gpio 103 0>;
\t\t\t\tirq-gpios = <&gpio 22 1>;"""

NEW_TOUCH = """\t\t\t\t/* k93 has ONE touch regulator, not p105's two: its ADT
\t\t\t\t * carries function-power_ldo (0x200) but no
\t\t\t\t * function-power_ana, so there is no hv-supply here.
\t\t\t\t * TODO(k93): confirm which PMU rail 0x200 is, and whether
\t\t\t\t * the z2 driver tolerates a missing hv-supply. */
\t\t\t\tcore-supply = <&touch_ldo>;
\t\t\t\t/* Same (port << 8) | pin encoding, decoded from
\t\t\t\t * adt-k93ap.bin: function-reset 0x1105 is pin 141,
\t\t\t\t * function-enable_cs 0x1307 is pin 159.  The ATTN
\t\t\t\t * interrupt is a plain number, 21 on k93 (22 on p105) --
\t\t\t\t * and it is a GPIO line, unrelated to AIC irq 21 (uart0). */
\t\t\t\treset-gpios = <&gpio 141 0>;
\t\t\t\tcs-gpios = <&gpio 159 0>;
\t\t\t\tirq-gpios = <&gpio 21 1>;
\t\t\t\t/* k93-only, no p105 counterpart:
\t\t\t\t * function-enable_download 0x1104 -> pin 140.
\t\t\t\t * TODO(k93): the z2 driver has no binding for it yet. */
\t\t\t\t/* download-gpios = <&gpio 140 0>; */"""

OLD_CLK = "\t\t\t\tclocks = <&touchclk>;"
NEW_CLK = """\t\t\t\t/* TODO(k93): DIFFERENT CLOCK PATH.  p105 gates the touch
\t\t\t\t * clock through the PWM/Cmwp block (function-clock_enable
\t\t\t\t * type "pwmC"); k93 gates it from a GPIO instead (type
\t\t\t\t * "GPIO", args 0x0 0x2000101) and has no /arm-io/pwm node
\t\t\t\t * at all.  The &touchclk fixed-clock is the p105 Cmwp
\t\t\t\t * story and is almost certainly wrong for this board. */
\t\t\t\tclocks = <&touchclk>;"""

# ----------------------------------------------------------------- uart ---
OLD_ALIAS = "\t\tserial1 = &uart1;"
NEW_ALIAS = "\t\tserial1 = &uart3;\t/* k93 has no uart1; BT is on uart3 */"

OLD_PINS = """            uart1_pins: uart1-pins {
                pins = "gpio40", "gpio41", "gpio42", "gpio43";
                function = "periph";
            };"""
NEW_PINS = """            /* k93 uart3 (Bluetooth): the ADT's function-tx 0x0603 and
             * function-rts 0x0605 name 51 and 53, so TX 51, RX 52,
             * RTS 53, CTS 54 -- p105's 40..43 are a different port. */
            uart3_pins: uart3-pins {
                pins = "gpio51", "gpio52", "gpio53", "gpio54";
                function = "periph";
            };"""

OLD_UART = """\t\tuart1: serial@2600000 {
\t\t\t/* s5l8940x: UCON bit 10, the 24 MHz clock, which iBoot sets
\t\t\t * only on the ports it uses (samsung_tty.c) */
\t\t\tcompatible = "apple,s5l8940x-uart", "apple,s5l-uart",
\t\t\t\t     "samsung,s3c6400-uart";
\t\t\treg = <0x2600000 0x1000>;
\t\t\tinterrupts = <22>;"""
NEW_UART = """\t\t/*
\t\t * k93 HAS NO uart1.  Its ADT declares only uart0 (iap, irq 21),
\t\t * uart3 (bluetooth, irq 24) and uart5 (gas-gauge, irq 26).  The
\t\t * p105 port at 0x2600000 does not exist on this board, so iBoot
\t\t * never gates its clock -- declaring it would probe a dead port.
\t\t * Bluetooth therefore moves to uart3 at 0x2800000.
\t\t */
\t\tuart3: serial@2800000 {
\t\t\t/* s5l8940x: UCON bit 10, the 24 MHz clock, which iBoot sets
\t\t\t * only on the ports it uses (samsung_tty.c) */
\t\t\tcompatible = "apple,s5l8940x-uart", "apple,s5l-uart",
\t\t\t\t     "samsung,s3c6400-uart";
\t\t\treg = <0x2800000 0x1000>;
\t\t\tinterrupts = <24>;"""

OLD_PINCTRL = "\t\t\tpinctrl-0 = <&uart1_pins>;"
NEW_PINCTRL = "\t\t\tpinctrl-0 = <&uart3_pins>;"

# ----------------------------------------------------------------- sdio ---
# p105 has no counterpart node at all: its radio hangs off USB/HSIC.
OLD_SDIO_ANCHOR = "\t\tuart0: serial@2500000 {"
NEW_SDIO_ANCHOR = """\t\t/*
\t\t * SDIO -- k93 carries its Wi-Fi here.  p105 has no equivalent
\t\t * node: its BCM4334 hangs off USB/HSIC
\t\t * (ADT usb-complex/usb-ehci/wlan), so this whole block is new
\t\t * rather than ported.
\t\t *
\t\t * ADT /arm-io/sdio: reg 0x0 size 0x1000 -- bus-local, and arm-io
\t\t * ranges <0x0 0x30000000 0x10000000> put it at 0x30000000
\t\t * absolute.  interrupts 39 (AIC), clock-gates 0x38, clock-ids
\t\t * 287, 4-bit bus, 51.3 MHz, card reset on PMU gpio 3.
\t\t *
\t\t * TODO(k93): NO LINUX DRIVER EXISTS FOR THIS CONTROLLER.  Cascadia
\t\t * has no s5l8940x SDHCI driver, so this node describes the
\t\t * hardware correctly but nothing binds to it yet -- hence
\t\t * status = "disabled".  Writing that host driver is the real
\t\t * Wi-Fi work; this node is only the description it will need.
\t\t */
\t\t/*
\t\t * IOP -- the SoC's I/O coprocessor ("slave processor").  Not used
\t\t * by anything here yet, but it is the gatekeeper for SDIO: iOS
\t\t * reaches the SD host through com.apple.driver.AppleIOPSDIO, whose
\t\t * IONameMatch is the ADT's "sdio,s5l8920x" and which links against
\t\t * com.apple.driver.IOSlaveProcessor and com.apple.iokit.IOSDIOFamily.
\t\t * The register programming therefore lives in the IOP's own
\t\t * firmware, not in anything the ARM core issues directly.
\t\t *
\t\t * ADT /arm-io/iop: reg 0xf300000 size 0x1000, interrupts 2 (AIC),
\t\t * clock-gates/power-gates 0x56, clock-ids 299, iop-version 1,
\t\t * function-doorbell AIC "IPID" 3, function-nmi AIC "IPID" 0x10002.
\t\t */
\t\tiop: coprocessor@f300000 {
\t\t\tcompatible = "apple,s5l8940x-iop";
\t\t\treg = <0xf300000 0x1000>;
\t\t\tinterrupts = <2>;
\t\t\tstatus = "disabled";
\t\t};

\t\tsdio: mmc@0 {
\t\t\tcompatible = "apple,s5l8940x-sdhci";
\t\t\t/* SDIO function number is a plain 1-cell address */
\t\t\t#address-cells = <1>;
\t\t\t#size-cells = <0>;
\t\t\treg = <0x0 0x1000>;
\t\t\tinterrupts = <39>;
\t\t\tbus-width = <4>;
\t\t\tmax-frequency = <51300000>;
\t\t\tnon-removable;
\t\t\tcap-sdio-irq;
\t\t\tstatus = "disabled";

\t\t\t/* ADT /product wifi-chipset "43291" = BCM4329.  (The mini
\t\t\t * reports "4334", matching the bcm4334 upstream hard-codes,
\t\t\t * which is what validates reading the field this way.)
\t\t\t * Needs brcmfmac + brcmfmac4329-sdio.bin once a host
\t\t\t * driver exists. */
\t\t\twifi@1 {
\t\t\t\tcompatible = "brcm,bcm4329-fmac";
\t\t\t\treg = <1>;
\t\t\t\treset-gpios = <&pmu 3 0>;
\t\t\t};
\t\t};

\t\tuart0: serial@2500000 {"""

OLD_BT = """\t\t\t\tcompatible = "brcm,bcm4334-bt";
\t\t\t\tshutdown-gpios = <&pmu 2 0>;
\t\t\t\tdevice-wakeup-gpios = <&gpio 9 0>;"""
NEW_BT = """\t\t\t\t/* The uart node's own "bluetooth,n88" compatible names no
\t\t\t\t * chip (both boards use it), but the ADT's /product
\t\t\t\t * wifi-chipset does: k93 says "43291", the mini says
\t\t\t\t * "4334" -- and 4334 is exactly what upstream hard-codes
\t\t\t\t * here, which validates reading it that way.  43291 is the
\t\t\t\t * BCM4329, a combo part, so Bluetooth is its BT half. */
\t\t\t\tcompatible = "brcm,bcm4329-bt";
\t\t\t\t/* k93 ADT: function-bt_reset -> PMU gpio 2 (same as p105);
\t\t\t\t * function-bt_wake 0x0007 -> pin 7 (p105 0x0101 -> 9). */
\t\t\t\tshutdown-gpios = <&pmu 2 0>;
\t\t\t\tdevice-wakeup-gpios = <&gpio 7 0>;"""

SUBS = [
    (" * Apple iPad mini, 1st generation -- iPad2,5 / P105AP / S5L8942X (Apple A5).",
     " * Apple iPad 2 (Wi-Fi) -- iPad2,1 / K93AP / S5L8940X (Apple A5).\n"
     " *\n"
     " * TODO(k93): Wi-Fi is NOT ported.  p105 carries its BCM4334 over USB/HSIC\n"
     " * (ADT usb-complex/usb-ehci/wlan); k93 carries its radio over SDIO (ADT\n"
     " * arm-io/sdio, 4-bit, 51.3 MHz, reset on PMU gpio 3).  That is a different\n"
     " * transport, not a different pin -- none of the p105 Wi-Fi work transfers."),
    ("Apple Device Tree in src/adt-p105ap.bin",
     "Apple Device Tree in src/adt-k93ap.bin"),
    ('compatible = "apple,p105ap", "apple,s5l8942x", "apple,s5l8940x", "apple,arm";',
     # k93 IS the 8940; 8942 is the mini's 32nm shrink, so it does not apply.
     'compatible = "apple,k93ap", "apple,s5l8940x", "apple,arm";'),
    ('model = "Apple iPad mini (iPad2,5)";', 'model = "Apple iPad 2 (iPad2,1)";'),
    (OLD_ALIAS, NEW_ALIAS),
    (OLD_PINS, NEW_PINS),
    (OLD_UART, NEW_UART),
    (OLD_PINCTRL, NEW_PINCTRL),
    (OLD_SDIO_ANCHOR, NEW_SDIO_ANCHOR),
    (OLD_BT, NEW_BT),
    (OLD_TOUCH, NEW_TOUCH),
    (OLD_CLK, NEW_CLK),
]


def main():
    text = open(SRC, encoding="utf-8").read()
    before = len(text)
    for idx, (old, new) in enumerate(SUBS):
        if old not in text:
            raise SystemExit("sub %d target missing: %r" % (idx, old[:70]))
        text = text.replace(old, new, 1)
    open(DST, "w", encoding="utf-8").write(text)
    print("wrote %s  (%d substitutions, %d -> %d bytes)"
          % (DST, len(SUBS), before, len(text)))


if __name__ == "__main__":
    main()

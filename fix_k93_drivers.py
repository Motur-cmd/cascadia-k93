#!/usr/bin/env python3
"""Apply the k93 driver fixes the ADT diff said were needed.

Every substitution is asserted. All three changes are additive and must not
break p105 -- upstream's board has to keep building and behaving identically,
or this fork becomes a dead end rather than something that could go upstream.

  1. apple-z2: the touch clock becomes optional.
     p105 gates the digitizer clock through the PWM/Cmwp block. k93 has no
     /arm-io/pwm node at all, so devm_clk_get() returns -ENOENT and probe
     fails. devm_clk_get_optional() returns NULL instead, and the clk API's
     clk_prepare_enable(NULL)/clk_disable_unprepare(NULL) are documented
     no-ops, so no call sites need guarding. On p105 the clock is still
     found and behaviour is unchanged.

  2. s5l-audio: also bind apple,s5l8940x-audio.
     The driver matched only apple,s5l8942x-audio, so it could never probe on
     an 8940x node. Adding an entry cannot affect p105's match.

  3. btbcm: add the BCM43291A0 subversion.
     See the notes -- this one is a HYPOTHESIS, not a measurement.
"""
import subprocess
import sys
from pathlib import Path

REPO = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()

Z2 = REPO / "patches/files-sandcastle-port/drivers/input/touchscreen/apple-z2.c"
AUDIO = REPO / "patches/files/sound/soc/apple/s5l-audio.c"
KTREE = REPO / "build/linux"
BTBCM = KTREE / "drivers/bluetooth/btbcm.c"
PATCH_OUT = REPO / "patches/tree/0003-k93-btbcm.patch"

Z2_OLD = """    hxt->clk = devm_clk_get(&spi->dev, NULL);
    if(IS_ERR(hxt->clk))
        return PTR_ERR(hxt->clk);"""

Z2_NEW = """    /* k93 has no /arm-io/pwm node, so there is no Cmwp touch clock to get:
     * devm_clk_get() would return -ENOENT and fail the probe. Optional gives
     * NULL there, and clk_prepare_enable(NULL)/clk_disable_unprepare(NULL)
     * are no-ops, so the call sites need no guards. p105 still finds its
     * clock and is unaffected. */
    hxt->clk = devm_clk_get_optional(&spi->dev, NULL);
    if(IS_ERR(hxt->clk))
        return PTR_ERR(hxt->clk);"""

AUDIO_OLD = """static const struct of_device_id s5l_audio_of_match[] = {
	{ .compatible = "apple,s5l8942x-audio" },
	{ }
};"""

AUDIO_NEW = """static const struct of_device_id s5l_audio_of_match[] = {
	{ .compatible = "apple,s5l8942x-audio" },
	/* The 8940x is the same audio block; matching only the 8942x meant this
	 * driver could never probe on an iPad 2. Additive: p105 still matches
	 * its own entry first. */
	{ .compatible = "apple,s5l8940x-audio" },
	{ }
};"""

BT_OLD = """	{ 0x4217, "BCM4329B1"   },	/* 002.002.023 */"""

BT_NEW = """	{ 0x4217, "BCM4329B1"   },	/* 002.002.023 */
	/* iPad 2 (k93). Its patchram in iOS 8.4.1's BlueTool is
	 * BCM43291A0_003.001.013.0220.0221_2ND_052512.hcd, and by this table's
	 * own encoding (major << 13 | minor << 8 | build, checked against
	 * 0x410d = 002.001.013) 003.001.013 is 0x610d. HYPOTHESIS: the chip's
	 * PRE-patch subversion has not been read off hardware yet, so if this
	 * is wrong btbcm simply reports an unknown device and skips the
	 * patchram -- which is what it already does today. */
	{ 0x610d, "BCM43291A0"  },	/* 003.001.013 */"""


def sub(path, old, new, label):
    text = path.read_text(encoding="utf-8")
    if new.split("\n")[0] in text and old not in text:
        print("  %s: already applied" % label)
        return False
    if old not in text:
        raise SystemExit("%s: target not found in %s" % (label, path))
    path.write_text(text.replace(old, new, 1), encoding="utf-8")
    print("  %s: patched" % label)
    return True


def main():
    print("k93 driver fixes:")
    sub(Z2, Z2_OLD, Z2_NEW, "apple-z2 clock optional")
    sub(AUDIO, AUDIO_OLD, AUDIO_NEW, "s5l-audio 8940x compatible")

    if not BTBCM.exists():
        raise SystemExit("no kernel tree at %s" % KTREE)
    if sub(BTBCM, BT_OLD, BT_NEW, "btbcm BCM43291A0"):
        diff = subprocess.run(
            ["git", "-C", str(KTREE), "diff", "--", "drivers/bluetooth/btbcm.c"],
            capture_output=True, text=True, check=True).stdout
        if not diff.strip():
            raise SystemExit("btbcm edit produced no diff")
        PATCH_OUT.write_text(diff, encoding="utf-8")
        # Leave the tree clean: the build re-applies this from patches/tree/.
        subprocess.run(["git", "-C", str(KTREE), "checkout", "--",
                        "drivers/bluetooth/btbcm.c"], check=True)
        print("  wrote %s (%d bytes), tree reverted" % (PATCH_OUT.name, len(diff)))


if __name__ == "__main__":
    main()

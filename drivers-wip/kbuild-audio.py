"""kbuild-audio.py LINUX -- wire k93-audio.c and cs42l63.c into Kconfig/Makefiles
and .config (both =m).  Idempotent."""
import sys, os
L = sys.argv[1]

def edit(path, anchor, add, after=True):
    s = open(path).read()
    if add.strip().splitlines()[0] in s:
        return
    assert s.count(anchor) == 1, (path, anchor)
    s = s.replace(anchor, anchor + add if after else add + anchor)
    open(path, "w").write(s)

s = open(L + "/sound/soc/apple/Kconfig").read()
if "SND_SOC_APPLE_K93_AUDIO" not in s:
    s = s.replace("config SND_SOC_APPLE_S5L_AUDIO\n", """config SND_SOC_APPLE_K93_AUDIO
	tristate "iPad 2 audio (Apple A5 I2S0, CDMA, CS42L63)"
	depends on ARCH_APPLE_S5L || COMPILE_TEST
	depends on COMMON_CLK && I2C
	select SND_SOC_CS42L63
	help
	  The iPad 2 (k93, A5 S5L8940X) speaker: I2S0, its CDMA channel,
	  the NCO clock and pin routing, as an ALSA card with the CS42L63
	  codec.

config SND_SOC_APPLE_S5L_AUDIO
""", 1)
    open(L + "/sound/soc/apple/Kconfig", "w").write(s)

edit(L + "/sound/soc/apple/Makefile", "obj-$(CONFIG_SND_SOC_APPLE_S5L_AUDIO)	+= snd-soc-apple-s5l-audio.o\n",
     "\nsnd-soc-apple-k93-audio-y	:= k93-audio.o\nobj-$(CONFIG_SND_SOC_APPLE_K93_AUDIO)	+= snd-soc-apple-k93-audio.o\n")

s = open(L + "/sound/soc/codecs/Kconfig").read()
if "config SND_SOC_CS42L63" not in s:
    s = s.replace("config SND_SOC_CS35L19\n", """config SND_SOC_CS42L63
	tristate "Cirrus Logic CS42L63 codec (iPad 2)"
	depends on I2C
	select REGMAP_I2C
	help
	  The iPad 2's codec, a sibling of the CS42L73 with its own register
	  map; this driver replays iOS's speaker configuration.

config SND_SOC_CS35L19
""", 1)
    open(L + "/sound/soc/codecs/Kconfig", "w").write(s)
edit(L + "/sound/soc/codecs/Makefile", "snd-soc-cs35l19-y := cs35l19.o\n", "snd-soc-cs42l63-y := cs42l63.o\n")
edit(L + "/sound/soc/codecs/Makefile", "obj-$(CONFIG_SND_SOC_CS35L19)	+= snd-soc-cs35l19.o\n",
     "obj-$(CONFIG_SND_SOC_CS42L63)	+= snd-soc-cs42l63.o\n")

c = open(L + "/.config").read()
for opt in ("CONFIG_SND_SOC_APPLE_K93_AUDIO", "CONFIG_SND_SOC_CS42L63"):
    if opt + "=" not in c:
        c += opt + "=m\n"
open(L + "/.config", "w").write(c)
print("ok")

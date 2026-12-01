"""dtsaudio.py DTS -- k93 audio in the decompiled bundle dts (trace5.dts):
I2S0 power state, the audio controller for I2S0 + CDMA 0x1f, the CS42L63 in
place of the p105 CS35L19 amps.  Phandles 0x40/0x41 are new."""
import re, sys

p = sys.argv[1]
s = open(p).read()
for h in ("0x40", "0x41"):
    assert "phandle = <%s>;" % h not in s, "phandle %s in use" % h

i2s0_ps = """		i2s0-ps@f1010a0 {
			compatible = "apple,s5l8940x-pmgr-clk-gate";
			#clock-cells = <0x00>;
			reg = <0xf1010a0 0x04>;
			clocks = <0x11>;
			clock-output-names = "i2s0_ps";
			phandle = <0x40>;
		};

"""
anchor = "\t\ti2s1-ps@f1010a4 {"
assert s.count(anchor) == 1
s = s.replace(anchor, i2s0_ps + anchor)

m = re.search(r"\t\taudio-controller@4196000 \{.*?\n\t\t\};\n", s, re.S)
assert m, "audio-controller"
audio = """		audio-controller@4190000 {
			compatible = "apple,s5l8940x-i2s-audio";
			reg = <0x4190000 0x1000 0x41e0000 0x1000 0x41a0000 0x1000 0xfa01000 0x1000 0xf100110 0x70 0x7000000 0x2d000>;
			reg-names = "i2s", "mcs", "acs", "switch", "nco", "cdma";
			clocks = <0x40>;
			clock-names = "i2s";
			#sound-dai-cells = <0x00>;
			apple,dma-channel = <0x1f 0x01>;
			apple,nco-reference-hz = <0x14628180>;
			apple,codec = <0x41>;
			phandle = <0x18>;
		};
"""
s = s[:m.start()] + audio + s[m.end():]

m = re.search(r"\t\t\tamp@40 \{.*?\n\t\t\t\};\n\n\t\t\tamp@41 \{.*?\n\t\t\t\};\n", s, re.S)
assert m, "amps"
codec = """			codec@4a {
				compatible = "cirrus,cs42l63";
				reg = <0x4a>;
				spkr-mute-gpios = <0x05 0x27 0x01>;
				#sound-dai-cells = <0x00>;
				phandle = <0x41>;
			};
"""
s = s[:m.start()] + codec + s[m.end():]
open(p, "w").write(s)
print("ok")

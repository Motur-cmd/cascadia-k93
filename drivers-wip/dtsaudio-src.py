"""dtsaudio-src.py DTS... -- the k93 audio change in the labelled source dts
(dts-k93ap.dts), matching what dtsaudio.py did to the bundle's decompiled one."""
import re, sys

PS = """        /* I2S0's power state: clock-gates id 0x73 -> the k93 ADT's
         * device-clocks entry 108, PS index 0x28 (44-byte entries: byte 0
         * the gate id, word 3 the index).  k93-audio enables it. */
        i2s0_ps: i2s0-ps@f1010a0 {
            compatible = "apple,s5l8940x-pmgr-clk-gate";
            #clock-cells = <0>;
            reg = <0xf1010a0 0x4>;
            clocks = <&refclk24mhz>;
            clock-output-names = "i2s0_ps";
        };

"""

AUDIO = """        /* The k93 speaker and headphones (sound/soc/apple/k93-audio.c,
         * K93-PORT-NOTES.md "Audio"): I2S0 sends the samples, CDMA channel
         * 0x1f (request 1, the ADT's i2s0 dma-channels) feeds it, NCO 0
         * clocks it at 32 fs, the i2s-switch routes it to the codec.  No MCA
         * and no amps on this board, unlike p105.  The windows: I2S0, AE2's
         * MCS and ACS, the i2s-switch, the PMGR's NCOs, CDMA. */
        audio: audio-controller@4190000 {
            compatible = "apple,s5l8940x-i2s-audio";
            reg = <0x4190000 0x1000>, <0x41e0000 0x1000>,
                  <0x41a0000 0x1000>, <0xfa01000 0x1000>,
                  <0xf100110 0x70>, <0x7000000 0x2d000>;
            reg-names = "i2s", "mcs", "acs", "switch", "nco", "cdma";
            clocks = <&i2s0_ps>;
            clock-names = "i2s";
            #sound-dai-cells = <0>;
            apple,dma-channel = <0x1f 0x1>;
            apple,nco-reference-hz = <342000000>;
            apple,codec = <&codec>;
        };
"""

CODEC = """            /* The CS42L63 codec (ADT audio0, audio-control,cs42l63; device
             * ID 0x42A63).  spkr_mute is the ADT's function-spkr_mute, SoC
             * GPIO 39 active low.  The TS3A8235 headset switch at 0x3b has
             * no node: cs42l63.c drives its one register itself. */
            codec: codec@4a {
                compatible = "cirrus,cs42l63";
                reg = <0x4a>;
                spkr-mute-gpios = <&gpio 39 1>;
                #sound-dai-cells = <0>;
            };
"""

for p in sys.argv[1:]:
    s = open(p, newline="").read()
    if "apple,s5l8940x-i2s-audio" in s:
        print("already", p)
        continue
    a = "        i2s1_ps: i2s1-ps@f1010a4 {"
    assert s.count(a) == 1, (p, "i2s1_ps")
    s = s.replace(a, PS + a)
    m = re.search(r"        /\* The speakers \(docs/research/p105-audio\.md.*?\n        audio: audio-controller@4196000 \{.*?\n        \};\n", s, re.S)
    assert m, (p, "audio")
    s = s[:m.start()] + AUDIO + s[m.end():]
    m = re.search(r"            /\* The speaker amps, CS35L19.*?            spk_right: amp@41 \{.*?\n            \};\n", s, re.S)
    assert m, (p, "amps")
    s = s[:m.start()] + CODEC + s[m.end():]
    open(p, "w", newline="").write(s)
    print("ok", p)

# What Apple's driver actually does to this digitizer

Ground truth, captured 2026-11-17 from `AppleMultitouchZ2SPI` on this exact
iPad (iPad2,1, iOS 9.3.5 / 13G36), via `tools/mtdump/mtlog.c` patched to probe
the Z2 service class. Raw trace: `logs/ios-mtlog-k93.txt`, 558 lines.

This replaces `logs/ios-mtlog1.txt` and `logs/ios-mtdump.txt`, which
**are upstream's p105 captures of an N1 part and are not in this tree at all**.
Every constant and every command in `z2-boot.c` that cites them is reasoning
about a different digitizer family.

The capture covers a full lock/unlock cycle, so it contains the entire
sequence: power down, power up, HBPP bootload, calibration, execute, the
post-boot report handshake, and real two-finger frames.

---

## 1. The headline: `0xee` is not a Z2 command

`z2-boot.c:1121` sends `0xee` to read post-boot data, and its comment sources
that from `logs/ios-mtlog1.txt` — upstream's **p105** trace. On k93 Apple
**never sends `0xee`**. Not once in 558 lines.

The command bytes Apple actually uses after boot are:

| cmd | meaning |
|---|---|
| `e1` | get last CMD status |
| `e2` | get device info |
| `e3` | get report info for `<id>` |
| `e4` | control write (PIO), short |
| `e6` | control read (PIO), short — stage 1 then stage 2 |
| `e7` | control read (PIO), long — stage 1 then stage 2 |
| `eb` | read a frame — length, then data |

So `4f 81` is very likely the Z2 answering "that is not a command I have",
repeated. We have been reading the right chip with the wrong dialect, and the
`4f 81` framing was never a framing problem.

Note what this is **not**: `poll_frames()` already reads frames correctly with
`eb`, in two transfers (§5). The bug is that the post-boot phase *opened* with
a bare `0xee` before anything else was tried, so every command after it
inherited whatever state that left the chip in.

## 2. `0x4969` is success, not an anomaly

`ROADMAP.md` records the calibration request's "odd `0x4969` status" as a
symptom to be explained. It is not odd. Apple gets exactly the same word and
proceeds straight to EXECUTE:

    2503.210 requesting calibration
    2503.332 SPI TX 2: 1f 01   RX 2: 48 79
    2503.339 Waiting for calibration to end
    2569.381 performing HBPP ATN_ACK
    2569.571 SPI TX 2: 1a a1   RX 2: 49 69      <-- calibration complete
    2569.580 about to execute

Note the gap: **66 ms** between requesting calibration and the ack. The status
words seen in this capture are `4879` (busy/idle), `4ad1` (ATN_ACK ok),
`4969` (calibration complete), `4c39` (long ATN_ACK, MemRead data follows),
and `4bc1` (firmware accepted, from our own runs).

## 3. EXECUTE was right all along

    2569.725 SPI TX 12: 1d 53 18 00 10 00 00 01 00 00 00 29

Byte-for-byte identical to what `z2-boot.c` sends. The "maybe EXECUTE should
write `0x00400180`" theory was already refuted by the kext dig; this confirms
it from the wire. Stop looking here.

## 4. The four register writes are right too

`performCalibSeq` on k93 is a MemRead for the version, then four
read-modify-writes, then the calibration request:

    read  0x10008FFC                                  -> 0x5A02002A
    write 0x10001C04  value 0x000018DA  mask 0x00001FFF
    write 0x10001C08  value 0x00840000  mask 0x00FF0000
    write 0x1000300C  value 0x00000005  mask 0x00000085
    write 0x1000304C  value 0x00000020  mask 0xFFFFFFFF
    request calibration (1f 01), wait ~66 ms

`z2-boot.c:1070-1072` already does all four, with the same values and masks,
and the version `0x5A02002A` matches what we read on hardware on 2026-11-04.
Three independent confirmations now. This part of the port is correct.

## 5. Frame reads: `eb`, and it is two transfers

    host interrupt occurred
    attempting to read a frame
    Reading result length
      TX 16: eb 02 00 00*11 ed 00    RX 16: e1 38 00 eb 02 00 ...
    Reading result data (PIO)
      TX 61: eb 02 01 00*57 ee 00    RX 61: ea 02 38 00 ...

* Transfer 1 is always **16 bytes**: `eb <seq> 00`, and the RX's byte 1 is the
  payload length (`0x38` = 56 for one finger, `0x56` = 86 for two).
* Transfer 2 is `eb <seq> 01` and is **length + 5** bytes (56 -> 61, 86 -> 91).
  The reply starts `ea <seq> <len> 00`.
* `<seq>` alternates `01`, `02`, `01`, `02` ... across frames.

**Responses lag by one transfer.** Every RX in this protocol answers the
*previous* TX, which is why transfer 1's RX looks like stale data. Read it as
a pipeline, not a request/response.

## 6. Two different trailer rules — do not use one for both

Verified against all 176 checksummed transfers in the capture
(`tools/verify-mtlog-framing.py`, 0 failures):

**HBPP phase** (`1c`, `1d`, `1e`, `1f`): trailer is a **big-endian 16-bit sum
of the payload only**, excluding the 2-byte command header.

    1e 33 | 1c 04 10 00 1f ff 00 00 18 da 00 00 | 02 40
           \------------ sum = 0x240 -----------/

**Report phase** (`0xe_`): trailer is a **little-endian 16-bit sum of every
byte**, header included.

    e3 d1 00 ... | b4 01      0xe3 + 0xd1 = 0x01b4

Two exceptions, both explained and both real rules:

* `1a a1` ATN_ACK carries no trailer — its tail is the fixed filler `18 e1`
  repeated, not a checksum.
* On a **stage-2** control read (`e6`/`e7` with byte 2 = `01`), the checksum is
  computed as if byte 2 were `00`. The stage flag is excluded. Every stage-2
  transfer in the capture is off by exactly 1 under the naive rule.

## 7. 32-bit values are half-swapped

Addresses, masks, values and the version readback all use the same encoding:
**low 16 bits first, each half big-endian.**

    1c 04 10 00  ->  0x10001C04
    1f ff 00 00  ->  0x00001FFF
    00 2a 5a 02  ->  0x5A02002A

## 8. The post-boot handshake — we DO perform it; three details are wrong

**Correction.** An earlier draft of this file said we had never performed the
post-boot handshake. That was wrong — `z2-boot.c` does the `e2` device info,
`ios_get` for `d1 d3 d0 a1 d9`, and the `bf`/`af` SET pair twice. Reading the
source rather than assuming narrows this a lot, and the real deltas are three
specific values, all now fixed.

Apple's sequence, after `successfully bootloaded device` and before any frame:

    get device info          e2, twice (stage 1 returns zeros, stage 2 the data)
    GET report 0xD1  len 1   e3 d1 -> e6 d1 (short)
    GET report 0xD3  len 12  e3 d3 -> e7 d3 (long)
    GET report 0xD0  len 8   e3 d0 -> e6 d0 (short)
    GET report 0xA1  len 6   e3 a1 -> e6 a1 (short)
    GET report 0xD9  len 8   e3 d9 -> e6 d9 (short)
    SET report 0xBF, len 4   e4 bf 04 9f 03 0b 02   then e1 for status
    SET report 0xAF, len 1   e4 af 01 00            then e1 for status
    SET report 0xBF, len 4   again
    SET report 0xAF, len 1   again

What we had wrong:

1. **A spurious `0xee` sent first** (§1). Removed.
2. **`bf` payload was `9b 0b 0b 02`** — p105's. Apple writes **`9f 03 0b 02`**,
   and the `e3 bf` readback afterwards confirms it took. Fixed.
3. **`d9` was requested as a long read of 16** (`e7 d9 00 10`). The report info
   reply says length **8**, and Apple issues a **short** `e6 d9 00 08`. Fixed.

Not a difference, though it looks like one: Apple logs `SET report: 0x9D
length: 8` but never writes it. The `e3 9d` info reply comes back with status
byte `02`, and the driver abandons the write. We correctly do not send it.

Also already correct in our source, confirmed by the capture: the report-phase
checksum rule, the stage-2 exclusion of the stage flag, and the `eb`
two-transfer frame read in `poll_frames`.

## 8a. The surface, and the frame layout

`d9`'s 8-byte payload is **two little-endian u32: y extent, then x extent.**

    e6 d9 00 | 99 39 00 00  cc 4c 00 00 | ...
               14745          19660

19660 / 14745 = 1.33335 — the panel's 4:3. That is the first corroboration.

The second is stronger. Each frame payload is a **26-byte header, then 30
bytes per finger**, and each finger carries **y at +3 and x at +5**, both
little-endian u16. A one-finger frame is length `0x38` (56) and a two-finger
frame `0x56` (86); 86 - 56 = 30, which is where the stride comes from.

Across all 62 frames that is 70 pairs, every one of which falls inside those
extents. **That test is weaker than it looked, and the conclusion drawn from
it is probably wrong.**

`dts-k93ap.dts` cites `logs/z2-corners.txt` for real measured corners on this
panel -- `810,14945 / 11100,15080 / 11130,315 / 420,425`, held upright with
Home at the bottom. So the true surface is roughly **x 420..11130, y
315..15080**: portrait, about 3:4.

That does not fit. `14745` is plausibly the y extent -- close to the measured
15080. But `19660` cannot be the x extent when x is measured to top out near
11130. And the frame field I read as x ran 15066..17282, *above* 11130
entirely. So the second field is not x, and "all 70 inside" only ever proved
that both numbers were smaller than two fairly large numbers -- which is not
much of a test.

What is solid: the 26-byte header and 30-byte finger stride (86 - 56 = 30,
straight from the frame lengths). What is not: which fields are x and y, and
whether `d9` carries extents at all. Do not build on this until a run that
actually reports frames can be compared against `z2-corners.txt`.

The old code read four *signed int16* from a long `d9` at `[11..18]` and got
`-114 -114 11741 15738`. That was p105's report shape — on a short `d9` those
offsets run past the payload entirely.

## 9. The power cycle, in order

Worth copying exactly; the delays are not incidental.

    setPowerEnabled[false]: assert reset -> enable fw download mode ->
      disable cs -> disable clock -> disable power -> call power function ->
      disable reset clock
    setPowerEnabled[true]:  enable power -> call power function ->
      (5.7 ms) enable cs -> enable clock ->
      (16 ms) ensure S_CLK high -> dummy transfer -> deassert reset ->
      disable fw download mode -> schedule bootload, 15 ms delay

The first host interrupt after power-up is **ignored** ("device has no
firmware"); the bootload runs off the 15 ms timer, not off that interrupt.

Bootload itself: enable fw download mode, "checking if in HBPP", disable fw
download mode, then `bootloadDevice()` re-enables it and sends

    calibration bytes:  HBPP DATA packet, 1008 bytes payload, ATN_ACK
                        HBPP DATA packet,   16 bytes payload, ATN_ACK
    firmware:           49916 bytes, then ATN_ACK

— **calibration first, firmware second**, and it does this even when it logs
`No calibration data key present` / `No prox calibration data present`.

---

## What to do, in order

All four are **done** as of `z2-boot.c` in this commit; what remains is to
flash and see.

1. ~~Drop the spurious `0xee`~~ (§1).
2. ~~`bf` payload `9f 03 0b 02`, not `9b 0b 0b 02`~~ (§8).
3. ~~`d9` is a short read of 8, not a long read of 16~~ (§8).
4. ~~Surface extents from `d9`'s two u32, origin 0,0~~ (§8a).

Leave EXECUTE, the four register writes, and the calibration wait alone. They
are confirmed correct, and `0x4969` is success.

If `4f 81` survives all this, the next evidence to get is cheap: the capture
shows Apple's exact byte sequence, so diff our `/tmp/z2boot.log` against
`logs/ios-mtlog-k93.txt` transfer by transfer and find the first divergence.


---

## 9. The command stream now matches. The transport does not.

2026-11-17, after three fixes found mechanically rather than guessed:

    No divergence found in 40 compared transfers past EXECUTE.
    Our trace ran out first (112 of Apple's left) -- and all 112 are eb
    frame reads, i.e. steady-state touch reporting.

`tools/compare-z2-trace.py` aligns our `-v` trace against the iOS capture on
the EXECUTE transfer and reports the first TX that differs. Three real bugs
fell out of it in three iterations, each one moving the match further:

| | matched transfers past EXECUTE |
|---|---|
| start | 2 |
| `ios_get` asks `e3 <id>` first | 22 |
| `set_report` asks `e3 <id>` first | 30 |
| probe `e3 9d` even though Apple declines the write | **40 (all of them)** |

The rule behind all three: **Apple never touches a report without asking for
its info first.** Two `e3 <id>` transfers precede every control read and every
control write, and the reply carries the length — so hardcoded lengths were
wrong as well as the missing query.

**And the part still answers `4f 81`.**

That is now a much sharper statement than it was this morning. We send exactly
the bytes Apple sends, in exactly Apple's order, and get a different answer.
So the fault is not in *what* we send. It is in *how*.

The leading candidate, and it is visible in our own source: `xfer()` does a
`write()` then a `read()` on spidev. That is **two transactions on the wire**.
The iOS capture is one — full duplex, MISO carrying the answer to the
*previous* command while the current one goes out on MOSI. This protocol is
explicitly pipelined that way (§5), so a half-duplex transport breaks it
structurally: during our read phase MOSI idles, and the part may well be
reading that idle as a command of its own.

HBPP tolerates it, which is why the bootload works and has always worked. The
report phase evidently does not.

Next: make `xfer()` a single full-duplex `SPI_IOC_MESSAGE` with both `tx_buf`
and `rx_buf` set, and re-run. Note the `-v` trace prints TX and RX side by
side as though they were simultaneous, which flatters the current code --
compare TX, treat RX with suspicion, as the trace header says.

## 10. The comparison is EXHAUSTED. 2026-11-17.

    forward:   No divergence found in 40 compared transfers past EXECUTE
    backward:  No divergence found going back either -- 16 transfers
               matched, 3 bulk skipped

Every SPI transfer `z2-boot` issues, in both directions from EXECUTE, is now
byte-identical to what `AppleMultitouchZ2SPI` issues, in the same order.
**And the part still answers `4f 81`.**

Five real differences were found and fixed this way, none of them guessed:

1. `ios_get` never asked `e3 <id>` before a control read.
2. `set_report` never asked `e3 <id>` before a control write.
3. report `0x9d` was never probed at all (Apple asks, then declines to write).
4. an extra MemRead of `0x10003800` + long ATN_ACK sat between the last
   `performCalibSeq` register write and the `1f 01` calibration request.
5. calibration was sent AFTER the firmware; Apple sends it BEFORE.

### What exhaustion does not mean

The tool compares **TX bytes**. These are outside its reach, and one of them
is now the obvious place to look:

* **The 3 HBPP DATA packets.** mtlog never hex-dumps them -- the calibration
  packets and the 49916-byte firmware are TEXT records in the capture, and
  there are **zero** `18 e1` transfers in 558 lines. So their *contents* have
  never been compared to Apple's. The sizes match (49916; 1008 + 16) and every
  packet is ACKed `4bc1`, but the bytes are unverified.
* **The power/reset/clock sequence.** Our trace starts at reset. Apple's
  capture covers the whole cycle before it -- `setPowerEnabled[false]`, assert
  reset, enable download mode, disable cs, disable clock, disable power; then
  power up with specific gaps (5.7 ms to cs, 16 ms to "ensuring S_CLK is
  high"), deassert reset, disable download mode, and a bootload scheduled 15 ms
  later off a timer rather than off the first interrupt, which is explicitly
  **ignored** ("device has no firmware"). Almost none of that is SPI, so a
  TX-byte comparison is blind to all of it. `z2-boot` does two `HXT_IOC_RESET`s
  and an idle transfer.
* **SPI parameters** -- mode/CPOL/CPHA, bit order, word size, clock rate.
  Visible in neither trace.
* **Timing.** The capture has timestamps; our `-v` trace does not emit any.
* **RX**, deliberately -- it is the symptom, not the cause.

The power sequence is the biggest remaining unknown by far, and it is the one
place where Apple's log is rich and our implementation is thin.

## 11. ATTN was the wrong pin, and the real one is held asserted

**`z2-boot` read GPIO 22 — p105's ATTN — everywhere.** k93's is **21**.
`dts-k93ap.dts` says so against `irq-gpios` ("21 on k93, 22 on p105") and
`/proc/interrupts` agrees: `55: ... gpio 21 Edge apple-z2`.

This did **not** affect the main path, which arms and waits through the
kernel's own IRQ (`HXT_IOC_SETUP_IRQ`/`HXT_IOC_WAIT_IRQ`) on the right pin.
It affected every *direct* read: the `L` level display, the "ATTN pin low in
N of N samples" counter that appears in every boot log, and `-S` safe mode,
which polls and clears the status bit itself.

Measured directly, which is how this was caught:

    idle, z2-boot not running:   0x3fa00054 = 0x38b   bit 0 = 1, idle
    during a run:                0x3fa00054 = 0x38a   bit 0 = 0, ASSERTED
    the pad we were watching:    0x3fa00058 = 0x0e    GPIO 22, unconfigured

**Correction to finding 8's `-U` experiment.** That run concluded the part was
dead with `enable_download` high, citing two things: zero interrupts across 45
seconds of tapping, and "ATTN pin low in 745 of 745 samples". The second was
GPIO 22 and meant nothing. The conclusion still stands on the interrupt
evidence, which came from `/proc/interrupts` on the correct pin -- but it
rested on one real pillar, not two.

**The new fact: the digitizer holds ATTN asserted for the entire run.** Not an
edge that comes and goes, as in Apple's capture ("host interrupt occurred",
frames read, quiet again) -- a continuous assertion that is never released.
Together with `4f 81` on every command, that reads as a part sitting in a
condition it wants serviced, which we never clear.

### Also: the `-M 22:02:02` LDO is not passed in production

`z2-boot`'s own header documents it:

    -M 22:02:02 alone is what makes the digitizer scan (0 frames without,
    457 in 8 s with): LDO idx 15, a 5 V-class LDO no ADT function names and
    iOS keeps on.

`p105-stage2` does not pass `-M`. Our PMU dump shows `0x22 = 0x61`, bit `0x02`
clear -- the LDO is off. On p105 this was moved into the dts analog rail; on
k93 `touch_ana` was removed because the ADT names no `function-power_ana`, so
k93 plausibly still needs the `-M`. Tested here and it did not by itself end
`4f 81`, but it is a real difference from the configuration those notes
describe as working, and it should go in stage2.

## 12. Post-flash: all eight fixes, clean boot, still `4f 81`

Flashed 2026-11-17 (kernel `#14`, `z2-boot` md5 `91582fc4…`, stage2 carrying
`-M 22:02:02`). The eight capture-backed fixes had only ever been tested one
at a time against a live binary; this was the first clean boot with all of
them. **No change.** `4f 81` on every post-boot command.

### The clock is NOT the problem — closed by evidence

`GPIO63 no edges in 102 ms, stuck at 0` appears in every boot log this port
has ever produced, and it is a **wrong-pin artifact**, exactly like ATTN on
GPIO 22. GPIO 63 is p105's `grape-clk` pad. `dts-k93ap.dts` says k93 "gates it
from a GPIO instead (type GPIO, args `0x0 0x2000101`) and has no `/arm-io/pwm`
node at all" — the gate is the PMU GPIO behind `pmuclk-supply`.

Both of k93's real clock sources are verified running, in `dmesg` at every
open:

    Z2-OPEN: regulator_enable pmuclk (clock_enable-pmu, PMU GPIO0 @ 0x61)
    Z2-OPEN: regu_pmuclk ret=0
    Z2-OPEN: regu_core ret=0
    touchclk: PWM channel 2 running, 366 + 366 ticks of 24000000 Hz = 32786 Hz
    Z2-OPEN: clk ret=0

So the rails and both clocks are on. The misleading line is now labelled in
`clk_report()` rather than left to trap the next reader.

### Scoreboard

Eight real bugs, all from mechanical comparison against the capture. Six
hypotheses, all dead:

| hypothesis | how it died |
|---|---|
| `0xee` was the wrong post-boot command | removed it, no change |
| `enable_download` release after EXECUTE | kills the SPI path outright |
| half-duplex transport | driver already does full-duplex `spi_sync_transfer` |
| power cycle (`setPowerEnabled`) | reproduced it, no change |
| ATTN held asserted is the fault | Apple's log shows the same, it is normal |
| the 32 kHz clock is dead | both k93 clocks verified running in dmesg |

### What is actually left

The TX stream is exhausted — byte-identical to Apple's in both directions
from EXECUTE. So the cause is in something neither trace records:

* **SPI mode/CPOL/CPHA, bit order, word size, clock rate.** Never checked
  against iOS. The capture does not contain them and neither does ours. This
  is the largest untested surface left, and `mtdump`/`ioprops` can read the
  iOS side's values — the tooling exists and is already built on the Mac.
* **The contents of the three bulk HBPP packets.** mtlog never hex-dumps them
  (zero `18 e1` transfers in 558 lines), so the firmware and calibration bytes
  have never been compared to Apple's at all.
* **cs and clock gating during bring-up**, which the driver owns.

## 13. Section 12 was wrong: the clock WAS the problem, and `-G 0x51` is the fix

Written 2026-11-30, from the k93-sdhci line's own logs on raphael. This
section retracts section 12's headline.

### What section 12 actually proved

Section 12 closed the clock as a suspect on this evidence:

    Z2-OPEN: regulator_enable pmuclk (clock_enable-pmu, PMU GPIO0 @ 0x61)
    Z2-OPEN: regu_pmuclk ret=0
    touchclk: PWM channel 2 running, 366 + 366 ticks = 32786 Hz
    Z2-OPEN: clk ret=0

Every line there is true, and none of them says what it was read as saying.
`regu_pmuclk ret=0` means the regulator call returned success. `clk ret=0`
means `clk_prepare_enable` returned success. Neither reports the state of the
digitizer's clock -- they report that two kernel functions did not error.
The suspect was closed on evidence that could not speak to it.

### The register that mattered

k93 gates the digitizer clock from **PMU register 0x61 (GPIO0)**. `apple-z2`'s
`pmuclk-supply` drives it to **`0x13`** on open. That is the value the chip was
running at for every failed run this port ever made.

`0x13` is not a value the chip answers at. `0x51` is.

From `k93-z2-gtest-1129-1336.txt` on raphael:

    == -G 0x51
      PMU 0x61 = 13
      PMU 0x61 <- 51, reads 51
      ack 4bc1 (firmware accepted)
      calibration ack 4969
      EXECUTE RX       48 79 48 79 48 79 48 79 48 79 48 79
      cmd e2 00 ->  00 00 40 80 04 00 08 81 00 08 00 00 06 00 20 00
      GET d1   ->  00 02 20 40 04 00 00 01 00 08 00 11 02 00 10 00
      GET d0   ->  30 00 00 08 00 40 00 88 10 00 80 01 10 60 02 00
      non-4f81, non-zero replies after EXECUTE: 15

Fifteen. Every prior run in this port's history scored zero on that counter.
An hour later, `k93-z2-g1-1337.txt` shows the kernel driver's interrupt
counting on real traffic -- `irq: 57=102 apple-z2`, then `57=103` -- and the
run reaching `READY -- touch the glass; reports go to the kernel`.

### The option was already built and never swept

`z2-boot.c` has had `-G` since 2026-11-17. Its own header reasons about the
register at length and names two candidate values:

    -G  right after open, before the chip is reset, write PMU register
        0x61 (GPIO0) over /dev/i2c-0.  apple-z2.c's pmuclk-supply turns it
        from 0x11 into 0x13 on open; iOS leaves it at 0x11 on this board
        ...
        -G 0x11 is the DT change without a reflash

`0x11` and `0x13`, never `0x51`. The knob was there, documented, and turned to
neither of the two values that work. That is the whole of the wrong turn: six
hypotheses were killed one at a time by experiment while the one register the
chip actually needed was left at the driver's default.

### What the sweep had covered instead, all of it for nothing

Three runs on 2026-11-29, before `-G`, each scoring
`non-4f81, non-zero replies after EXECUTE: 0` on every variant:

| log | varied | result |
|---|---|---|
| `k93-z2-ktest-1129-0659.txt` | `-K`, `-k -K`, `-k` (iOS running pin state) | 0 |
| `k93-z2-ktest-1129-1040.txt` | `-J`, `-j -J`, `-j` (iOS exact reset words) | 0 |
| `k93-z2-otest-1129-1300.txt` | `-D` plus reset/enable_download order and spacing, 0/2/8/30 ms, both directions | 0 |

The pin-order and timing space is exhausted and it was never where the fault
lived.

### Two things this does NOT settle

* **`48 79` was never the anomaly.** `boot-logs/2026-11-05-z2boot.log` already
  shows `HBPP check -> 1f 01 48 79 ...` and `calib request -> 48 79` three
  weeks earlier. The bootload phase always worked; `4f 81` was always
  post-EXECUTE only. Nothing about the failure moved between 11-05 and 11-29.
* **Metrics are still `x 0..0 y 0..0`.** `d9` does not answer in the short
  form, so the driver falls back to defaults. Touch works on default metrics,
  which is why orientation had to be fixed in the DT
  (`touchscreen-swapped-x-y`, commit 9904681) rather than by calibration.

### Sections 14-23 do not exist

Commit 9904681 cites "K93-MTLOG-FINDINGS.md section 23" and raphael's
`k93-z2-otest.sh` cites "section 20".  Neither exists here, on raphael, on
splinter, or on workhorse.  Section 14 below is written fresh, not recovered.

## 14. Where `0x51` came from -- measured, and derivable all along

Answered 2026-11-30.  Two separate answers: how it was found, and where it
was sitting the whole time.

### How it was found: an A/B register dump, 11 minutes before the first hit

`pmudump` through `ios-hwread.sh` takes AppleD1946PMU's whole 128-byte
register file.  It was run on both sides of the same afternoon on raphael:

    k93-hw-linux-pmu-1129-1307.txt   (Linux, touch dead)
      60: 00 13 49 0b 0b 09 da bb bb bb ea 09 49 b9 c8 fa

    k93-hw-ios-pmu-1129-132548.txt   (iOS, digitizer live)
      60: 00 51 49 0b 0b 09 da bb bb bb ea 09 49 b9 0a fa

Register `0x61`: **`0x13` under Linux, `0x51` under iOS**, stable across all
three samples on each side.  The `-G 0x51` run that first returned real report
data is timestamped 13:36 -- eleven minutes after the iOS dump.  `0x51` was
read off a working system, not reasoned to.

Note `0x63` and `0x64` (BT, WL_REG_ON) read `0b` identically on BOTH sides.
Only the touch clock pin differs.

### Where it was sitting: the ADT and the kext, since 2026-11-02

`AppleD1946PMU::_setGPIOFunction`, at `0x80e9ab20` (file offset `0x3b20`,
`__text` at `0x80e97570` / vm base `0x80e97000`):

    80e9ab24  movs  r1, #0x61        ; register = 0x61 + gpio index
    80e9ab70  and   r0, r0, #0x1d    ; clear bits 1, 5, 6; keep 0, 2, 3, 4
    80e9ab78  cmp   fp, #2
    80e9ab84  orr   r0, r0, #2       ; function 1 -> bit 1
    80e9ab8a  orr   r0, r0, #0x40    ; function 2 -> bit 6
    80e9ab94  bne   ...              ; anything else -> "unsupported function, %d"

Three things fall out of that mask:

* The register address `0x61 + n` is confirmed from the code, not inferred.
  GPIO 0 is `0x61`, which is the touch clock.
* `0x13 & 0x1d` and `0x51 & 0x1d` are **both `0x11`**.  The two measured
  values are the same pin state differing only in which function bit is set.
* Function 1 and function 2 are mutually exclusive by construction -- the mask
  clears both before either is applied.

And k93's ADT asks for function 2.  From `adt-k93ap.bin`,
`/device-tree/arm-io/spi1/multi-touch`:

    function-clock_enable  <0x23000000  'GPIO'  0x0  0x2000101>

`0x0` is the GPIO index, so register `0x61`.  The trailing argument is unique
on this board: every other PMU GPIO function in the k93 ADT --
`function-device_reset` (WL_REG_ON), `function-bt_reset`, `function-reset`,
`function-battery_swi` -- uses `0x10001` or `0x100`.  The touch clock is the
only pin whose argument carries the leading `0x02`, and it is the only pin on
the board that needs bit 6 rather than bit 1.  (Reading that byte as the
function selector is inference; the arithmetic below is not.)

    base (both sides, after the driver's own 0x1d mask)   0x11
    function 1  ->  0x11 | 0x02  =  0x13      Linux, measured
    function 2  ->  0x11 | 0x40  =  0x51      iOS,   measured

### Why Linux got function 1

`apple-z2` reaches this pin through `pmuclk-supply` -- a **regulator**.  A
regulator has one verb, on/off, so enabling it sets the drive-high bit, which
is function 1.  Function 1 holds the pad at a static high level.  A static
level is not a clock, so the digitizer boots, accepts firmware, acks
calibration, and then has nothing to run on.  That is the whole fault, and it
is why section 12's `regu_pmuclk ret=0` was true and meaningless: the
regulator did exactly what a regulator does, and what this pin needed was a
function selector, not a switch.

The correct fix is in the DT binding, not in `-G`: this pin wants
function 2, and modelling it as a regulator cannot express that.

### This also explains the `0x11` in z2-boot.c's header

    apple-z2.c's pmuclk-supply turns it from 0x11 into 0x13 on open;
    iOS leaves it at 0x11 on this board

The first clause is right.  The second is wrong, and it is wrong in the way
that cost the most: `0x11` is the **masked base**, the value with neither
function bit set.  It was mistaken for iOS's running value.  Had anyone dumped
the PMU under iOS at any point between 11-02 and 11-29, `0x51` would have been
sitting in row `0x60` of the first dump.

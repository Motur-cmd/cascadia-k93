/* z2-boot -- bring up the P105 digitizer the way iOS 8.4.1 does.
 *
 * Replaces hx-touchd on this device.  hx-touchd (Corellium, written for the
 * A10's digitizer) uploads the "Constructed Firmware" and then speaks its own
 * post-boot dialect.  On P105 that leaves the chip answering commands -- a
 * dozen ATTNs during the handshake -- and then silent, finger on the glass or
 * not.  iOS does more, and the values it uses live in the kext personality
 * "AppleMultitouchSPI - C1,P105" (IOClass AppleMultitouchN1SPI), not in the
 * mtprops, which for C1F14,1 holds only the firmware blob.
 *
 * MTSPIBootloader_Z2::bootloadDevice (12H321, 0x806078d0) between the
 * firmware download and EXECUTE, in this order:
 *
 *   prox calibration  "prox-calibration" from the ADT, to prox-cal-addr 0x10009600
 *   calibration       "multi-touch-calibration" from the ADT -- syscfg's MtCl,
 *                     which iBoot copies there at boot -- to cal-dl-addr
 *                     0x10009000.  Both as DATA packets like the firmware's
 *                     own (18 e1 30 01 ...), at most 0x3f0 bytes each, every
 *                     one answered by ATN_ACK 4bc1.  iOS skips a missing one,
 *                     but a real iPad always has MtCl, so iOS never runs the
 *                     chip without it.  -c / -P take the blobs as mtdump saves
 *                     them from iOS.
 *
 * then MTSPIBootloader_N1:
 *
 *   performCalibSeq   read  0x10008ffc                version
 *                     write 0x10003060 <- fll-mval    0x17c9 -- what the
 *                                                      live service on this
 *                                                      iPad holds; the kext
 *                                                      personality says 0x17d3
 *                                                      (logs/ios-mtdump.txt)
 *                     write 0x1000305c <- 0x20        ref-clk-div
 *                     write 0x10003058 <- 6
 *                     write 0x10003000 <- 3           const-cal (2 for chip
 *                                                      version 0x434d11a0)
 *                     write 0x10003518 <- 1           clk32-clock-enable
 *
 *   ref-clk-div and const-cal are not in P105's personality, so iOS uses the
 *   bootloader's defaults: MTSPIBootloader_N1 slot +0x74 (0x80609148) sets
 *   them before slot +0x78 reads the personality over them (0x80607848).  An
 *   earlier reading took "absent" for "address 0" -- and writing 0 to address
 *   0 overwrites the firmware's reset vector: after EXECUTE the chip answered
 *   4f81 forever and held ATTN low (logs/z2-boot3.txt).
 *                     read  0x10003800                SPI_APU_EN, logged
 *                     send  1f 01                     request calibration
 *                     sleep 65 ms, ATN_ACK
 *   execute           1d 53 <0x10003400> <1> csum     fw-execute-addr
 *
 * then AppleMultitouchSPI sets the operating mode, report 0xAB = 0x00
 * (AutomaticallySetOperatingMode).
 *
 * HBPP (bootloader) packets, from AppleMultitouchZ2SPI:
 *   a 32-bit field is two big-endian halves, low half first; csum is the
 *   16-bit byte sum of the fields, big-endian
 *   ATN_ACK       1a a1                    -> 2-byte status, big-endian
 *   long ATN_ACK  1a a1 18 e1 18 e1 18 e1  -> 8 bytes, value in [2..5]
 *   HBPP check    1a a1 (18 e1) x7         -> first two words are status words
 *   reg read      1c 73 addr csum          -> then long ATN_ACK
 *   reg write     1e 33 addr mask val csum -> then ATN_ACK, 4ad1 = done
 *   data          18 e1 30 01 nwords(BE16) addr hcsum(BE16) words dcsum
 *                                          -> then ATN_ACK, 4bc1 = done
 *                 hcsum sums nwords and addr, dcsum (32-bit, put like an
 *                 address) sums the word bytes; 0x806088e4.  The firmware
 *                 blob is one such packet, sent as it is
 *
 * After EXECUTE, what iOS itself does on this iPad -- recorded with
 * tools/mtdump/mtlog, the driver's own trace (logs/ios-mtlog1.txt):
 *
 *   ee 00                       MT_SPI_Z2_WAKE_CMD, then 2 ms
 *   e2 00, e2 00                device info -> e2 14 01 98 07: family 0x14,
 *                               max packet 0x798
 *   GET d1 d3 d0 a1 d9          e6 id 00 len / e6 id 01 len (short) or
 *                               e7 .. with the answer len + 5 long (long);
 *                               csum = e6|e7 + id + len, stage byte left out
 *   SET bf = 9b 0b 0b 02        e4 id len data.., then e1 00 for its status;
 *   SET af = 00                 set by userspace (MultitouchSupport), and
 *   SET bf, SET af again        what starts the scan: the frames follow
 *
 * (userspace also tries 9d; the chip has no such report and the driver sends
 * nothing.)  A 16-byte command answers the previous one: what comes back
 * during a transfer is the status of the last.  rOPERATING_MODE (ab = 00)
 * iOS sets once, when the driver starts, not on the bootloads after a
 * lock -- which is what the trace shows; -A sends it.  With the default
 * options, every transfer the trace logs from the HBPP check to the second
 * af is the same here, byte for byte (tested against logs/ios-mtlog1.txt).
 *
 * Kernel side: /dev/hx-touch from drivers/input/touchscreen/apple-z2.c.
 *
 *   z2-boot [-Z] [-Y] [-H hz] [-a cal-dl-addr] [-e fw-execute-addr] [-m fll-mval-addr] [-c cal] [-P proxcal] [-F fll-mval] [-G pmu-gpio0] [-R] [-o m,m..] [-B] [-n] [-A] [-W] [-X] [-p secs] [-t secs] [-S] [-D] [-M reg:mask:val].. [-N] [mtprops]
 *     -c  download this calibration blob (iOS "Calibration Data") to 0x10009000
 *     -P  download this prox calibration blob to 0x10009600
 *     -B  leave out the bf/af reports (the scan does not start)
 *     -n  skip performCalibSeq (control run)
 *     -C  ms: power-cycle the digitizer's rail before reset, the way
 *         AppleMultitouchSPI::setPowerEnabled does.  -C 750 is Apple's own
 *         off time.  See power_cycle().
 *     -v  trace every SPI transfer in mtlog's format, for
 *         tools/compare-z2-trace.py
 *     -U  release enable_download (gpio 140) 8 ms after EXECUTE, the way
 *         Apple's log reads.  Tested 2026-11-17: it kills the SPI path --
 *         every transfer reads 00.  Off by default; see download_mode().
 *     -A  also set report ab (rOPERATING_MODE) = 00
 *     -W  send REQ_WAKEUP (19 c1) after the boot ATTN, as hx-touchd did
 *         (iOS: AppleMultitouchN1SPI sends it during power-on, then 10 ms)
 *     -X  skip the ref-clk-div and const-cal writes (what z2-boot did before)
 *     -R  after boot, ask the chip for every report ID 00..ff (e3 id) and
 *         list the ones it answers with status 00: length, first 9 bytes
 *     -o  operating modes to try, e.g. -o 0,1,2,3: for each, set report ab,
 *         read it back and poll -p seconds (default 5).  iOS's kext sets 00;
 *         whatever starts the scan may be userspace's to set
 *     -F  fll-mval to write instead of 0x17c9 (the personality's is 0x17d3)
 *     -G  right after open, before the chip is reset, write PMU register
 *         0x61 (GPIO0) over /dev/i2c-0.  apple-z2.c's pmuclk-supply turns it
 *         from 0x11 into 0x13 on open; iOS leaves it at 0x11 on this board,
 *         while iBEC sets 0x11 and switches grape-clk's GPIO 63 off only on
 *         boards where the PMU clocks the digitizer -- one wire, two drivers.
 *         -G 0x11 is the DT change without a reflash
 *     -p  before READY, read frames here for this many seconds: every ATTN
 *         counted, the chip's output sampled every 50 ms, any frame read out
 *         the way AppleMultitouchZ2SPI does -- touch the glass meanwhile.
 *         The ATTN pin's level (GPIO 22, through /dev/mem) goes with each
 *         sample: a line held low with no new edge is an IRQ the kernel's
 *         edge trigger will never see again
 *     -t  hold the device this many seconds after READY (default: forever)
 *     -S  keep the kernel out of ATTN: mask GPIO 22's interrupt in the GPIO
 *         block (disable register 0x3fa00800, bit 22) right after open and
 *         watch the pad instead -- its status latch (0x3fa00880) and a
 *         high-to-low seen by polling its level.  Written while the AIC
 *         driver still switched itself off on one empty IRQ entry, which the
 *         start of the scan provoked; kept to watch ATTN without the kernel
 *     -M  reg:mask:val, hex, repeatable: PMU writes right after open, before
 *         the chip is reset -- what iOS's register dump has and ours does
 *         not (logs/ios-mtdump2.txt).  -M 22:02:02 alone is what makes the
 *         digitizer scan (logs/z2-boot12/13.txt: 0 frames without, 457 in
 *         8 s with): LDO idx 15, a 5 V-class LDO no ADT function names and
 *         iOS keeps on.  dts/p105ap.dts now switches it with the analog rail
 *     -D  with each stage mark (not the ones during -p), all of the PMU's
 *         0x00..0x7f -- what iOS publishes as "AppleRegisterDump" on its
 *         AppleARMPMUCharger (tools/mtdump), to compare the two
 *     -N  no READY: close the device after -p instead of handing the chip to
 *         the kernel, whose frame read is not iOS's yet
 *
 *   GPIO 63 -- grape-clk, the digitizer's 32 kHz -- is measured after open,
 *   after -G and before READY: 100 ms of back-to-back reads through
 *   /dev/mem, edges counted, the shortest and longest half-periods kept.
 *   366 + 366 ticks of 24 MHz is 32787 Hz with 15.25 us halves.
 *
 *   With -c and that LDO on, the digitizer scans: 60 Hz frames, 30 bytes a
 *   finger, several fingers at once (2026-09-25).
 */
#include <stdio.h>
#include <linux/spi/spidev.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#define HXT_IOC_SET_CS          _IOW('h', 1, uint32_t)
#define HXT_IOC_RESET           _IO('h', 2)
#define HXT_IOC_READY           _IO('h', 3)
#define HXT_IOC_SETUP_IRQ       _IO('h', 4)
#define HXT_IOC_WAIT_IRQ        _IOW('h', 5, uint32_t)
struct hxt_metrics { int left, right, top, bottom; };
#define HXT_IOC_METRICS         _IOW('h', 6, struct hxt_metrics)

#define CHUNK   16384

static int fd = -1;
static uint8_t scratch[CHUNK];

static void hex(const char *tag, const uint8_t *p, size_t n)
{
    size_t i;
    printf("  %-16s", tag);
    for(i = 0; i < n && i < 16; i++)
        printf(" %02x", p[i]);
    printf("%s\n", n > 16 ? " ..." : "");
}

static void cs(int on)
{
    if(ioctl(fd, HXT_IOC_SET_CS, on) < 0)
        perror("SET_CS");
}

/* One chip-select window: n bytes out, n bytes in. */
/* -v: every transfer, in mtlog's exact wording, so one parser reads this
 * log and logs/ios-mtlog-k93.txt alike and tools/compare-z2-trace.py can say
 * where the two streams first differ.
 *
 * Honest caveat, and it may matter: this is NOT full duplex.  xfer() does a
 * write() then a read(), which is two transactions on the wire, whereas the
 * iOS capture is one -- MISO there carries the answer to the PREVIOUS command
 * while the current one goes out on MOSI.  Printing them side by side makes
 * ours look full-duplex when it is not.  Compare TX, treat RX with suspicion. */
static int trace;

static void trace_xfer(const uint8_t *tx, const uint8_t *rx, size_t n)
{
    size_t i;

    printf("  SPI TX %zu:", n);
    for(i = 0; i < n; i++)
        printf(" %02x", tx[i]);
    printf(" RX %zu:", n);
    for(i = 0; i < n; i++)
        printf(" %02x", rx ? rx[i] : 0);
    printf("\n");
}

static int xfer(const uint8_t *tx, uint8_t *rx, size_t n)
{
    size_t off = 0, c;

    cs(1);
    usleep(1000);
    while(off < n) {
        c = n - off > CHUNK ? CHUNK : n - off;
        if(write(fd, tx + off, c) != (ssize_t)c) {
            perror("write");
            cs(0);
            return -1;
        }
        if(read(fd, rx ? rx + off : scratch, c) != (ssize_t)c) {
            perror("read");
            cs(0);
            return -1;
        }
        off += c;
    }
    cs(0);
    if(trace)
        trace_xfer(tx, rx, n);
    usleep(1000);
    return 0;
}

static int safe, seen_high;
static volatile uint32_t *gpio;
static char attn_level(void);
static int download_mode(int on);
static int pmu_reg(unsigned reg, int val);
static int xfer(const uint8_t *tx, uint8_t *rx, size_t n);
static void hex(const char *tag, const uint8_t *p, size_t n);
static void arm_attn(void);

#define GPIO_DISABLE0   (0x800 / 4)     /* pins 0..31, write 1 to disable */
#define GPIO_STATUS0    (0x880 / 4)     /* pins 0..31, write 1 to clear */
/* ATTN is GPIO **21** on k93.  It is 22 on p105, and 22 is what every one
 * of these reads used to say -- so `attn_level()` has been reporting a
 * completely different pad all along, and the "ATTN pin low in N of N
 * samples, now 0" line that appears in every boot log is about p105's pin,
 * not ours.  dts-k93ap.dts says so plainly against irq-gpios:
 *
 *     The ATTN interrupt is a plain number, 21 on k93 (22 on p105) -- and it
 *     is a GPIO line, unrelated to AIC irq 21 (uart0).
 *
 * and /proc/interrupts agrees: "55: ... gpio 21 Edge apple-z2".
 *
 * This did NOT affect the main path, which arms and waits through the
 * kernel's own IRQ (HXT_IOC_SETUP_IRQ / HXT_IOC_WAIT_IRQ) on the right pin.
 * It affected every direct read: the level display, the low-sample counter,
 * and -S safe mode, which polls and clears the status bit itself. */
static const unsigned attn_pin = 21;

#define ATTN_BIT        (1u << attn_pin)

static void arm_attn(void)
{
    if(safe) {
        gpio[GPIO_STATUS0] = ATTN_BIT;
        seen_high = gpio[attn_pin] & 1;
        return;
    }
    ioctl(fd, HXT_IOC_SETUP_IRQ);
}

/* ATTN's level straight from the pad: bit 0 of GPIO 21's config register
 * (0x3fa00000 + 4*21 = 0x3fa00054), a plain read with no side effects.
 * '1' idle, '0' asserted, '?' without /dev/mem. */
static volatile uint32_t *gpio;

/* enable_download, GPIO 140 -- the pin that keeps the part in firmware
 * download mode.  Config registers are at 4*pin, so this is 0x3fa00230, the
 * one p105-stage2 poking 0x602 at: iBoot's own value is 0x603 and clearing
 * the output bit drives the pin LOW, which is what k93 needs across reset
 * and the whole HBPP bootload.
 *
 * NOTHING used to raise it again.  stage2 set it low before z2-boot started
 * and it stayed low forever, so the part never left the bootloader -- every
 * post-boot reply was an HBPP status word (4ad1 then 4f81 repeating) rather
 * than anything in the e_ report dialect.  That is why swapping the post-boot
 * read command had no effect whatsoever: while this pin is asserted, no
 * report-phase command can work, so which one we send is irrelevant.
 *
 * Apple drops it 8 ms after EXECUTE -- logs/ios-mtlog-k93.txt:
 *     2569.725  SPI TX 12: 1d 53 18 00 10 00 00 01 00 00 00 29
 *     2569.733  disabling fw download mode
 *     2610.740  successfully bootloaded device
 * and only then does the report dialect answer.
 *
 * TESTED ON HARDWARE 2026-11-17, AND IT IS NOT THE ANSWER.  Releasing the
 * pin 8 ms after EXECUTE does change the behaviour -- the 4f81 wall goes away
 * -- but what replaces it is every transfer reading back 00, no ATTN, and the
 * interrupt frozen.  That is not progress: it is the documented symptom of
 * this pin being high, which dts-k93ap.dts already recorded against
 * download-gpios before any of this:
 *
 *     Held LOW across reset the chip enters HBPP and accepts firmware;
 *     left high (iBoot's 0x603) every transfer reads back zeros.
 *
 * So on k93 this pin gates the SPI data path itself, not just the bootloader,
 * and Apple's "disabling fw download mode" must be some other signal -- the
 * ADT names enable_download as k93-only with no p105 counterpart, so the
 * mapping from Apple's log line to this pin was an assumption, not a fact.
 *
 * Confirmed with a human tapping the glass, 2026-11-17, 45 s poll:
 *     0 ATTN, 0 results read, 0 of them frames (ea/eb), in 45 s
 *     ATTN pin low in 745 of 745 samples, now 0
 * The ATTN line sits stuck LOW and never edges.  ATTN is GPIO 21, a separate
 * line from the SPI data path, so if the part were running its firmware and
 * only our reads were broken, touches would still edge it.  They do not --
 * the part is simply not alive with this pin high.  The ~13 interrupts each
 * run are HBPP ATTN edges during download, while the pin is still low.
 *
 * Raising it later still, long after boot, does nothing at all: tried at
 * READY, the part went on returning 4f81 with its interrupt frozen.
 *
 * Kept behind -U so the experiment is cheap to repeat, and OFF by default. */
#define GPIO_ENABLE_DOWNLOAD    140
#define EDL_ASSERTED            0x602       /* output bit clear -> pin low */
#define EDL_RELEASED            0x603       /* iBoot's own configuration */

static int download_mode(int on)
{
    if(attn_level() == '?')         /* also forces the /dev/mem mapping */
        return -1;
    gpio[GPIO_ENABLE_DOWNLOAD] = on ? EDL_ASSERTED : EDL_RELEASED;
    return (int)gpio[GPIO_ENABLE_DOWNLOAD];
}

/* Drive a GPIO's output level without disturbing the rest of its config.
 * Bit 0 is the output value; the pin must already be an output, which these
 * are -- the apple-z2 driver sets them with gpiod_direction_output(). */
static void gpio_out(unsigned pin, int level)
{
    uint32_t v;

    if(attn_level() == '?')         /* forces the /dev/mem mapping */
        return;
    v = gpio[pin];
    gpio[pin] = level ? (v | 1) : (v & ~(uint32_t)1);
}

/* function-reset 0x1105 -> pin 141 (dts reset-gpios = <&gpio 141 0>). */
#define GPIO_RESET              141

/* The digitizer's rail on the PMU: ldo1, register 0x20 bit 0x20.  Confirmed
 * on hardware -- the part only acks with this on. */
#define PMU_LDO_REG             0x20
#define PMU_LDO_BIT             0x20

/* AppleMultitouchSPI::setPowerEnabled[false] then [true], as close as this
 * side can get.  logs/ios-mtlog-k93.txt, with the gaps that matter:
 *
 *     1672.933  Asserting reset line
 *     1672.951  enabling fw download mode
 *     1674.121  disabling cs
 *     1674.135  disabling clock
 *     1674.670  disabling power
 *     2425.963  enabling power            (750 ms off)
 *     2432.148  enabling cs               (5.7 ms after the power function)
 *     2432.175  enabling clock
 *     2448.722  ensuring S_CLK is high    (16 ms after the clock)
 *     2448.735  initiating dummy transfer
 *     2448.919  SPI TX 16: 1a a1 18 e1 x7  <- while reset is STILL ASSERTED
 *     2448.926  Deasserting reset line
 *     2451.273  scheduling bootloading with 15 ms delay
 *
 * z2-boot never did any of this: HXT_IOC_RESET is cs high, 1 ms, reset low,
 * 2 ms, reset high, and the rail is left alone entirely.
 *
 * Not reproduced here, because this side has no honest handle on them: the
 * cs and clock gating (the driver owns cs, and k93's touch clock comes from
 * a PMU GPIO whose mapping is still a TODO in the dts), and the deliberate
 * ignoring of the first interrupt.  What IS reproduced is the rail cycle,
 * the 16 ms settle, the dummy transfer taken with reset still asserted, and
 * the 15 ms before the bootload.
 *
 * The rail is restored to its exact prior value, not to a computed one, so a
 * wrong guess about the other bits in 0x20 cannot leave anything off. */
static int power_cycle(unsigned off_ms)
{
    static const uint8_t dummy[16] = {
        0x1a, 0xa1, 0x18, 0xe1, 0x18, 0xe1, 0x18, 0xe1,
        0x18, 0xe1, 0x18, 0xe1, 0x18, 0xe1, 0x18, 0xe1
    };
    uint8_t res[16];
    int was;

    was = pmu_reg(PMU_LDO_REG, -1);
    if(was < 0) {
        printf("  power cycle: cannot read PMU %02x -- skipped\n", PMU_LDO_REG);
        return -1;
    }
    printf("== power cycle (setPowerEnabled false/true), PMU %02x = %02x,"
           " %u ms off\n", PMU_LDO_REG, was, off_ms);

    gpio_out(GPIO_RESET, 0);                    /* assert reset */
    usleep(1200);
    pmu_reg(PMU_LDO_REG, was & ~PMU_LDO_BIT);   /* rail off */
    printf("  rail off: PMU %02x = %02x\n", PMU_LDO_REG,
           pmu_reg(PMU_LDO_REG, -1));
    usleep(off_ms * 1000);

    pmu_reg(PMU_LDO_REG, was);                  /* rail back, exactly */
    printf("  rail on:  PMU %02x = %02x\n", PMU_LDO_REG,
           pmu_reg(PMU_LDO_REG, -1));
    usleep(5700);                               /* power fn -> cs */
    usleep(16000);                              /* clock -> S_CLK high */

    arm_attn();
    if(xfer(dummy, res, 16))                    /* reset still asserted */
        return -1;
    hex("dummy transfer ->", res, 16);

    gpio_out(GPIO_RESET, 1);                    /* deassert reset */
    usleep(2300);
    usleep(15000);                              /* Apple's bootload delay */
    printf("  reset deasserted, ATTN now %c\n", attn_level());
    return 0;
}

static char attn_level(void)
{
    int m;

    if(!gpio) {
        m = open("/dev/mem", O_RDWR | O_SYNC);
        if(m < 0)
            return '?';
        gpio = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, m, 0x3fa00000);
        close(m);
        if(gpio == MAP_FAILED) {
            gpio = NULL;
            return '?';
        }
    }
    return gpio[attn_pin] & 1 ? '1' : '0';
}

/* grape-clk on GPIO 63, measured from the pad for 100 ms. */
static void clk_report(const char *tag)
{
    struct timespec t0, t1;
    unsigned long n = 0, ones = 0, rises = 0, run = 0, i;
    unsigned long minhi = ~0UL, maxhi = 0, minlo = ~0UL, maxlo = 0;
    long long ns;
    int last, v, seen = 0;

    if(attn_level() == '?') {
        printf("  %s: no /dev/mem, clock not measured\n", tag);
        return;
    }
    last = gpio[63] & 1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    do {
        for(i = 0; i < 4096; i++) {
            v = gpio[63] & 1;
            n++;
            ones += v;
            if(v == last) {
                run++;
                continue;
            }
            if(seen) {          /* the first run is cut by the start */
                if(last) {
                    if(run < minhi) minhi = run;
                    if(run > maxhi) maxhi = run;
                } else {
                    if(run < minlo) minlo = run;
                    if(run > maxlo) maxlo = run;
                }
            }
            seen = 1;
            rises += v;
            last = v;
            run = 1;
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        ns = (t1.tv_sec - t0.tv_sec) * 1000000000LL + (t1.tv_nsec - t0.tv_nsec);
    } while(ns < 100000000LL);
    if(!rises) {
        /* Expected on k93, and NOT a fault -- do not chase it.  GPIO 63 is
         * p105's grape-clk pad; k93 does not use it.  dts-k93ap.dts:
         * "k93 gates it from a GPIO instead (type GPIO, args 0x0 0x2000101)
         * and has no /arm-io/pwm node at all", so the gate is the PMU GPIO
         * (clock_enable-pmu, PMU GPIO0 @ 0x61) behind pmuclk-supply.
         *
         * Both of k93's real clock sources are verified running, in dmesg at
         * open, every boot:
         *     Z2-OPEN: regu_pmuclk ret=0
         *     touchclk: PWM channel 2 running, ... = 32786 Hz
         *     Z2-OPEN: clk ret=0
         *
         * This line read "stuck at 0" in every boot log the port has ever
         * produced and means nothing here -- the same wrong-pin trap as ATTN
         * on GPIO 22 (see attn_pin). */
        printf("  %s: GPIO63 no edges in %lld ms, stuck at %d (%lu samples)"
               "  -- p105's pad, EXPECTED on k93; see dmesg Z2-OPEN for the"
               " PMU/PWM clocks that k93 actually uses\n",
               tag, ns / 1000000, last, n);
        return;
    }
    /* run lengths in samples -> ns, one sample = ns / n */
    printf("  %s: GPIO63 %lld Hz, duty %lu%%, high %lld..%lld ns, low %lld..%lld ns"
           " (%lu samples, %lld ns each)\n", tag,
           rises * 1000000000LL / ns, ones * 100 / n,
           minhi * ns / n, maxhi * ns / n, minlo * ns / n, maxlo * ns / n, n, ns / n);
}

/* PMU (D1946, 0x3c on I2C0) register over /dev/i2c-0: the driver owns the
 * address, hence I2C_SLAVE_FORCE; a read is register write + read with a
 * repeated start, which is how this PMU wants it (i2c-s5l8940x.c). */
static int pmu_reg(unsigned reg, int val)
{
    struct i2c_rdwr_ioctl_data rw;
    struct i2c_msg m[2];
    uint8_t w[2] = { reg, val }, r = 0;
    int f = open("/dev/i2c-0", O_RDWR);

    if(f < 0 || ioctl(f, I2C_SLAVE_FORCE, 0x3c) < 0) {
        perror("/dev/i2c-0");
        if(f >= 0)
            close(f);
        return -1;
    }
    if(val >= 0) {
        m[0].addr = 0x3c; m[0].flags = 0; m[0].len = 2; m[0].buf = w;
        rw.msgs = m; rw.nmsgs = 1;
        if(ioctl(f, I2C_RDWR, &rw) < 0)
            perror("PMU write");
    }
    m[0].addr = 0x3c; m[0].flags = 0; m[0].len = 1; m[0].buf = w;
    m[1].addr = 0x3c; m[1].flags = I2C_M_RD; m[1].len = 1; m[1].buf = &r;
    rw.msgs = m; rw.nmsgs = 2;
    if(ioctl(f, I2C_RDWR, &rw) < 0) {
        perror("PMU read");
        close(f);
        return -1;
    }
    close(f);
    return r;
}

/* Seconds since start, and the PMU's switch registers, at each stage -- to
 * line up with a ping running on the Mac when something takes the network. */
static struct timespec t_start;
static int pmu_full;
static unsigned pmu_w[16][3], npmu_w;

static volatile uint32_t *map_ro(unsigned long pa)
{
    volatile uint32_t *p;
    int m = open("/dev/mem", O_RDONLY | O_SYNC);

    if(m < 0)
        return NULL;
    p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, m, pa);
    close(m);
    return p == MAP_FAILED ? NULL : p;
}

/* The USB side, since the network died the moment the scan started while
 * the Mac saw no detach: dwc2's own view (GOTGCTL, GINTSTS, GINTMSK, DSTS --
 * plain reads), the AIC's mask words, and what /proc/interrupts counts. */
static void usb_irq_report(void)
{
    static volatile uint32_t *otg, *aic;
    char line[256];
    FILE *f;

    if(!otg)
        otg = map_ro(0x36100000);
    if(!aic)
        aic = map_ro(0x3f204000);
    if(otg)
        printf("   dwc2 otgctl %08x gintsts %08x gintmsk %08x dsts %08x\n",
               (unsigned)otg[0x000 / 4], (unsigned)otg[0x014 / 4], (unsigned)otg[0x018 / 4],
               (unsigned)otg[0x808 / 4]);
    if(aic)
        printf("   aic mask %08x %08x %08x %08x\n", (unsigned)aic[0x100 / 4], (unsigned)aic[0x104 / 4],
               (unsigned)aic[0x108 / 4], (unsigned)aic[0x10c / 4]);
    f = fopen("/proc/interrupts", "r");
    if(!f)
        return;
    printf("   irq:");
    while(fgets(line, sizeof(line), f)) {
        char *name;
        unsigned n, cnt;
        if(sscanf(line, " %u: %u", &n, &cnt) != 2)
            continue;
        name = strrchr(line, ' ');
        if(!strstr(line, "usb") && !strstr(line, "spi") && !strstr(line, "gpio") &&
           !strstr(line, "z2") && !strstr(line, "i2c"))
            continue;
        if(name)
            name[strcspn(name, "\n")] = 0;
        printf(" %u=%u%s", n, cnt, name ? name : "");
    }
    printf("\n");
    fclose(f);
}

static void stamp(const char *what)
{
    struct timespec t;
    unsigned r;
    int v;

    clock_gettime(CLOCK_MONOTONIC, &t);
    printf("== [t+%.2f s] %s  PMU 20..27:", (t.tv_sec - t_start.tv_sec) + (t.tv_nsec - t_start.tv_nsec) / 1e9, what);
    for(r = 0x20; r < 0x28; r++) {
        v = pmu_reg(r, -1);
        if(v < 0)
            printf(" --");
        else
            printf(" %02x", v);
    }
    printf("\n");
    if(pmu_full && strcmp(what, "polling")) {
        for(r = 0; r < 0x80; r++) {
            if(r % 16 == 0)
                printf("   PMU %02x:", r);
            v = pmu_reg(r, -1);
            printf(v < 0 ? " --" : " %02x", v);
            if(r % 16 == 15)
                printf("\n");
        }
    }
    usb_irq_report();
}

/* 1 if ATTN arrived within ms.  -S: the pad's latch, or a high-to-low seen
 * by polling -- the chip holds ATTN low for milliseconds, polling is ~100 us. */
static int wait_attn(unsigned ms)
{
    struct timespec t0, t1;

    if(!safe)
        return ioctl(fd, HXT_IOC_WAIT_IRQ, ms) == 0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for(;;) {
        if(gpio[GPIO_STATUS0] & ATTN_BIT) {
            gpio[GPIO_STATUS0] = ATTN_BIT;
            return 1;
        }
        if(gpio[attn_pin] & 1)
            seen_high = 1;
        else if(seen_high)
            return 1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 >= (long)ms)
            return 0;
        usleep(100);
    }
}

/* ---- HBPP ------------------------------------------------------------ */

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = v >> 8; p[1] = v; p[2] = v >> 24; p[3] = v >> 16;
}

static uint16_t sum16(const uint8_t *p, size_t n)
{
    uint16_t s = 0;
    while(n--)
        s += *p++;
    return s;
}

static int atn_ack(uint16_t *st)
{
    uint8_t tx[2] = { 0x1a, 0xa1 }, rx[2];
    if(xfer(tx, rx, 2))
        return -1;
    *st = rx[0] << 8 | rx[1];
    return 0;
}

static int long_atn_ack(uint32_t *v)
{
    uint8_t tx[8] = { 0x1a, 0xa1, 0x18, 0xe1, 0x18, 0xe1, 0x18, 0xe1 }, rx[8];
    if(xfer(tx, rx, 8))
        return -1;
    *v = (uint32_t)rx[4] << 24 | (uint32_t)rx[5] << 16 | (uint32_t)rx[2] << 8 | rx[3];
    return 0;
}

static int is_status_word(uint16_t w)
{
    return w == 0x18e1 || w == 0x1aa1 || w == 0x1f01 || w == 0x4879 ||
           w == 0x4969 || w == 0x4ad1 || w == 0x4bc1;
}

static int hbpp_check(void)
{
    uint8_t tx[16] = { 0x1a, 0xa1 }, rx[16];
    int i;
    for(i = 2; i < 16; i += 2) {
        tx[i] = 0x18;
        tx[i + 1] = 0xe1;
    }
    if(xfer(tx, rx, 16))
        return 0;
    hex("HBPP check ->", rx, 16);
    return is_status_word(rx[0] << 8 | rx[1]) && is_status_word(rx[2] << 8 | rx[3]);
}

static int reg_read(uint32_t addr, uint32_t *v)
{
    uint8_t p[8] = { 0x1c, 0x73 };
    uint16_t c;
    int attn;

    put32(p + 2, addr);
    c = sum16(p + 2, 4);
    p[6] = c >> 8; p[7] = c;
    arm_attn();
    if(xfer(p, NULL, 8))
        return -1;
    attn = wait_attn(20);
    if(long_atn_ack(v))
        return -1;
    printf("  read  %08x = %08x%s\n", addr, *v, attn ? "" : "   (no ATTN)");
    return 0;
}

static int reg_write(uint32_t addr, uint32_t val, uint32_t mask)
{
    uint8_t p[16] = { 0x1e, 0x33 };
    uint16_t c, st;
    int attn;

    put32(p + 2, addr);
    put32(p + 6, mask);
    put32(p + 10, val);
    c = sum16(p + 2, 12);
    p[14] = c >> 8; p[15] = c;
    arm_attn();
    if(xfer(p, NULL, 16))
        return -1;
    attn = wait_attn(20);
    if(atn_ack(&st))
        return -1;
    printf("  write %08x <- %08x (mask %08x): ack %04x%s%s\n", addr, val, mask, st,
           st == 0x4ad1 ? "" : "   NOT 4ad1", attn ? "" : "   (no ATTN)");
    return st == 0x4ad1 ? 0 : -1;
}

/* A blob into the chip's memory the way MTSPIBootloader_Z2 sends calibration
 * (0x80607f04): DATA packets of at most 0x3f0 bytes, each answered by
 * ATN_ACK 4bc1, up to five tries per packet.  The length is padded to whole
 * words with zeros, as iOS rounds it up. */
static int download(const char *what, uint32_t addr, const uint8_t *src, size_t len)
{
    static uint8_t pkt[2 + 10 + 0x3f0 + 4];
    size_t alen = (len + 3) & ~(size_t)3, off, chunk, i;
    uint8_t *o, w[4];
    uint32_t dsum;
    uint16_t st = 0;
    int tries, attn;

    for(off = 0; off < alen; off += chunk) {
        chunk = alen - off > 0x3f0 ? 0x3f0 : alen - off;
        pkt[0] = 0x18; pkt[1] = 0xe1;
        o = pkt + 2;
        o[0] = 0x30; o[1] = 0x01;
        o[2] = chunk >> 10; o[3] = chunk >> 2;
        put32(o + 4, addr + off);
        o[8] = sum16(o + 2, 6) >> 8; o[9] = sum16(o + 2, 6);
        dsum = 0;
        for(i = 0; i < chunk; i += 4) {
            memset(w, 0, 4);
            memcpy(w, src + off + i, off + i + 4 <= len ? 4 : len > off + i ? len - off - i : 0);
            put32(o + 10 + i, (uint32_t)w[3] << 24 | (uint32_t)w[2] << 16 | w[1] << 8 | w[0]);
            dsum += o[10 + i] + o[11 + i] + o[12 + i] + o[13 + i];
        }
        put32(o + 10 + chunk, dsum);
        for(tries = 0; tries < 5; tries++) {
            arm_attn();
            if(xfer(pkt, NULL, chunk + 16))
                return -1;
            attn = wait_attn(200);
            if(atn_ack(&st))
                return -1;
            if(st == 0x4bc1)
                break;
            printf("  %s @ %08x: ack %04x%s, retrying\n", what, addr + (uint32_t)off, st,
                   attn ? "" : " (no ATTN)");
        }
        if(st != 0x4bc1) {
            printf("  %s @ %08x: gave up after 5 tries\n", what, addr + (uint32_t)off);
            return -1;
        }
    }
    printf("  %s: %zu bytes to %08x, every packet 4bc1\n", what, len, addr);
    return 0;
}

static uint8_t *load_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *p;
    long sz;

    if(!f) {
        perror(path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    rewind(f);
    p = malloc(sz > 0 ? sz : 1);
    if(!p || fread(p, 1, sz, f) != (size_t)sz) {
        fprintf(stderr, "%s: short read\n", path);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = sz;
    return p;
}

static int execute(uint32_t addr)
{
    uint8_t p[12] = { 0x1d, 0x53 };
    uint16_t c;

    put32(p + 2, addr);
    put32(p + 6, 1);
    c = sum16(p + 2, 8);
    p[10] = c >> 8; p[11] = c;
    hex("EXECUTE", p, 12);
    return xfer(p, NULL, 12);
}

/* ---- the firmware, out of the mtprops -------------------------------- */

static int b64(int ch)
{
    if(ch >= 'A' && ch <= 'Z') return ch - 'A';
    if(ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if(ch >= '0' && ch <= '9') return ch - '0' + 52;
    if(ch == '+') return 62;
    if(ch == '/') return 63;
    return -1;
}

static uint8_t *load_firmware(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *txt, *p, *e;
    long sz;
    uint8_t *out;
    unsigned acc = 0, bits = 0;
    size_t n = 0;

    if(!f) {
        perror(path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    rewind(f);
    txt = malloc(sz + 1);
    if(!txt || fread(txt, 1, sz, f) != (size_t)sz) {
        fprintf(stderr, "%s: short read\n", path);
        return NULL;
    }
    fclose(f);
    txt[sz] = 0;

    p = strstr(txt, "<key>PreconstructedBootloadPacketType</key>");
    if(p && (p = strstr(p, "<string>")) && (e = strchr(p + 8, '<')))
        printf("  packet type %.*s\n", (int)(e - p - 8), p + 8);
    p = strstr(txt, "<key>Constructed Firmware</key>");
    if(!p || !(p = strstr(p, "<data>")) || !(e = strstr(p, "</data>"))) {
        fprintf(stderr, "%s: no Constructed Firmware\n", path);
        return NULL;
    }
    out = malloc(e - p);
    for(p += 6; p < e; p++) {
        int v = b64(*p);
        if(v < 0)
            continue;
        acc = acc << 6 | v;
        bits += 6;
        if(bits >= 8) {
            bits -= 8;
            out[n++] = acc >> bits;
        }
    }
    free(txt);
    *len = n;
    return out;
}

/* The real Z2 result read, ported from deviceReadResultData (0x806ecee0).
   cmd is 0xea, or 0xeb when the driver's +0x218 variant flag is set; seq is
   the +0x84a toggle.  Returns rx[0] so the caller can see whether the chip
   framed a reply at all. */
static int z2_result_read(uint8_t cmd, uint8_t seq, size_t len)
{
    uint8_t tx[256], rx[256];
    unsigned sum = 0;
    size_t i;

    if(len < 16 || len > sizeof tx)
        len = 16;
    memset(tx, 0, len);
    tx[0] = cmd;
    tx[1] = seq;
    tx[2] = 0x01;
    for(i = 0; i < 0x0e; i++)
        sum += tx[i];
    tx[len - 2] = sum & 0xff;
    tx[len - 1] = (sum >> 8) & 0xff;

    arm_attn();
    if(xfer(tx, rx, len))
        return -1;

    printf("  Z2 read cmd=%02x seq=%02x len=%zu ->", cmd, seq, len);
    for(i = 0; i < (len < 16 ? len : 16); i++)
        printf(" %02x", rx[i]);
    sum = 0;
    for(i = 0; i < 5; i++)
        sum += rx[i];
    printf("\n     rx[0]=%02x (want ea/eb)  hdr sum lsb=%02x (want 00)  len=%u\n",
           rx[0], sum & 0xff, rx[2] | rx[3] << 8);
    return rx[0];
}

/* ---- post-boot, as iOS does it ----------------------------------------- */

static int z2_quiet(const uint8_t *in, uint8_t *r)
{
    uint8_t b[16];
    uint16_t s;

    memcpy(b, in, 16);
    s = sum16(b, 14);
    b[14] = s; b[15] = s >> 8;
    return xfer(b, r, 16);
}

static int z2_cmd(const uint8_t *in, uint8_t *res)
{
    uint8_t r[16];

    if(z2_quiet(in, r))
        return -1;
    printf("  cmd %02x %02x ->", in[0], in[1]);
    hex("", r, 16);
    if(res)
        memcpy(res, r, 16);
    return 0;
}

/* e3 id, twice: the answer to a command comes back during the next
 * transfer.  1 and the 16 answer bytes -- e3 id status len(LE16) data[9]
 * csum -- when it is that report's, with a good sum. */
static int get_report(uint8_t id, uint8_t *r)
{
    uint8_t c[16] = { 0xe3, id };

    if(z2_quiet(c, r) || z2_quiet(c, r))
        return 0;
    return r[0] == 0xe3 && r[1] == id && (r[14] | r[15] << 8) == sum16(r, 14);
}

static void list_reports(void)
{
    uint8_t r[16];
    unsigned id, n = 0;

    printf("== reports the chip answers (e3 id): status, length, first bytes\n");
    char other[256 * 6] = "", *o = other;

    for(id = 0; id < 256; id++) {
        if(!get_report(id, r))
            continue;
        if(r[2] != 0) {
            o += sprintf(o, " %02x:%02x", id, r[2]);
            continue;
        }
        printf("  %02x: len %-4u", id, r[3] | r[4] << 8);
        hex("", r + 5, 9);
        n++;
    }
    printf("  %u reports; answered with another status (id:status):%s\n", n, other);
}

/* GET report the way AppleMultitouchZ2SPI's control read does it: a stage-0
 * command, then stage 1 which carries the answer -- 16 bytes for a short
 * read (e6), len + 5 for a long one (e7), the csum at the very end. */
static uint8_t d9[64];          /* the last answer to GET d9 */

static void ios_get(uint8_t id, unsigned len, int lng)
{
    uint8_t c[16], r[16], b[64], a[64];
    uint16_t s;
    unsigned n, infolen;

    /* ASK FIRST.  Apple never issues a control read without preceding it with
     * "get report info" -- e3 <id>, twice, the second carrying the answer:
     *
     *     e3 d1 ...          (stage 1)
     *     e3 d1 ...          (stage 2 -> e3 d1 00 01 00 13 ...)
     *     e6 d1 00 01        (control read stage 1)
     *     e6 d1 01 01        (control read stage 2)
     *
     * We used to skip straight to the e6 with a hardcoded length.  That is
     * the FIRST divergence from Apple's stream after EXECUTE -- two transfers
     * in -- found by tools/compare-z2-trace.py rather than by guessing.
     *
     * Taking the length from the reply also makes the hardcoded lengths
     * self-correcting: d9 answers 8, not the 16 this was once asked for. */
    memset(c, 0, 16);
    c[0] = 0xe3; c[1] = id;
    s = sum16(c, 14); c[14] = s; c[15] = s >> 8;
    if(z2_quiet(c, r) || z2_quiet(c, r))
        return;
    if(r[0] == 0xe3 && r[1] == id && (r[14] | r[15] << 8) == sum16(r, 14)) {
        infolen = r[3] | r[4] << 8;
        if(infolen && infolen != len) {
            printf("  report %02x: info says len %u, caller said %u"
                   " -- using %u\n", id, infolen, len, infolen);
            len = infolen;
        }
    } else {
        printf("  report %02x: no usable info reply, using caller's len %u\n",
               id, len);
    }

    memset(c, 0, 16);
    c[0] = lng ? 0xe7 : 0xe6; c[1] = id; c[2] = 0; c[3] = len;
    s = c[0] + id + len;
    n = lng ? len + 5 : 16;

    c[14] = s; c[15] = s >> 8;
    if(xfer(c, r, 16) || n > sizeof(b))
        return;
    memset(b, 0, n);
    memcpy(b, c, 4);
    b[2] = 1;
    b[n - 2] = s; b[n - 1] = s >> 8;
    if(xfer(b, a, n))
        return;
    if(id == 0xd9)
        memcpy(d9, a, n);
    printf("  GET %02x ->", id);
    hex("", a, n);
    if(n > 16)
        hex("     ...", a + 16, n - 16);
}

/* The two e3 <id> transfers on their own -- "get report info" with no write
 * after it.  Apple does exactly this for report 0x9D: it logs
 * "SET report: 0x9D length: 8", asks, gets status byte 02 back, and then
 * abandons the write.  The query still goes out on the wire, so leaving it
 * out puts our stream out of step with Apple's from that point on. */
static void probe_report(uint8_t id)
{
    uint8_t c[16], r[16];
    uint16_t s;

    memset(c, 0, 16);
    c[0] = 0xe3; c[1] = id;
    s = sum16(c, 14); c[14] = s; c[15] = s >> 8;
    z2_quiet(c, r);
    z2_quiet(c, r);
    printf("  probe report %02x -> status %02x len %u\n",
           id, r[2], r[3] | r[4] << 8);
}

/* Same rule as ios_get: ASK FIRST.  Apple precedes every control write with
 * "get report info" -- e3 <id> twice -- exactly as it does every control
 * read:
 *     e3 bf ...                 (stage 1)
 *     e3 bf ...                 (stage 2 -> e3 bf 00 04 00 9d 01 09 ...)
 *     e4 bf 04 9f 03 0b 02      (control write)
 *     e1 00                     (get last CMD status)
 * We used to jump straight to the e4.  Found by tools/compare-z2-trace.py as
 * the next divergence after the ios_get one was fixed. */
static void set_report(uint8_t id, const uint8_t *data, uint8_t len)
{
    uint8_t c[16], r[16];
    uint16_t s;

    memset(c, 0, 16);
    c[0] = 0xe3; c[1] = id;
    s = sum16(c, 14); c[14] = s; c[15] = s >> 8;
    z2_quiet(c, r);
    z2_quiet(c, r);

    memset(c, 0, 16);
    c[0] = 0xe4; c[1] = id; c[2] = len;
    memcpy(c + 3, data, len);
    z2_cmd(c, NULL);
    memset(c, 0, 16);           /* a clean e1 00, as iOS sends it */
    c[0] = 0xe1;
    z2_cmd(c, NULL);
}

/* Frames, read here instead of by the kernel, so nothing depends on how
 * the driver's READY path treats them.  AppleMultitouchZ2SPI, with the flag
 * finishStarting sets once it has seen HBPP (so 0xeb, not 0xea):
 *   result length (0x80605be0): {eb, seq, 0.., sum16 of [0..13] LE}; the
 *     answer is good if [0] & 0xf0 == 0xe0 and [14..15] is its own sum --
 *     any 0xeX, not only ea/eb -- and [1..2] is the length
 *   result data (0x80605d5c), only for a non-zero length: {eb, seq, 1, 0..}
 *     over length + 5 bytes, sum16 of [0..13] in the last two; the answer
 *     starts ea (or eb), its first five bytes sum to 0 mod 256, [2..3] is
 *     the payload length and the payload's sum16 is in the last two bytes
 *   seq goes 1, 2, 1, ... after each good read.
 *
 * Frame payload layout, decoded from logs/ios-mtlog-k93.txt:
 *   [0..25]   header, 26 bytes
 *   [26 + 30*i]  finger i, 30 bytes each
 *       +3  y, little-endian u16, 0..14745
 *       +5  x, little-endian u16, 0..19660
 *   A one-finger frame is length 0x38 (56) and a two-finger frame 0x56 (86):
 *   86 - 56 = 30, which is where the stride comes from.  Verified over all
 *   62 frames in the capture -- 70 pairs, every one inside the d9 extents. */
static void poll_frames(int secs)
{
    uint8_t q[16], r[16], last[16] = { 0 }, lastfr[32] = { 0 }, pkt[2048], fr[2048];
    unsigned seq = 1, nattn = 0, nframes = 0, nres = 0, nlow = 0, nsamp = 0, lines = 0, len, n;
    time_t end = time(NULL) + secs;
    uint16_t s;
    int attn, good;
    char lvl;

    time_t next = time(NULL) + 2;

    printf("== poll %d s before READY -- touch the glass now (L = ATTN pin level)\n", secs);
    while(time(NULL) < end) {
        if(time(NULL) >= next) {
            stamp("polling");
            next = time(NULL) + 2;
        }
        arm_attn();
        attn = wait_attn(50);
        nattn += attn;
        lvl = attn_level();
        nsamp++;
        nlow += lvl == '0';
        memset(q, 0, 16);
        q[0] = 0xeb; q[1] = seq;
        s = sum16(q, 14); q[14] = s; q[15] = s >> 8;
        if(xfer(q, r, 16))
            break;
        len = r[1] | r[2] << 8;
        good = (r[0] & 0xf0) == 0xe0 && (r[14] | r[15] << 8) == sum16(r, 14);
        if(good && len) {
            nres++;
            n = len + 5 > sizeof(pkt) ? sizeof(pkt) : len + 5;
            if(n < 16)
                n = 16;
            memset(pkt, 0, n);
            pkt[0] = 0xeb; pkt[1] = seq; pkt[2] = 1;
            s = sum16(pkt, 14); pkt[n - 2] = s; pkt[n - 1] = s >> 8;
            if(xfer(pkt, fr, n))
                break;
            if(fr[0] == 0xea || fr[0] == 0xeb) {
                nframes++;
                seq = seq == 1 ? 2 : 1;
            }
            if((attn || memcmp(fr, lastfr, n < 32 ? n : 32)) && lines++ < 60) {
                printf("  %s L%c len %-4u", attn ? "ATTN" : "    ", lvl, len);
                hex("", r, 16);
                printf("            data");
                hex("", fr, n);
                if(n > 16)
                    hex("        ...", fr + 16, n - 16);
            }
            memcpy(lastfr, fr, n < 32 ? n : 32);
        } else if(attn || memcmp(r, last, 16)) {
            if(lines++ < 60) {
                printf("  %s L%c %s", attn ? "ATTN" : "    ", lvl, good ? "no data " : "bad hdr ");
                hex("", r, 16);
            }
        }
        memcpy(last, r, 16);
    }
    printf("  %u ATTN, %u results read, %u of them frames (ea/eb), in %d s\n", nattn, nres, nframes, secs);
    printf("  ATTN pin low in %u of %u samples, now %c\n", nlow, nsamp, attn_level());
}

int main(int argc, char **argv)
{
    const char *mtprops = "/lib/firmware/P105.mtprops", *calpath = NULL, *proxpath = NULL;
    char *modes = NULL;
    int opt, noscan = 0, nocal = 0, opmode = 0, nodef = 0, pmugpio = -1, listrep = 0, hold = -1, noready = 0, poll = 0, wake = 0;
    uint8_t *fw, *cal = NULL, *prox = NULL, c[16], res[16];
    size_t fwlen, callen = 0, proxlen = 0;
    uint32_t ver, v, fll = 0x17c9;
    uint32_t cal_addr = 0x10009000;
    uint32_t exec_addr = 0x10003400, fll_addr = 0x10003060;
    int z2seq = 0, drop_dl = 0;
    unsigned pcycle = 0;
    int z2read = 0;
    uint32_t post_hz = 0;
    uint16_t st;
    struct hxt_metrics m = { 0, 0, 0, 0 };
    unsigned i;

    while((opt = getopt(argc, argv, "a:e:m:c:F:G:P:Ro:BnAWXNSDZYUvC:H:M:p:t:")) != -1) {
        switch(opt) {
        case 'a': cal_addr = strtoul(optarg, NULL, 0); break;
        case 'e': exec_addr = strtoul(optarg, NULL, 0); break;
        case 'Z': z2seq = 1; break;
        case 'U': drop_dl = 1; break;
        case 'C': pcycle = strtoul(optarg, NULL, 0); break;
        case 'v': trace = 1; break;
        case 'Y': z2read = 1; break;
        case 'H': post_hz = strtoul(optarg, NULL, 0); break;
        case 'm': fll_addr = strtoul(optarg, NULL, 0); break;
        case 'c': calpath = optarg; break;
        case 'P': proxpath = optarg; break;
        case 'B': noscan = 1; break;
        case 'n': nocal = 1; break;
        case 'A': opmode = 1; break;
        case 'N': noready = 1; break;
        case 'S': safe = 1; break;
        case 'D': pmu_full = 1; break;
        case 'M':
            if(npmu_w < 16 && sscanf(optarg, "%x:%x:%x", &pmu_w[npmu_w][0], &pmu_w[npmu_w][1], &pmu_w[npmu_w][2]) == 3)
                npmu_w++;
            else
                fprintf(stderr, "-M wants reg:mask:val in hex\n");
            break;
        case 'W': wake = 1; break;
        case 'X': nodef = 1; break;
        case 'p': poll = atoi(optarg); break;
        case 't': hold = atoi(optarg); break;
        case 'F': fll = strtoul(optarg, NULL, 0); break;
        case 'G': pmugpio = strtoul(optarg, NULL, 0) & 0xff; break;
        case 'R': listrep = 1; break;
        case 'o': modes = optarg; break;
        default:
            fprintf(stderr, "usage: %s [-Z] [-Y] [-H hz] [-a cal-dl-addr] [-e fw-execute-addr] [-m fll-mval-addr] [-c cal] [-P proxcal] [-F fll-mval] [-G pmu-gpio0] [-R] [-o m,m..] [-B] [-n] [-A] [-W] [-X] [-p secs] [-t secs] [-S] [-D] [-M reg:mask:val].. [-N] [mtprops]\n", argv[0]);
            return 2;
        }
    }
    if(optind < argc)
        mtprops = argv[optind];
    setvbuf(stdout, NULL, _IOLBF, 0);
    clock_gettime(CLOCK_MONOTONIC, &t_start);

    printf("== firmware\n");
    fw = load_firmware(mtprops, &fwlen);
    if(!fw)
        return 1;
    printf("  %zu bytes, starts", fwlen);
    hex("", fw, 16);
    if(calpath) {
        cal = load_file(calpath, &callen);
        if(!cal)
            return 1;
        printf("  calibration %s, %zu bytes, starts", calpath, callen);
        hex("", cal, callen);
    }
    if(proxpath) {
        prox = load_file(proxpath, &proxlen);
        if(!prox)
            return 1;
        printf("  prox calibration %s, %zu bytes, starts", proxpath, proxlen);
        hex("", prox, proxlen);
    }

    fd = open("/dev/hx-touch", O_RDWR);
    if(fd < 0) {
        perror("/dev/hx-touch");
        return 1;
    }

    if(safe) {
        if(attn_level() == '?') {
            printf("-S needs /dev/mem\n");
            return 1;
        }
        gpio[GPIO_DISABLE0] = ATTN_BIT;
        gpio[GPIO_STATUS0] = ATTN_BIT;
        printf("== -S: ATTN's interrupt masked in the GPIO block, watching the pad (cfg %08x)\n",
               (unsigned)gpio[attn_pin]);
    }

    stamp("opened");
    for(i = 0; i < npmu_w; i++) {
        int was = pmu_reg(pmu_w[i][0], -1), now;
        if(was < 0)
            continue;
        now = pmu_reg(pmu_w[i][0], (was & ~pmu_w[i][1]) | (pmu_w[i][2] & pmu_w[i][1]));
        printf("== -M PMU %02x: %02x -> %02x (mask %02x val %02x)\n", pmu_w[i][0], was, now,
               pmu_w[i][1], pmu_w[i][2]);
    }
    if(npmu_w)
        usleep(10000);
    printf("== clock and PMU GPIO0 after open\n");
    printf("  PMU 0x61 = %02x\n", pmu_reg(0x61, -1));
    clk_report("open");
    if(pmugpio >= 0) {
        printf("  PMU 0x61 <- %02x, reads %02x\n", pmugpio, pmu_reg(0x61, pmugpio));
        usleep(5000);
        clk_report("after -G");
    }

    if(pcycle)
        power_cycle(pcycle);

    printf("== reset\n");
    /* hx-touchd's order, which the chip has answered: a reset, one transfer
     * with chip select off so the controller has driven the clock to its idle
     * level, then the reset that counts -- iOS's resetDevice likewise starts
     * with "ensuring S_CLK is high". */
    if(ioctl(fd, HXT_IOC_RESET) < 0)
        perror("RESET");
    memset(c, 0, 4);
    if(write(fd, c, 4) == 4 && read(fd, res, 4) == 4)
        hex("idle transfer ->", res, 4);
    usleep(1000);
    arm_attn();
    if(ioctl(fd, HXT_IOC_RESET) < 0)
        perror("RESET");
    printf("  boot ATTN: %s\n", wait_attn(500) ? "yes" : "NO (500 ms)");
    if(wake) {
        c[0] = 0x19; c[1] = 0xc1;
        xfer(c, res, 2);
        hex("REQ_WAKEUP ->", res, 2);
        usleep(10000);
    }
    if(!hbpp_check())
        printf("  not in HBPP -- carrying on to see what the chip does\n");

    /* CALIBRATION FIRST, THEN THE FIRMWARE.  This order is Apple's, and we
     * had it the other way round.  logs/ios-mtlog-k93.txt, inside
     * MTSPIBootloader_Z2::bootloadDevice():
     *
     *     2466.659  sending calibration bytes
     *     2466.665  constructing HBPP DATA packet with 1008 bytes payload
     *     2467.804  SPI TX 2: 1a a1  RX 2: 4b c1
     *     2467.811  constructing HBPP DATA packet with 16 bytes payload
     *     2468.088  SPI TX 2: 1a a1  RX 2: 4b c1
     *     2468.095  sending preconstructed firmware with 49916 bytes
     *     2501.558  performing HBPP ATN_ACK
     *
     * Note the packetisation was already right: download() chunks at 0x3f0 =
     * 1008 bytes and the wire packet is chunk + 16, so our 1024- and 32-byte
     * transfers are exactly Apple's 1008- and 16-byte payloads.  Only the
     * order was wrong. */
    if(prox || cal) {
        printf("== calibration (MTSPIBootloader_Z2: prox first, then the panel's)\n");
        if(prox && download("prox calibration", cal_addr + 0x600, prox, proxlen))
            return 1;
        if(cal && download("calibration", cal_addr, cal, callen))
            return 1;
    }

    printf("== download\n");
    arm_attn();
    if(xfer(fw, NULL, fwlen))
        return 1;
    printf("  ATTN after download: %s\n", wait_attn(200) ? "yes" : "no");
    if(atn_ack(&st))
        return 1;
    printf("  ack %04x%s\n", st, st == 0x4bc1 ? " (firmware accepted)" : "   NOT 4bc1");

    if(!nocal) {
        printf("== performCalibSeq (%s)\n", z2seq ? "MTSPIBootloader_Z2" : "MTSPIBootloader_N1");
        reg_read(0x10008ffc, &ver);
        if(z2seq) {
            /* MTSPIBootloader_Z2::performCalibSeq, 0x806eeaa0.  The writes are
               skipped entirely when the version already reads 0x5a020028. */
            printf("   Z2 version 0x%08x%s\n", ver,
                   ver == 0x5a020028 ? " == 0x5a020028, skipping writes" : "");
            if(ver != 0x5a020028) {
                reg_write(fll_addr, fll, 0x1fff);           /* fll-mval, masked */
                reg_write(0x10001c08, 0x840000, 0xff0000);
                reg_write(0x1000300c, 0x00000005, 0x85);
                reg_write(0x1000304c, 0x00000020, 0xffffffff);
            }
        } else {
        reg_write(fll_addr, fll, 0xffffffff);               /* fll-mval */
        if(!nodef)
            reg_write(0x1000305c, 0x20, 0xffffffff);        /* ref-clk-div, N1 default */
        reg_write(0x10003058, 6, 0xffffffff);
        if(!nodef)
            reg_write(0x10003000, ver == 0x434d11a0 ? 2 : 3, 0xffffffff); /* const-cal, N1 default */
        reg_write(0x10003518, 1, 0xffffffff);               /* clk32-clock-enable */
        /* SPI_APU_EN -- N1 ONLY.  The k93 capture has
         * AppleMultitouchZ2SPI going straight from the fourth register write
         * to the calibration request: no MemRead here, and so no long
         * ATN_ACK after it either.  We were issuing both, which is two extra
         * HBPP transactions in the critical path immediately before 1f 01.
         *
         * Found by walking tools/compare-z2-trace.py BACKWARD from EXECUTE.
         * The forward pass aligns ON EXECUTE and so is structurally blind to
         * the entire HBPP phase, which is where this lived.
         *
         * The header comment above derives this read from the kext, where it
         * is present and logged -- but evidently not on the path this part
         * actually takes. */
        reg_read(0x10003800, &v);
        }
        c[0] = 0x1f; c[1] = 0x01;
        arm_attn();
        xfer(c, res, 2);
        hex("calib request ->", res, 2);
        usleep(65000);
        printf("  ATTN during calibration: %s\n", wait_attn(100) ? "yes" : "no");
        if(atn_ack(&st) == 0)
            printf("  calibration ack %04x\n", st);
    }

    printf("== execute\n");
    arm_attn();
    execute(exec_addr);

    /* 8 ms, then release enable_download -- Apple's spacing exactly.  The
     * remaining 32 ms keeps the old 40 ms total before ATTN is sampled. */
    usleep(8000);
    if(drop_dl) {
        int g = download_mode(0);
        printf("  -U: enable_download released (gpio %d = %03x)"
               " -- expect every transfer to read 00\n",
               GPIO_ENABLE_DOWNLOAD, g);
    }
    usleep(32000);
    printf("  ATTN after execute: %s\n", wait_attn(200) ? "yes" : "no");

    stamp("executed");
    if(post_hz) {
        uint32_t hz = post_hz;
        if(ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0)
            perror("  SPI_IOC_WR_MAX_SPEED_HZ");
        else {
            hz = 0;
            ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &hz);
            printf("  post-boot SPI clock now %u Hz\n", hz);
        }
    }
    if(z2read) {
        printf("== post-boot (AppleMultitouchZ2SPI deviceReadResultData)\n");
        z2_result_read(0xea, 0x01, 16);
        usleep(2000);
        z2_result_read(0xea, 0x02, 16);
        usleep(2000);
        z2_result_read(0xeb, 0x01, 16);
        usleep(2000);
        z2_result_read(0xea, 0x01, 64);
    }
    /* No 0xee here.  z2-boot used to open the post-boot phase with it,
     * sourced from upstream's logs/ios-mtlog1.txt -- which is a p105 / N1
     * capture.  In our own k93 capture (logs/ios-mtlog-k93.txt, 558 lines of
     * AppleMultitouchZ2SPI driving THIS part) Apple never sends 0xee, not
     * once.  The post-boot commands a Z2 has are e1 e2 e3 e4 e6 e7 eb.
     * Sending 0xee first is the likeliest source of the 4f 81 wall: the chip
     * was being asked for something it does not implement, before anything
     * else was tried. */
    printf("== post-boot (iOS, logs/ios-mtlog-k93.txt)\n");
    memset(c, 0, 16); c[0] = 0xe2;
    z2_cmd(c, res);
    z2_cmd(c, res);
    printf("  device info: family %02x, max packet %u\n", res[1], res[3] | res[4] << 8);
    ios_get(0xd1, 1, 0);
    ios_get(0xd3, 12, 1);
    ios_get(0xd0, 8, 0);
    ios_get(0xa1, 6, 0);
    /* Short (e6), length 8 -- not long/16.  "Getting report info for 0xD9"
     * in the capture answers e3 d9 00 08 00 ..., and Apple then issues
     * e6 d9 00 08, a short read.  Asking for a long 16 is p105's shape. */
    ios_get(0xd9, 8, 0);
    if(opmode) {
        static const uint8_t op[1] = { 0 };
        printf("  operating mode: report ab = 00 (the driver, once, at start)\n");
        set_report(0xab, op, 1);
    }
    if(!noscan) {
        /* 9f 03 0b 02, from the k93 capture -- Apple writes exactly this,
         * twice, and the e3 bf readback afterwards shows it took:
         *   e4 bf 04 9f 03 0b 02 ...
         *   e3 bf 00 04 00 9f 03 0b 02 ...
         * The old 9b 0b 0b 02 was p105's. */
        static const uint8_t bf[4] = { 0x9f, 0x03, 0x0b, 0x02 }, af[1] = { 0 };
        printf("  bf = 9f 03 0b 02, af = 00, twice (userspace, what starts the scan)\n");
        set_report(0xbf, bf, 4);
        set_report(0xaf, af, 1);
        probe_report(0x9d);     /* Apple asks and then declines to write */
        set_report(0xbf, bf, 4);
        set_report(0xaf, af, 1);
        stamp("bf/af sent");
    }

    if(listrep)
        list_reports();

    if(modes) {
        char *p = modes;
        uint8_t op[1];
        while(*p) {
            op[0] = strtoul(p, &p, 0);
            printf("== operating mode %02x\n", op[0]);
            set_report(0xab, op, 1);
            if(get_report(0xab, res))
                hex("  ab reads", res, 16);
            else
                hex("  ab: no answer", res, 16);
            poll_frames(poll > 0 ? poll : 5);
            while(*p == ',' || *p == ' ')
                p++;
        }
    } else if(poll > 0) {
        stamp("poll starts");
        poll_frames(poll);
        stamp("poll done");
    }
    clk_report("before READY");

    if(noready) {
        stamp("closing (-N)");
        close(fd);
        stamp("closed");
        return 0;
    }
    /* The surface, from report d9.  On k93 that is a SHORT read whose
     * 8-byte payload is two little-endian u32: y extent then x extent.  In
     * the capture: e6 d9 00 | 99 39 00 00 cc 4c 00 00 | ... -> 14745 and
     * 19660, whose ratio is 1.33335 -- the panel's 4:3, which is the first
     * corroboration.
     *
     * The second is stronger.  Every frame payload is a 26-byte header then
     * 30 bytes per finger, and each finger carries y at +3 and x at +5 as
     * little-endian u16.  Across the 62 frames in the capture that is 70
     * coordinate pairs, and ALL 70 fall inside these extents, in this order,
     * with none outside.  So the origin is 0,0 and these are the maxima.
     *
     * The old code read four signed int16 out of a LONG d9 at [11..18] and
     * produced -114 -114 11741 15738.  That was p105's report shape; on a
     * short d9 those offsets are past the payload entirely. */
    if(d9[0] == 0xe6 && d9[1] == 0xd9 && d9[2] == 0) {
        m.left = 0;
        m.top = 0;
        m.bottom = (int)(d9[3] | d9[4] << 8 | (uint32_t)d9[5] << 16 | (uint32_t)d9[6] << 24);
        m.right = (int)(d9[7] | d9[8] << 8 | (uint32_t)d9[9] << 16 | (uint32_t)d9[10] << 24);
    } else {
        printf("  d9 did not answer in the expected short form --"
               " keeping default metrics\n");
        hex("  d9 was", d9, 16);
    }
    printf("  metrics x %d..%d y %d..%d\n", m.left, m.right, m.top, m.bottom);
    if(ioctl(fd, HXT_IOC_METRICS, &m) < 0)
        perror("METRICS");
    printf("== READY -- touch the glass; reports go to the kernel\n");
    if(ioctl(fd, HXT_IOC_READY) < 0)
        perror("READY");
    if(hold < 0)
        for(;;)
            sleep(60);
    sleep(hold);
    return 0;
}

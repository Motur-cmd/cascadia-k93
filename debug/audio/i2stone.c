/* i2stone -- k93 audio bring-up, userspace, no DMA: set up I2S0 the way iOS
 * runs it during speaker playback (debug/audio/ios-audio-mmio-playing.txt)
 * and feed its TX FIFO from the CPU with a sine, paced to 44.1 kHz.
 *
 *   i2stone [SECONDS] [HZ] [AMPLITUDE 0..32767] [setup-only]
 *
 * The codec is set up separately (i2cset, audtest.sh).  What this touches:
 *   PMGR PS 0x3f1010a0  I2S0's power state (clock-gates 0x73 -> index 0x28)
 *   PMGR NCO0 0x3f100110 1.4112 MHz = 32 fs at 44.1 kHz, iOS's exact words
 *   AE2 ACS 0x341a0010  lane 0 (I2S0) ungated; MCS 0x341e0010 lane 0 = 0
 *   i2s-switch 0x3fa01000 +0x00 = 0x44, +0x30 = 1 (iOS)
 *   I2S0 0x34190000      CLKCON 0x181, TXCON 0x03000081, TXCOM 0x01feca06
 *   GPIO 39 (spkr_mute, active low) driven HIGH = unmuted
 * TX data goes to I2S0 +0x10 (CDMA channel 0x1f's DAR on iOS).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>

static int mfd;

static volatile uint32_t *map(unsigned long pa)
{
    void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, pa & ~0xfffUL);
    if (p == MAP_FAILED) { perror("mmap"); exit(1); }
    return (volatile uint32_t *)((char *)p + (pa & 0xfff));
}

static int wait_clear(volatile uint32_t *r, uint32_t bit)
{
    int i;
    for (i = 0; i < 100000; i++)
        if (!(*r & bit))
            return 0;
    return -1;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 3, hz = argc > 2 ? atof(argv[2]) : 440;
    int amp = argc > 3 ? atoi(argv[3]) : 8000, setup_only = argc > 4;
    volatile uint32_t *ps, *nco, *acs, *mcs, *sw, *i2s, *gpio;
    double t0;
    long n, total;
    uint32_t v;

    mfd = open("/dev/mem", O_RDWR | O_SYNC);
    if (mfd < 0) { perror("/dev/mem"); return 1; }
    ps = map(0x3f1010a0);
    nco = map(0x3f100110);
    acs = map(0x341a0000);
    mcs = map(0x341e0000);
    sw = map(0x3fa01000);
    i2s = map(0x34190000);
    gpio = map(0x3fa00000);

    /* power state on, as clk-s5l8940x-pmgr does: ask for 0xf, wait for it */
    v = *ps;
    *ps = (v & ~0x10fu) | 0xfu;
    for (n = 0; n < 100000 && ((*ps >> 4) & 0xf) != 0xf; n++)
        ;
    printf("PS I2S0 %08x -> %08x\n", v, *ps);

    /* NCO0 to 1411200 Hz, s5l_nco_set's sequence */
    nco[0] = 0x90000000;
    if (wait_clear(nco, 1u << 30)) printf("NCO0: busy(30) stuck\n");
    nco[1] = 2 * 1411200;
    wait_clear(nco, 1u << 9);
    nco[2] = (uint32_t)(2 * 1411200 - 342000000);
    wait_clear(nco, 1u << 9);
    nco[0] = 0x90000400;
    wait_clear(nco, 1u << 9);
    nco[0] = 0x90000c00;
    wait_clear(nco, 1u << 9);
    printf("NCO0 %08x %08x %08x (iOS 90000c00 002b1100 ebc88f80)\n", nco[0], nco[1], nco[2]);

    acs[4] = 0;                 /* AE2 lane 0 = I2S0: register clock on */
    mcs[4] = 0;
    printf("AE2 ACS lane0 %08x, MCS lane0 %08x\n", acs[4], mcs[4]);

    i2s[0x3c / 4] = 1;          /* status (W1C), as s5l_mclk_enable */
    i2s[0x04 / 4] = 0x03000081; /* TXCON */
    i2s[0x08 / 4] = 0x01feca06; /* TXCOM, iOS */
    i2s[0x00 / 4] = 0x181;      /* CLKCON, iOS */
    sw[0x00 / 4] = 0x44;
    sw[0x30 / 4] = 1;
    printf("I2S0 CLKCON %08x TXCON %08x TXCOM %08x STATUS %08x; switch %08x %08x\n",
           i2s[0], i2s[1], i2s[2], i2s[0x3c / 4], sw[0], sw[0x30 / 4]);

    gpio[39] = (gpio[39] & ~0xfu) | 0x3;   /* output, HIGH: speaker unmuted */
    printf("GPIO39 spkr_mute %08x (HIGH = unmuted)\n", gpio[39]);
    if (setup_only)
        return 0;

    total = (long)(secs * 44100);
    t0 = now();
    for (n = 0; n < total; n++) {
        int16_t s = (int16_t)(amp * sin(2 * M_PI * hz * n / 44100.0));
        while (now() < t0 + n / 44100.0)
            ;
        i2s[0x10 / 4] = ((uint32_t)(uint16_t)s << 16) | (uint16_t)s;
        if (n == 1000 || n == total - 1)
            printf("  sample %ld: STATUS %08x\n", n, i2s[0x3c / 4]);
    }
    printf("fed %ld frames in %.2f s\n", total, now() - t0);
    return 0;
}

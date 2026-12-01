/* nandwr -- the k93's NAND write path, from the k93's iBEC (erase 6A ROW D7,
 * program 8A ROW <data> 17, 79 + status poll; K93-PORT-NOTES.md "Step 4,
 * part 1"), on top of Cascadia's ppn.c.  Built with -DPPN_K93 -DPPN_WRITE;
 * nandctl stays read-only.  Only CE0, blocks 16-2047 of each CAU (blocks
 * 0-15 hold boot, Effaceable, NVRAM and firmware): ppn_write_ok() refuses
 * the rest.  Every command needs --yes as its last argument.
 *
 *   nandwr erase   BUS CE CAU BLK --yes
 *   nandwr program BUS CE CAU BLK PAGE FILE --yes    FILE: PPN_PAGE_RAW bytes
 *   nandwr test    BUS CE CAU BLK --yes
 *   nandwr fullblock BUS CE CAU BLK --yes   every MLC page in order, read back
 *       save the block (BLK.before, BLK.before.st), erase it and check every
 *       page reads erased (0x49), program page 0 with a pattern and read it
 *       back, check page 1 is still erased, erase again and check.
 *
 *   arm-linux-gnueabihf-gcc-13 -static -Os -Wall -DPPN_K93 -DPPN_WRITE \
 *       -D_FILE_OFFSET_BITS=64 -o nandwr nandwr.c ppn.c
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ppn.h"

#ifndef PPN_WRITE
#error "nandwr needs -DPPN_WRITE"
#endif
#ifndef PPN_K93
#error "nandwr is the k93's: build with -DPPN_K93"
#endif

static uint8_t page[PPN_PAGE_RAW] __attribute__((aligned(4)));
static uint8_t back[PPN_PAGE_RAW] __attribute__((aligned(4)));

static int read_pg(int bus, int ce, uint32_t cau, uint32_t blk, uint32_t pg, uint8_t *buf, uint8_t *st)
{
    return ppn_read_page(bus, ce, PPN_ROW(cau, blk, pg), buf, PPN_PAGE_RAW, st);
}

/* every page of the block reads with status `want`; returns how many don't */
static int check_block(int bus, int ce, uint32_t cau, uint32_t blk, uint8_t want, const char *what)
{
    int bad = 0;
    for (uint32_t pg = 0; pg < PPN_PAGES; pg++) {
        uint8_t st = 0;
        read_pg(bus, ce, cau, blk, pg, back, &st);
        if (st != want) {
            if (bad < 8)
                fprintf(stderr, "  %s: page %u status 0x%02x, want 0x%02x\n", what, pg, st, want);
            bad++;
        }
    }
    printf("%s: %d of %d pages not 0x%02x\n", what, bad, PPN_PAGES, want);
    return bad;
}

static int do_erase(int bus, int ce, uint32_t cau, uint32_t blk)
{
    uint8_t st = 0;
    int r = ppn_erase_block(bus, ce, cau, blk, &st);
    printf("erase FMI%d CE%d CAU%u block %u: status 0x%02x, %s\n", bus, ce, cau, blk, st,
           r ? "FAILED" : "ok");
    return r;
}

static int do_program(int bus, int ce, uint32_t cau, uint32_t blk, uint32_t pg, const uint8_t *buf)
{
    uint8_t st = 0;
    int r = ppn_program_page(bus, ce, cau, blk, pg, buf, PPN_PAGE_RAW, &st);
    printf("program FMI%d CE%d CAU%u block %u page %u: status 0x%02x, %s\n", bus, ce, cau, blk,
           pg, st, r ? "FAILED" : "ok");
    return r;
}

static int save_block(int bus, int ce, uint32_t cau, uint32_t blk)
{
    char name[64], stname[80];
    uint8_t sts[PPN_PAGES];
    snprintf(name, sizeof(name), "fmi%d-cau%u-blk%u.before", bus, cau, blk);
    snprintf(stname, sizeof(stname), "%s.st", name);
    int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        perror(name);
        return -1;
    }
    for (uint32_t pg = 0; pg < PPN_PAGES; pg++) {
        read_pg(bus, ce, cau, blk, pg, back, &sts[pg]);
        if (write(fd, back, PPN_PAGE_RAW) != PPN_PAGE_RAW) {
            perror("write");
            close(fd);
            return -1;
        }
    }
    close(fd);
    fd = open(stname, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, sts, sizeof(sts)) != sizeof(sts)) {
        perror(stname);
        return -1;
    }
    close(fd);
    int ok = 0, er = 0, ret = 0;
    for (int i = 0; i < PPN_PAGES; i++)
        ok += sts[i] == 0x40, er += sts[i] == 0x49, ret += sts[i] == 0x45;
    printf("saved %s: %d data, %d erased, %d retired pages\n", name, ok, er, ret);
    return ret ? -1 : 0;   /* a retired block is not one to test on */
}

static int do_test(int bus, int ce, uint32_t cau, uint32_t blk)
{
    if (save_block(bus, ce, cau, blk)) {
        fprintf(stderr, "block is retired or unreadable: pick another\n");
        return 1;
    }
    if (do_erase(bus, ce, cau, blk) || check_block(bus, ce, cau, blk, 0x49, "after erase"))
        return 1;
    /* the pattern: each 32-bit word its own byte offset, xor a tag, so a
     * shifted or truncated transfer cannot compare equal */
    for (uint32_t i = 0; i < PPN_PAGE_RAW; i += 4) {
        uint32_t v = i ^ 0x6b393300u ^ (blk << 16);
        memcpy(page + i, &v, 4);
    }
    if (do_program(bus, ce, cau, blk, 0, page))
        return 1;
    uint8_t st = 0;
    int r = read_pg(bus, ce, cau, blk, 0, back, &st);
    uint32_t diff = 0, first = PPN_PAGE_RAW;
    for (uint32_t i = 0; i < PPN_PAGE_RAW; i++)
        if (page[i] != back[i]) {
            diff++;
            if (first == PPN_PAGE_RAW)
                first = i;
        }
    printf("read back page 0: status 0x%02x, %s, %u of %d bytes differ", st, r ? "read failed" : "read ok",
           diff, PPN_PAGE_RAW);
    if (diff)
        printf(" (first at %u: wrote %02x, read %02x)", first, page[first], back[first]);
    printf("\n");
    read_pg(bus, ce, cau, blk, 1, back, &st);
    printf("page 1 after programming page 0: status 0x%02x (want 0x49, erased)\n", st);
    int verdict = !r && st == 0x49 && diff == 0;
    if (do_erase(bus, ce, cau, blk) || check_block(bus, ce, cau, blk, 0x49, "after the second erase"))
        verdict = 0;
    printf("\nTEST %s\n", verdict ? "PASSED: erase, program and read-back all work" : "FAILED");
    return verdict ? 0 : 1;
}

#include <time.h>
static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000ull + ts.tv_nsec / 1000;
}

/* a page's pattern: each word its own offset, xor the page and block, so no
 * page can match another one or a shifted copy of itself */
static void pattern(uint8_t *buf, uint32_t blk, uint32_t pg)
{
    for (uint32_t i = 0; i < PPN_PAGE_RAW; i += 4) {
        uint32_t v = i ^ (pg << 16) ^ (blk << 24) ^ 0x6b39u;
        memcpy(buf + i, &v, 4);
    }
}

/* MLC: program every page of the block in order (as MLC requires: paired
 * pages share cells), read them all back, erase again. */
static int do_fullblock(int bus, int ce, uint32_t cau, uint32_t blk)
{
    if (save_block(bus, ce, cau, blk)) {
        fprintf(stderr, "block is retired or unreadable: pick another\n");
        return 1;
    }
    if (do_erase(bus, ce, cau, blk) || check_block(bus, ce, cau, blk, 0x49, "after erase"))
        return 1;

    int prog_fail = 0;
    uint8_t st_min = 0xff, st_max = 0;
    uint64_t t0 = now_us();
    for (uint32_t pg = 0; pg < PPN_PAGES; pg++) {
        uint8_t st = 0;
        pattern(page, blk, pg);
        if (ppn_program_page(bus, ce, cau, blk, pg, page, PPN_PAGE_RAW, &st)) {
            if (prog_fail < 8)
                fprintf(stderr, "  program page %u FAILED, status 0x%02x\n", pg, st);
            prog_fail++;
        }
        st_min = st < st_min ? st : st_min;
        st_max = st > st_max ? st : st_max;
    }
    uint64_t tw = now_us() - t0;
    printf("programmed %d pages in %.2f s: %.2f MB/s, %d failed, status 0x%02x..0x%02x\n",
           PPN_PAGES, tw / 1e6, PPN_PAGES * (double)PPN_PAGE_RAW / tw, prog_fail, st_min, st_max);

    int bad_pages = 0, bad_status = 0;
    uint64_t bad_bytes = 0;
    t0 = now_us();
    for (uint32_t pg = 0; pg < PPN_PAGES; pg++) {
        uint8_t st = 0;
        read_pg(bus, ce, cau, blk, pg, back, &st);
        pattern(page, blk, pg);
        uint32_t diff = 0;
        for (uint32_t i = 0; i < PPN_PAGE_RAW; i++)
            diff += page[i] != back[i];
        if (st != 0x40 && st != 0x42)
            bad_status++;
        if (diff) {
            if (bad_pages < 8)
                fprintf(stderr, "  page %u: status 0x%02x, %u bytes differ\n", pg, st, diff);
            bad_pages++;
            bad_bytes += diff;
        }
    }
    uint64_t tr = now_us() - t0;
    printf("read back %d pages in %.2f s: %.2f MB/s (incl. compare); %d pages differ (%llu bytes), "
           "%d pages with status other than 0x40/0x42\n", PPN_PAGES, tr / 1e6,
           PPN_PAGES * (double)PPN_PAGE_RAW / tr, bad_pages, (unsigned long long)bad_bytes, bad_status);

    int verdict = !prog_fail && !bad_pages && !bad_status;
    if (do_erase(bus, ce, cau, blk) || check_block(bus, ce, cau, blk, 0x49, "after the second erase"))
        verdict = 0;
    printf("\nFULL-BLOCK TEST %s\n", verdict ? "PASSED: all 256 MLC pages programmed in order and read back intact"
                                             : "FAILED");
    return verdict ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[argc - 1], "--yes")) {
        fprintf(stderr, "usage (each WRITES the NAND, so each needs --yes last):\n"
                "  nandwr erase   BUS CE CAU BLK --yes\n"
                "  nandwr program BUS CE CAU BLK PAGE FILE --yes\n"
                "  nandwr test    BUS CE CAU BLK --yes\n"
                "  nandwr fullblock BUS CE CAU BLK --yes\n");
        return 2;
    }
    ppn_open();
    if (argc == 7 && !strcmp(argv[1], "erase")) {
        int bus = atoi(argv[2]) & 1, ce = atoi(argv[3]);
        uint32_t cau = strtoul(argv[4], NULL, 0), blk = strtoul(argv[5], NULL, 0);
        if (!ppn_write_ok(ce, cau, blk) || !ppn_claim(bus))
            return 1;
        return do_erase(bus, ce, cau, blk) ? 1 : 0;
    }
    if (argc == 9 && !strcmp(argv[1], "program")) {
        int bus = atoi(argv[2]) & 1, ce = atoi(argv[3]);
        uint32_t cau = strtoul(argv[4], NULL, 0), blk = strtoul(argv[5], NULL, 0);
        uint32_t pg = strtoul(argv[6], NULL, 0);
        if (!ppn_write_ok(ce, cau, blk) || !ppn_claim(bus))
            return 1;
        int fd = open(argv[7], O_RDONLY);
        if (fd < 0 || read(fd, page, PPN_PAGE_RAW) != PPN_PAGE_RAW) {
            fprintf(stderr, "%s: need exactly %d bytes\n", argv[7], PPN_PAGE_RAW);
            return 1;
        }
        close(fd);
        return do_program(bus, ce, cau, blk, pg, page) ? 1 : 0;
    }
    if (argc == 7 && !strcmp(argv[1], "test")) {
        int bus = atoi(argv[2]) & 1, ce = atoi(argv[3]);
        uint32_t cau = strtoul(argv[4], NULL, 0), blk = strtoul(argv[5], NULL, 0);
        if (!ppn_write_ok(ce, cau, blk) || !ppn_claim(bus))
            return 1;
        return do_test(bus, ce, cau, blk);
    }
    if (argc == 7 && !strcmp(argv[1], "fullblock")) {
        int bus = atoi(argv[2]) & 1, ce = atoi(argv[3]);
        uint32_t cau = strtoul(argv[4], NULL, 0), blk = strtoul(argv[5], NULL, 0);
        if (!ppn_write_ok(ce, cau, blk) || !ppn_claim(bus))
            return 1;
        return do_fullblock(bus, ce, cau, blk);
    }
    fprintf(stderr, "unknown command or wrong arguments\n");
    return 2;
}

/* peek -- read/write 32-bit MMIO through /dev/mem.
 *
 * dd cannot do this: the kernel's /dev/mem read() path returns -EFAULT for
 * non-RAM physical addresses on this board, so the register has to be mmapped
 * (which is what z2-boot already does internally).
 *
 *   peek r <addr> [count]
 *   peek w <addr> <val>
 *   peek s <addr> <mask>      set bits
 *   peek c <addr> <mask>      clear bits
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096UL

static volatile uint32_t *map_reg(int fd, unsigned long addr, void **base)
{
    unsigned long page = addr & ~(PAGE - 1);
    void *p = mmap(NULL, PAGE * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, page);
    if (p == MAP_FAILED)
        return NULL;
    *base = p;
    return (volatile uint32_t *)((char *)p + (addr - page));
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s r <addr> [count] | w <addr> <val> | "
                        "s <addr> <mask> | c <addr> <mask>\n", argv[0]);
        return 2;
    }

    char op = argv[1][0];
    unsigned long addr = strtoul(argv[2], NULL, 0);
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) {
        perror("/dev/mem");
        return 1;
    }

    if (op == 'r') {
        int n = argc > 3 ? atoi(argv[3]) : 1;
        for (int i = 0; i < n; i++) {
            void *base;
            volatile uint32_t *r = map_reg(fd, addr + i * 4, &base);
            if (!r) {
                perror("mmap");
                return 1;
            }
            printf("%08lx: %08x\n", addr + i * 4, *r);
            munmap(base, PAGE * 2);
        }
        return 0;
    }

    uint32_t arg = (uint32_t)strtoul(argv[3] ? argv[3] : "0", NULL, 0);
    void *base;
    volatile uint32_t *r = map_reg(fd, addr, &base);
    if (!r) {
        perror("mmap");
        return 1;
    }
    uint32_t old = *r, val = old;
    if (op == 'w') val = arg;
    else if (op == 's') val = old | arg;
    else if (op == 'c') val = old & ~arg;
    *r = val;
    printf("%08lx was %08x, now %08x\n", addr, old, *r);
    munmap(base, PAGE * 2);
    return 0;
}

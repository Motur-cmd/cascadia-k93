// SPDX-License-Identifier: GPL-2.0
/*
 * k93-ppn-mtd -- the iPad 2 (k93, S5L8940X)'s NAND as an MTD device, for UBI.
 *
 * Two PPN packages (managed NAND: the package corrects its own pages), one on
 * CE0 of each H2FMI bus, each 4 CAUs x 2048 blocks x 256 MLC pages of 8192 +
 * 32 bytes.  Command sequences: Cascadia's tools/nand/ppn.c (read, status,
 * data out) and the k93's iBEC (erase 6A ROW D7, program 8A ROW <data> 17,
 * 79 + status poll) -- cascadia-k93 K93-PORT-NOTES.md, "Step 4".  PIO and
 * polling only, for now.
 *
 * The MTD device is iOS's old FTL area (the flash partition table's fsys):
 * blocks 16-2047 of every CAU on both buses, 16256 erase blocks of 2 MiB.
 * Blocks 0-15 (boot, Effaceable, NVRAM, firmware -- this iPad's own data)
 * are not mapped at all.  No OOB is exposed; the 32 spare bytes are written
 * as 0xff.
 *
 * Bring-up module: the controller addresses are the k93's, fixed, and probe
 * refuses unless both packages identify exactly as the k93's.  Do not run
 * the userspace nandctl / nandwr while this is loaded.
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mtd/mtd.h>
#include <linux/mutex.h>
#include <linux/slab.h>

#define BUSES		2
#define CAUS		4
#define BLOCKS		2048
#define PAGES		256
#define PAGE_DATA	8192
#define PAGE_RAW	8224		/* + 32 spare */
#define FIRST_BLOCK	16		/* 0-15: boot, Effaceable, NVRAM, firmware */
#define USE_BLOCKS	(BLOCKS - FIRST_BLOCK)
#define ERASEBLOCKS	(BUSES * CAUS * USE_BLOCKS)

#define FMI_PA(bus)	(0x31200000u + (bus) * 0x100000u)
#define FMC_OFF		0x40000u
#define PMGR_GATES_PA	0x3f101000u

#define FMI_CONFIG	0x00
#define FMI_CONTROL	0x04
#define FMI_STATUS	0x0c
#define FMI_INTEN	0x10
#define FMI_DATA	0x14
#define FMI_DMA_STATUS	0x1c
#define FMI_PIO_CONFIG	0x34

#define FMC_ON		0x00
#define FMC_IF_CTRL	0x08
#define FMC_CE_CTRL	0x0c
#define FMC_RW_CTRL	0x10
#define FMC_CMD		0x14
#define FMC_ADDR0	0x18
#define FMC_ADDRNUM	0x20
#define FMC_DATANUM	0x24
#define FMC_INTMASK	0x40
#define FMC_STATUS	0x44
#define FMC_NAND_STATUS	0x48
#define FMC_STATUS_MASK	0x4c

#define ROW(cau, blk, pg)	((u32)(pg) | (u32)(blk) << 8 | (u32)(cau) << 19)

/* PPN status bytes */
#define ST_OK		0x40
#define ST_REFRESH	0x42	/* good, but due for a refresh */
#define ST_RETIRED	0x45	/* every page of a retired block */
#define ST_ERASED	0x49
#define ST_FAIL		0x10	/* program / erase failed (iBEC) */

struct ppn {
	struct mtd_info mtd;
	void __iomem *fmi[BUSES], *fmc[BUSES], *pmgr;
	u32 on[BUSES], if_ctrl[BUSES];	/* as iBEC left them */
	struct mutex lock;
	u32 *buf;			/* one raw page, word aligned */
	unsigned long *bad;		/* known bad erase blocks */
	unsigned long *checked;		/* erase blocks whose status we know */
};

static struct ppn *g_ppn;

static inline u32 rd(void __iomem *b, u32 o) { return readl_relaxed(b + o); }
static inline void wr(void __iomem *b, u32 o, u32 v) { writel_relaxed(v, b + o); }

/* poll (reg & mask) == want, then write want back (W1C) */
static int wait_done(void __iomem *b, u32 off, u32 mask, u32 want, u32 us)
{
	ktime_t end = ktime_add_us(ktime_get(), us);

	while ((rd(b, off) & mask) != want) {
		if (ktime_after(ktime_get(), end))
			return -ETIMEDOUT;
		cpu_relax();
	}
	wr(b, off & ~3u, want);
	return 0;
}

static void clear_irqs(struct ppn *p, int bus)
{
	wr(p->fmc[bus], FMC_INTMASK, 0);
	wr(p->fmi[bus], FMI_INTEN, 0);
	wr(p->fmc[bus], FMC_STATUS, 0x31ffff);
	wr(p->fmi[bus], FMI_STATUS, 0xf);
}

static void device_reset(struct ppn *p, int bus)
{
	wr(p->fmi[bus], FMI_CONTROL, 6);
	wr(p->fmc[bus], FMC_ON, p->on[bus]);
	wr(p->fmc[bus], FMC_IF_CTRL, p->if_ctrl[bus]);
}

static int cmd1(struct ppn *p, int bus, u8 op)
{
	wr(p->fmc[bus], FMC_CMD, op);
	wr(p->fmc[bus], FMC_RW_CTRL, 1);
	return wait_done(p->fmc[bus], FMC_STATUS, 1, 1, 100000);
}

static int cmd_addr_cmd(struct ppn *p, int bus, u8 op, u8 op2, u32 addr, int naddr)
{
	wr(p->fmc[bus], FMC_CMD, op | op2 << 8);
	wr(p->fmc[bus], FMC_ADDR0, addr);
	wr(p->fmc[bus], FMC_ADDRNUM, (naddr + 7) & 7);
	wr(p->fmc[bus], FMC_RW_CTRL, 0xb);
	return wait_done(p->fmc[bus], FMC_STATUS, 0xb, 0xb, 100000);
}

/* the FMC polls the status byte until bit 6 (ready); iBEC 0x9ff0806c */
static int status_poll(struct ppn *p, int bus, u8 *st, u32 us)
{
	ktime_t end = ktime_add_us(ktime_get(), us);

	clear_irqs(p, bus);
	wr(p->fmi[bus], FMI_INTEN, 0x100);
	wr(p->fmc[bus], FMC_IF_CTRL, rd(p->fmc[bus], FMC_IF_CTRL) & ~0x100000u);
	wr(p->fmc[bus], FMC_STATUS_MASK, 0x4040);
	wr(p->fmc[bus], FMC_DATANUM, 0);
	wr(p->fmc[bus], FMC_INTMASK, 0x20);
	wr(p->fmc[bus], FMC_RW_CTRL, 0x50);
	while (!(rd(p->fmc[bus], FMC_STATUS) & 0x20)) {
		if (ktime_after(ktime_get(), end)) {
			wr(p->fmc[bus], FMC_RW_CTRL, 0);
			clear_irqs(p, bus);
			return -ETIMEDOUT;
		}
		cpu_relax();
	}
	*st = rd(p->fmc[bus], FMC_NAND_STATUS);
	wr(p->fmc[bus], FMC_RW_CTRL, 0);
	clear_irqs(p, bus);
	return 0;
}

/* 77 7D: the operation status */
static int op_status(struct ppn *p, int bus, u8 *st)
{
	wr(p->fmc[bus], FMC_CMD, 0x77 | 0x7d << 8);
	wr(p->fmc[bus], FMC_RW_CTRL, 3);
	if (wait_done(p->fmc[bus], FMC_STATUS, 3, 3, 100000))
		return -ETIMEDOUT;
	return status_poll(p, bus, st, 2000000);
}

static int fifo_ready(struct ppn *p, int bus)
{
	ktime_t end = ktime_add_us(ktime_get(), 100000);

	while (!(rd(p->fmi[bus], FMI_DMA_STATUS) & 0x18)) {
		if (ktime_after(ktime_get(), end))
			return -ETIMEDOUT;
		cpu_relax();
	}
	return 0;
}

/* 0A ROW 37, status, 7A + PIO out, 77 */
static int read_page(struct ppn *p, int bus, u32 row, u32 len, u8 *st)
{
	int r = -EIO;
	u32 off;

	*st = 0;
	wr(p->fmc[bus], FMC_CE_CTRL, 1);
	clear_irqs(p, bus);
	if (cmd_addr_cmd(p, bus, 0x0a, 0x37, row, 3) || op_status(p, bus, st))
		goto out;
	if (cmd1(p, bus, 0x7a))
		goto out;
	for (off = 0; off < len; ) {
		u32 n = min(len - off, 0x400u), i;

		wr(p->fmi[bus], FMI_CONFIG, 5);
		wr(p->fmi[bus], FMI_PIO_CONFIG, (n << 8 & 0x7fc00) | 1);
		wr(p->fmi[bus], FMI_CONTROL, 3);
		if (fifo_ready(p, bus))
			goto out;
		for (i = 0; i < n / 4; i++)
			p->buf[off / 4 + i] = rd(p->fmi[bus], FMI_DATA);
		off += n;
	}
	r = 0;
out:
	cmd1(p, bus, 0x77);
	wr(p->fmc[bus], FMC_CE_CTRL, 0);
	device_reset(p, bus);
	return r;
}

/* 8A ROW, PIO in, 17, 79 + poll */
static int program_page(struct ppn *p, int bus, u32 row, u8 *st)
{
	int r = -EIO;
	u32 off;

	*st = 0;
	wr(p->fmc[bus], FMC_CE_CTRL, 1);
	wr(p->fmi[bus], FMI_CONTROL, 6);
	clear_irqs(p, bus);
	wr(p->fmc[bus], FMC_CMD, 0x8a);
	wr(p->fmc[bus], FMC_ADDR0, row);
	wr(p->fmc[bus], FMC_ADDRNUM, 2);
	wr(p->fmc[bus], FMC_RW_CTRL, 9);
	if (wait_done(p->fmc[bus], FMC_STATUS, 9, 9, 100000))
		goto out;
	for (off = 0; off < PAGE_RAW; ) {
		u32 n = min(PAGE_RAW - off, 0x400u), i;

		wr(p->fmi[bus], FMI_CONFIG, 5);
		wr(p->fmi[bus], FMI_PIO_CONFIG, (n << 8 & 0x7fc00) | 1);
		wr(p->fmi[bus], FMI_CONTROL, 5);
		if (fifo_ready(p, bus))
			goto out;
		for (i = 0; i < n / 4; i++)
			wr(p->fmi[bus], FMI_DATA, p->buf[off / 4 + i]);
		if (wait_done(p->fmi[bus], FMI_STATUS, 2, 2, 100000))
			goto out;
		off += n;
	}
	if (cmd1(p, bus, 0x17) || cmd1(p, bus, 0x79) || status_poll(p, bus, st, 2000000))
		goto out;
	r = (*st & ST_FAIL) ? -EIO : 0;
out:
	wr(p->fmi[bus], FMI_CONTROL, 6);
	wr(p->fmc[bus], FMC_CE_CTRL, 0);
	device_reset(p, bus);
	return r;
}

/* 6A ROW D7, 79 + poll, 77 7D + poll, 77 */
static int erase_block(struct ppn *p, int bus, u32 row, u8 *st)
{
	u8 st79 = 0;
	int r = -EIO;

	*st = 0;
	wr(p->fmc[bus], FMC_CE_CTRL, 1);
	clear_irqs(p, bus);
	if (!cmd_addr_cmd(p, bus, 0x6a, 0xd7, row, 3) && !cmd1(p, bus, 0x79) &&
	    !status_poll(p, bus, &st79, 2000000) && !op_status(p, bus, st))
		r = (*st & ST_FAIL) ? -EIO : 0;
	cmd1(p, bus, 0x77);
	wr(p->fmi[bus], FMI_CONTROL, 6);
	wr(p->fmc[bus], FMC_CE_CTRL, 0);
	device_reset(p, bus);
	return r;
}

/* MTD erase block -> bus, CAU, NAND block (never below FIRST_BLOCK) */
static void eb_map(u32 eb, int *bus, u32 *cau, u32 *blk)
{
	*blk = FIRST_BLOCK + eb % USE_BLOCKS;
	*cau = (eb / USE_BLOCKS) % CAUS;
	*bus = eb / (USE_BLOCKS * CAUS);
}

static u32 page_row(loff_t ofs, int *bus)
{
	u32 eb = div_u64(ofs, PAGES * PAGE_DATA), cau, blk;
	u32 pg = (u32)div_u64(ofs, PAGE_DATA) % PAGES;

	eb_map(eb, bus, &cau, &blk);
	return ROW(cau, blk, pg);
}

static int ppn_mtd_read(struct mtd_info *mtd, loff_t from, size_t len, size_t *retlen, u_char *out)
{
	struct ppn *p = mtd->priv;
	int ret = 0, refresh = 0;

	*retlen = 0;
	mutex_lock(&p->lock);
	while (len) {
		u32 inpage = (u32)from & (PAGE_DATA - 1), n = min_t(size_t, len, PAGE_DATA - inpage);
		int bus;
		u32 row = page_row(from, &bus);
		u8 st;

		if (read_page(p, bus, row, PAGE_DATA, &st)) {
			ret = -EIO;
			break;
		}
		if (st == ST_ERASED) {
			memset(out, 0xff, n);	/* erased: whatever the bus said */
		} else if (st == ST_OK || st == ST_REFRESH) {
			memcpy(out, (u8 *)p->buf + inpage, n);
			refresh |= st == ST_REFRESH;
		} else {
			dev_err_ratelimited(&mtd->dev, "read 0x%llx (bus %d row 0x%06x): status 0x%02x\n",
					    from, bus, row, st);
			ret = -EBADMSG;
			break;
		}
		out += n;
		from += n;
		len -= n;
		*retlen += n;
		cond_resched();
	}
	mutex_unlock(&p->lock);
	if (!ret && refresh) {
		mtd->ecc_stats.corrected++;
		ret = -EUCLEAN;		/* data good; UBI will scrub the block */
	}
	if (ret == -EBADMSG)
		mtd->ecc_stats.failed++;
	return ret;
}

static int ppn_mtd_write(struct mtd_info *mtd, loff_t to, size_t len, size_t *retlen, const u_char *in)
{
	struct ppn *p = mtd->priv;
	int ret = 0;

	*retlen = 0;
	if (((u32)to & (PAGE_DATA - 1)) || (len % PAGE_DATA))
		return -EINVAL;
	mutex_lock(&p->lock);
	while (len) {
		int bus;
		u32 row = page_row(to, &bus);
		u8 st;

		memcpy(p->buf, in, PAGE_DATA);
		memset((u8 *)p->buf + PAGE_DATA, 0xff, PAGE_RAW - PAGE_DATA);
		if (program_page(p, bus, row, &st)) {
			dev_err(&mtd->dev, "program 0x%llx (bus %d row 0x%06x) failed: status 0x%02x\n",
				to, bus, row, st);
			ret = -EIO;
			break;
		}
		in += PAGE_DATA;
		to += PAGE_DATA;
		len -= PAGE_DATA;
		*retlen += PAGE_DATA;
		cond_resched();
	}
	mutex_unlock(&p->lock);
	return ret;
}

static int ppn_mtd_erase(struct mtd_info *mtd, struct erase_info *instr)
{
	struct ppn *p = mtd->priv;
	loff_t ofs = instr->addr, end = instr->addr + instr->len;
	int ret = 0;

	mutex_lock(&p->lock);
	for (; ofs < end; ofs += mtd->erasesize) {
		u32 eb = div_u64(ofs, mtd->erasesize), cau, blk;
		int bus;
		u8 st;

		eb_map(eb, &bus, &cau, &blk);
		if (erase_block(p, bus, ROW(cau, blk, 0), &st)) {
			dev_err(&mtd->dev, "erase eb %u (bus %d CAU %u block %u) failed: status 0x%02x\n",
				eb, bus, cau, blk, st);
			instr->fail_addr = ofs;
			ret = -EIO;
			break;
		}
		cond_resched();
	}
	mutex_unlock(&p->lock);
	return ret;
}

/* bad = the PPN retired it (0x45 on page 0) or we were told so */
static int ppn_mtd_isbad(struct mtd_info *mtd, loff_t ofs)
{
	struct ppn *p = mtd->priv;
	u32 eb = div_u64(ofs, mtd->erasesize), cau, blk;
	int bus, bad;
	u8 st;

	mutex_lock(&p->lock);
	if (!test_bit(eb, p->checked)) {
		eb_map(eb, &bus, &cau, &blk);
		if (!read_page(p, bus, ROW(cau, blk, 0), 4, &st) && st == ST_RETIRED)
			set_bit(eb, p->bad);
		set_bit(eb, p->checked);
	}
	bad = test_bit(eb, p->bad);
	mutex_unlock(&p->lock);
	return bad;
}

static int ppn_mtd_markbad(struct mtd_info *mtd, loff_t ofs)
{
	struct ppn *p = mtd->priv;
	u32 eb = div_u64(ofs, mtd->erasesize);

	/* in memory only for now: the PPN keeps its own table of retired blocks */
	mutex_lock(&p->lock);
	set_bit(eb, p->bad);
	set_bit(eb, p->checked);
	mutex_unlock(&p->lock);
	dev_warn(&mtd->dev, "erase block %u marked bad (until the next boot)\n", eb);
	return 0;
}

/* READ ID must say PPN v1.0.6 and the parameter page must be the k93's */
static int ppn_identify(struct ppn *p, int bus)
{
	u32 id[2] = { 0, 0 }, *w = p->buf;
	u8 st;
	int r;

	wr(p->fmc[bus], FMC_CE_CTRL, 1);
	wr(p->fmc[bus], FMC_CMD, 0x90);
	wr(p->fmc[bus], FMC_ADDR0, 0);
	wr(p->fmc[bus], FMC_ADDRNUM, 0);
	wr(p->fmc[bus], FMC_RW_CTRL, 9);
	r = wait_done(p->fmc[bus], FMC_STATUS, 9, 9, 100000);
	if (!r) {
		wr(p->fmi[bus], FMI_CONFIG, 0);
		wr(p->fmi[bus], FMI_PIO_CONFIG, 0x801);
		wr(p->fmi[bus], FMI_CONTROL, 3);
		r = wait_done(p->fmi[bus], FMI_STATUS, 2, 2, 100000) ?: fifo_ready(p, bus);
	}
	if (!r) {
		id[0] = rd(p->fmi[bus], FMI_DATA);
		id[1] = rd(p->fmi[bus], FMI_DATA);
	}
	device_reset(p, bus);
	wr(p->fmc[bus], FMC_CE_CTRL, 0);
	if (r || id[0] != 0x014e5050 || (id[1] & 0xffff) != 0x0600) {
		pr_err("k93-ppn: bus %d: READ ID %08x %08x, not the k93's PPN v1.0.6\n",
		       bus, r ? 0 : id[0], r ? 0 : id[1]);
		return -ENODEV;
	}

	/* device parameters: 92 00 97, status, 7A, 512 bytes */
	wr(p->fmc[bus], FMC_CE_CTRL, 1);
	clear_irqs(p, bus);
	r = cmd_addr_cmd(p, bus, 0x92, 0x97, 0, 1) ?: op_status(p, bus, &st) ?: cmd1(p, bus, 0x7a);
	if (!r) {
		u32 off;

		for (off = 0; off < 512 && !r; off += 0x200) {
			u32 i;

			wr(p->fmi[bus], FMI_CONFIG, 5);
			wr(p->fmi[bus], FMI_PIO_CONFIG, (0x200u << 8 & 0x7fc00) | 1);
			wr(p->fmi[bus], FMI_CONTROL, 3);
			r = fifo_ready(p, bus);
			for (i = 0; !r && i < 0x200 / 4; i++)
				w[off / 4 + i] = rd(p->fmi[bus], FMI_DATA);
		}
	}
	cmd1(p, bus, 0x77);
	wr(p->fmc[bus], FMC_CE_CTRL, 0);
	device_reset(p, bus);
	if (r || memcmp(w, "PPN Device Info", 15) || w[4] != CAUS || w[6] != BLOCKS ||
	    w[8] != PAGES || w[13] != PAGE_RAW) {
		pr_err("k93-ppn: bus %d: parameters not the k93's (CAUs %u blocks %u pages %u page %u)\n",
		       bus, w[4], w[6], w[8], w[13]);
		return -ENODEV;
	}
	pr_info("k93-ppn: bus %d: PPN v1.0.6, %u CAUs x %u blocks x %u pages of %u bytes\n",
		bus, w[4], w[6], w[8], w[13]);
	return 0;
}

static int __init ppn_init(void)
{
	struct ppn *p;
	int bus, ret = -ENOMEM;

	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	mutex_init(&p->lock);
	p->buf = kmalloc(PAGE_RAW, GFP_KERNEL);
	p->bad = bitmap_zalloc(ERASEBLOCKS, GFP_KERNEL);
	p->checked = bitmap_zalloc(ERASEBLOCKS, GFP_KERNEL);
	if (!p->buf || !p->bad || !p->checked)
		goto free;

	ret = -ENOMEM;
	p->pmgr = ioremap(PMGR_GATES_PA, 0x1000);
	if (!p->pmgr)
		goto free;
	for (bus = 0; bus < BUSES; bus++) {
		p->fmi[bus] = ioremap(FMI_PA(bus), 0x1000);
		p->fmc[bus] = ioremap(FMI_PA(bus) + FMC_OFF, 0x1000);
		if (!p->fmi[bus] || !p->fmc[bus])
			goto unmap;
		if ((rd(p->pmgr, 0xc4 + bus * 8) & 0xf0) != 0xf0 ||
		    (rd(p->pmgr, 0xc8 + bus * 8) & 0xf0) != 0xf0) {
			pr_err("k93-ppn: FMI%d clock gates off; not touching it\n", bus);
			ret = -ENODEV;
			goto unmap;
		}
		p->on[bus] = rd(p->fmc[bus], FMC_ON);
		p->if_ctrl[bus] = rd(p->fmc[bus], FMC_IF_CTRL);
		ret = ppn_identify(p, bus);
		if (ret)
			goto unmap;
	}

	p->mtd.name = "k93-nand";
	/*
	 * MLC, but declared as plain NAND: UBI refuses MTD_MLCNANDFLASH outright
	 * ("MLC NAND is not supported", paired pages).  The user chose MLC for the
	 * space (2026-11-30), accepting the risk that a hard power loss during a
	 * program can also corrupt the page it is paired with, written earlier.
	 * SLC mode (128 pages per block, row bit 23) is the fallback.
	 */
	p->mtd.type = MTD_NANDFLASH;
	p->mtd.flags = MTD_CAP_NANDFLASH;
	p->mtd.size = (u64)ERASEBLOCKS * PAGES * PAGE_DATA;
	p->mtd.erasesize = PAGES * PAGE_DATA;
	p->mtd.writesize = PAGE_DATA;
	p->mtd.writebufsize = PAGE_DATA;
	p->mtd.oobsize = 0;
	p->mtd.owner = THIS_MODULE;
	p->mtd.priv = p;
	p->mtd._read = ppn_mtd_read;
	p->mtd._write = ppn_mtd_write;
	p->mtd._erase = ppn_mtd_erase;
	p->mtd._block_isbad = ppn_mtd_isbad;
	p->mtd._block_markbad = ppn_mtd_markbad;
	ret = mtd_device_register(&p->mtd, NULL, 0);
	if (ret)
		goto unmap;
	g_ppn = p;
	pr_info("k93-ppn: %u erase blocks of %u KiB (blocks %d-%d of every CAU, both buses): %llu MiB\n",
		ERASEBLOCKS, p->mtd.erasesize / 1024, FIRST_BLOCK, BLOCKS - 1, p->mtd.size >> 20);
	return 0;

unmap:
	for (bus = 0; bus < BUSES; bus++) {
		if (p->fmi[bus])
			iounmap(p->fmi[bus]);
		if (p->fmc[bus])
			iounmap(p->fmc[bus]);
	}
	if (p->pmgr)
		iounmap(p->pmgr);
free:
	bitmap_free(p->checked);
	bitmap_free(p->bad);
	kfree(p->buf);
	kfree(p);
	return ret;
}

static void __exit ppn_exit(void)
{
	struct ppn *p = g_ppn;
	int bus;

	mtd_device_unregister(&p->mtd);
	for (bus = 0; bus < BUSES; bus++) {
		iounmap(p->fmi[bus]);
		iounmap(p->fmc[bus]);
	}
	iounmap(p->pmgr);
	bitmap_free(p->checked);
	bitmap_free(p->bad);
	kfree(p->buf);
	kfree(p);
}

module_init(ppn_init);
module_exit(ppn_exit);
MODULE_DESCRIPTION("iPad 2 (k93) PPN NAND as MTD, bring-up (PIO)");
MODULE_LICENSE("GPL");

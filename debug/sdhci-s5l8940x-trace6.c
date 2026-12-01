// SPDX-License-Identifier: GPL-2.0-only
/*
 * TRACE BUILD (#2) of sdhci-s5l8940x: the real driver plus a low-overhead
 * transfer recorder.  No printk on the hot path.  Per data command it keeps
 * a ring of {irq status, present state, block count, buffer words written}
 * and dumps it, with the controller state, when a transfer stalls (no
 * interrupt for STALL_MS) or ends in an error.
 *
 * Runtime knobs (/sys/module/sdhci_s5l8940x/parameters/):
 *   max_blk    0 = leave the host limit, N = cap mmc->max_blk_count at N.
 *              Read by brcmfmac at probe, so set it before loading it.
 *   pio_delay  1 = SDHCI_QUIRK_PIO_NEEDS_DELAY (100 us before each block).
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mmc/host.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>
#include <linux/regulator/consumer.h>
#include <linux/mmc/card.h>
#include <linux/mmc/core.h>
#include <linux/mmc/sdio.h>

#include "sdhci-pltfm.h"

#define REG_OFFSET_IN_BITS(reg)	((reg) << 3 & 0x18)

static struct sdhci_host *the_host;

static int max_blk_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_uint(val, kp);
	unsigned int n = *(unsigned int *)kp->arg;

	if (!ret && the_host) {
		the_host->mmc->max_blk_count = n ? n : 65535;
		pr_info("s5ltr: max_blk_count now %u\n", the_host->mmc->max_blk_count);
	}
	return ret;
}
static const struct kernel_param_ops max_blk_ops = {
	.set = max_blk_set, .get = param_get_uint,
};
static unsigned int max_blk;
module_param_cb(max_blk, &max_blk_ops, &max_blk, 0644);

static int pio_delay_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_bool(val, kp);

	if (!ret && the_host) {
		if (*(bool *)kp->arg)
			the_host->quirks |= SDHCI_QUIRK_PIO_NEEDS_DELAY;
		else
			the_host->quirks &= ~SDHCI_QUIRK_PIO_NEEDS_DELAY;
		pr_info("s5ltr: quirks now %08x\n", the_host->quirks);
	}
	return ret;
}
static const struct kernel_param_ops pio_delay_ops = {
	.set = pio_delay_set, .get = param_get_bool,
};
static bool pio_delay;
module_param_cb(pio_delay, &pio_delay_ops, &pio_delay, 0644);

/* ---- recorder ---- */

#define RING 48
#define STALL_MS 40
#define MAX_DUMPS 6

struct tr_ev {
	u32 t_us;	/* since the command write */
	u32 intmask;
	u32 present;
	u32 blk;
	u32 words;
	u32 rwords;	/* buffer-port reads so far */
};

static DEFINE_SPINLOCK(tr_lock);
static struct tr_ev tr_ring[RING];
static unsigned int tr_n;		/* events this command */
static u32 tr_cmd, tr_arg, tr_blkreg;
static u32 tr_words;			/* buffer-port writes this command */
static u32 tr_rwords, tr_first, tr_first_ps, tr_first_us, tr_last_w;	/* reads */
static unsigned int dump_data;	/* dump the next N data commands in full */
module_param(dump_data, uint, 0644);
static u64 tr_t0;
static bool tr_active;
static unsigned long tr_last;		/* jiffies of the last event */
static unsigned int tr_dumps;
static unsigned long tr_cmds, tr_data_cmds;
static struct delayed_work tr_work;

static void tr_dump(struct sdhci_host *host, const char *why, bool force)
{
	unsigned long flags;
	static struct tr_ev ev[RING];	/* not on the stack: may run in irq context */
	unsigned int n, i;
	u32 cmd, arg, blkreg, words, rwords, first, first_ps, first_us, last_w;

	spin_lock_irqsave(&tr_lock, flags);
	n = min(tr_n, (unsigned int)RING);
	memcpy(ev, tr_ring, sizeof(ev));
	cmd = tr_cmd; arg = tr_arg; blkreg = tr_blkreg; words = tr_words;
	rwords = tr_rwords; first = tr_first; first_ps = tr_first_ps;
	first_us = tr_first_us; last_w = tr_last_w;
	spin_unlock_irqrestore(&tr_lock, flags);

	if (!force) {
		if (tr_dumps >= MAX_DUMPS)
			return;
		tr_dumps++;
	}
	pr_info("s5ltr %s: cmd %08x arg %08x blkreg %08x words %u events %u (cmds %lu data %lu)\n",
		why, cmd, arg, blkreg, words, tr_n, tr_cmds, tr_data_cmds);
	pr_info("s5ltr   reads %u: first %08x at +%uus (present %08x), last %08x\n",
		rwords, first, first_us, first_ps, last_w);
	pr_info("s5ltr   now: present %08x status %08x ier %08x sig %08x blk %08x hctl %08x clk %08x\n",
		readl(host->ioaddr + 0x24), readl(host->ioaddr + 0x30),
		readl(host->ioaddr + 0x34), readl(host->ioaddr + 0x38),
		readl(host->ioaddr + 0x04), readl(host->ioaddr + 0x28),
		readl(host->ioaddr + 0x2c));
	for (i = 0; i < n; i++)
		pr_info("s5ltr   +%6uus int %08x present %08x blk %08x words %u reads %u\n",
			ev[i].t_us, ev[i].intmask, ev[i].present, ev[i].blk,
			ev[i].words, ev[i].rwords);
}

static void tr_workfn(struct work_struct *w)
{
	struct sdhci_host *host = the_host;

	if (!host || !READ_ONCE(tr_active))
		return;
	if (time_after(jiffies, READ_ONCE(tr_last) + msecs_to_jiffies(STALL_MS))) {
		tr_dump(host, "STALL", false);
		WRITE_ONCE(tr_last, jiffies + msecs_to_jiffies(500));
	}
	schedule_delayed_work(&tr_work, msecs_to_jiffies(STALL_MS));
}

static void tr_event(struct sdhci_host *host, u32 intmask)
{
	unsigned long flags;

	spin_lock_irqsave(&tr_lock, flags);
	if (tr_n < RING) {
		struct tr_ev *e = &tr_ring[tr_n];

		e->t_us = div_u64(ktime_get_ns() - tr_t0, 1000);
		e->intmask = intmask;
		e->present = readl(host->ioaddr + 0x24);
		e->blk = readl(host->ioaddr + 0x04);
		e->words = tr_words;
		e->rwords = tr_rwords;
	}
	tr_n++;
	tr_last = jiffies;
	spin_unlock_irqrestore(&tr_lock, flags);
}

static void tr_command(struct sdhci_host *host, u32 word)
{
	unsigned long flags;
	bool data = word & (SDHCI_CMD_DATA << 16);

	spin_lock_irqsave(&tr_lock, flags);
	tr_cmds++;
	tr_active = data;
	if (data) {
		tr_data_cmds++;
		tr_cmd = word;
		tr_arg = readl(host->ioaddr + 0x08);
		tr_blkreg = readl(host->ioaddr + 0x04);
		tr_words = 0;
		tr_rwords = 0;
		tr_first_us = 0;
		tr_n = 0;
		tr_t0 = ktime_get_ns();
		tr_last = jiffies;
	}
	spin_unlock_irqrestore(&tr_lock, flags);
}


/* ---- card liveness monitor: CMD52 read of CCCR 0 every LIVE_MS ---- */
int __mmc_claim_host(struct mmc_host *host, struct mmc_ctx *ctx, atomic_t *abort);
void mmc_release_host(struct mmc_host *host);
#define LIVE_MS 200
#define LIVE_END_MS 90000
static struct delayed_work live_work;
static int live_state = -1;	/* -1 unknown, 0 dead, 1 alive */
static unsigned int live_n, live_fail;
static u32 live_last_resp;

static void live_workfn(struct work_struct *w)
{
	struct sdhci_host *host = the_host;
	struct mmc_host *mmc;
	struct mmc_command cmd = {};
	unsigned int ms = jiffies_to_msecs(jiffies - INITIAL_JIFFIES);
	int err, alive;

	if (!host)
		return;
	mmc = host->mmc;
	if (!mmc->card) {
		schedule_delayed_work(&live_work, msecs_to_jiffies(LIVE_MS));
		return;
	}
	cmd.opcode = SD_IO_RW_DIRECT;
	cmd.arg = 0;			/* read, F0, CCCR 0x00 */
	cmd.flags = MMC_RSP_SPI_R5 | MMC_RSP_R5 | MMC_CMD_AC;
	__mmc_claim_host(mmc, NULL, NULL);
	err = mmc_wait_for_cmd(mmc, &cmd, 0);
	mmc_release_host(mmc);
	alive = !err && !(cmd.resp[0] & (R5_ERROR | R5_FUNCTION_NUMBER | R5_OUT_OF_RANGE));
	live_n++;
	if (!alive)
		live_fail++;
	if (alive != live_state || (live_n % 25) == 0 || cmd.resp[0] != live_last_resp)
		pr_info("s5ltr live t=%u ms: %s (err %d resp %08x) polls %u fails %u\n",
			ms, alive ? "ALIVE" : "DEAD", err, cmd.resp[0], live_n, live_fail);
	live_state = alive;
	live_last_resp = cmd.resp[0];
	if (ms < LIVE_END_MS)
		schedule_delayed_work(&live_work, msecs_to_jiffies(LIVE_MS));
	else
		pr_info("s5ltr live: monitor stopped at %u ms\n", ms);
}

/* ---- the real driver, plus hooks ---- */

struct sdhci_s5l8940x {
	u32 shadow_cmd;
	u32 shadow_blk;
	bool is_cmd_shadowed;
	bool is_blk_shadowed;
};

static inline struct sdhci_s5l8940x *to_priv(struct sdhci_host *host)
{
	return sdhci_pltfm_priv(sdhci_priv(host));
}

static u32 s5l_readl(struct sdhci_host *host, int reg)
{
	u32 v = readl(host->ioaddr + reg);

	if (reg == SDHCI_BUFFER) {
		if (!tr_rwords) {
			tr_first = v;
			tr_first_ps = readl(host->ioaddr + 0x24);
			tr_first_us = div_u64(ktime_get_ns() - tr_t0, 1000);
		}
		tr_rwords++;
		tr_last_w = v;
	}
	return v;
}

static void s5l_writel(struct sdhci_host *host, u32 val, int reg)
{
	if (reg == SDHCI_BUFFER)
		tr_words++;
	else if (reg == SDHCI_TRANSFER_MODE)
		tr_command(host, val);
	writel(val, host->ioaddr + reg);
}

static u16 s5l_readw(struct sdhci_host *host, int reg)
{
	struct sdhci_s5l8940x *priv = to_priv(host);
	u32 val;

	if (reg == SDHCI_TRANSFER_MODE && priv->is_cmd_shadowed)
		val = priv->shadow_cmd;
	else if ((reg == SDHCI_BLOCK_SIZE || reg == SDHCI_BLOCK_COUNT) &&
		 priv->is_blk_shadowed)
		val = priv->shadow_blk;
	else
		val = s5l_readl(host, reg & ~3);

	return (val >> REG_OFFSET_IN_BITS(reg)) & 0xffff;
}

static u8 s5l_readb(struct sdhci_host *host, int reg)
{
	return (s5l_readl(host, reg & ~3) >> REG_OFFSET_IN_BITS(reg)) & 0xff;
}

static void s5l_writew(struct sdhci_host *host, u16 val, int reg)
{
	struct sdhci_s5l8940x *priv = to_priv(host);
	u32 shift = REG_OFFSET_IN_BITS(reg);
	u32 mask = 0xffff << shift;
	u32 oldval, newval;

	if (reg == SDHCI_COMMAND) {
		if (priv->is_blk_shadowed) {
			writel(priv->shadow_blk, host->ioaddr + SDHCI_BLOCK_SIZE);
			priv->is_blk_shadowed = false;
		}
		oldval = priv->is_cmd_shadowed ? priv->shadow_cmd :
			 s5l_readl(host, SDHCI_TRANSFER_MODE);
		priv->is_cmd_shadowed = false;
	} else if ((reg == SDHCI_BLOCK_SIZE || reg == SDHCI_BLOCK_COUNT) &&
		   priv->is_blk_shadowed) {
		oldval = priv->shadow_blk;
	} else {
		oldval = s5l_readl(host, reg & ~3);
	}
	newval = (oldval & ~mask) | ((u32)val << shift);

	if (reg == SDHCI_TRANSFER_MODE) {
		priv->shadow_cmd = newval;
		priv->is_cmd_shadowed = true;
	} else if (reg == SDHCI_BLOCK_SIZE || reg == SDHCI_BLOCK_COUNT) {
		priv->shadow_blk = newval;
		priv->is_blk_shadowed = true;
	} else {
		s5l_writel(host, newval, reg & ~3);
	}
}

static void s5l_writeb(struct sdhci_host *host, u8 val, int reg)
{
	u32 shift = REG_OFFSET_IN_BITS(reg);
	u32 oldval = s5l_readl(host, reg & ~3);
	u32 newval = (oldval & ~(0xffu << shift)) | ((u32)val << shift);

	writel(newval, host->ioaddr + (reg & ~3));
}

static u32 s5l_irq(struct sdhci_host *host, u32 intmask)
{
	if (READ_ONCE(tr_active)) {
		tr_event(host, intmask);
		if (intmask & SDHCI_INT_ERROR_MASK)
			tr_dump(host, "ERROR", false);
		if ((intmask & SDHCI_INT_DATA_END) && !(intmask & SDHCI_INT_ERROR_MASK) &&
		    READ_ONCE(dump_data)) {
			WRITE_ONCE(dump_data, dump_data - 1);
			tr_dump(host, "TRACE", true);
		}
		if (intmask & (SDHCI_INT_DATA_END | SDHCI_INT_ERROR_MASK))
			WRITE_ONCE(tr_active, false);
	} else if (intmask & SDHCI_INT_ERROR_MASK) {
		pr_info("s5ltr error int %08x present %08x (no data cmd)\n",
			intmask, readl(host->ioaddr + 0x24));
	}
	return intmask;
}

static const struct sdhci_ops sdhci_s5l8940x_ops = {
	.read_l = s5l_readl,
	.read_w = s5l_readw,
	.read_b = s5l_readb,
	.write_l = s5l_writel,
	.write_w = s5l_writew,
	.write_b = s5l_writeb,
	.irq = s5l_irq,
	.set_clock = sdhci_set_clock,
	.set_bus_width = sdhci_set_bus_width,
	.reset = sdhci_reset,
	.set_uhs_signaling = sdhci_set_uhs_signaling,
};

static const struct sdhci_pltfm_data sdhci_s5l8940x_pdata = {
	.ops = &sdhci_s5l8940x_ops,
	.quirks = SDHCI_QUIRK_BROKEN_DMA | SDHCI_QUIRK_BROKEN_ADMA,
	.quirks2 = SDHCI_QUIRK2_PRESET_VALUE_BROKEN,
};

static int sdhci_s5l8940x_probe(struct platform_device *pdev)
{
	struct sdhci_pltfm_host *pltfm_host;
	struct sdhci_host *host;
	int ret;

	host = sdhci_pltfm_init(pdev, &sdhci_s5l8940x_pdata,
				sizeof(struct sdhci_s5l8940x));
	if (IS_ERR(host))
		return PTR_ERR(host);
	pltfm_host = sdhci_priv(host);

	pltfm_host->clk = devm_clk_get_enabled(&pdev->dev, NULL);
	if (IS_ERR(pltfm_host->clk)) {
		ret = dev_err_probe(&pdev->dev, PTR_ERR(pltfm_host->clk),
				    "power state (clock) unavailable\n");
		goto err_free;
	}

	/*
	 * The Wi-Fi chip's 32 kHz sleep clock (a PMU switch), held for as long
	 * as the host is bound: the chip's PMU needs it, and Bluetooth (its
	 * other consumer) lets it go whenever hci0 is down.
	 */
	{
		struct regulator *lpo = devm_regulator_get_optional(&pdev->dev, "lpo");

		if (IS_ERR(lpo)) {
			ret = PTR_ERR(lpo);
			if (ret == -EPROBE_DEFER)
				goto err_free;
			dev_warn(&pdev->dev, "no lpo-supply (%d)\n", ret);
		} else {
			ret = regulator_enable(lpo);
			if (ret) {
				dev_err(&pdev->dev, "lpo-supply enable failed: %d\n", ret);
				goto err_free;
			}
			dev_info(&pdev->dev, "lpo-supply (32 kHz sleep clock) on\n");
			msleep(10);
		}
	}

	dev_info(&pdev->dev, "TRACE2 version 0x%04x caps 0x%08x/0x%08x\n",
		 s5l_readl(host, SDHCI_SLOT_INT_STATUS) >> 16,
		 s5l_readl(host, SDHCI_CAPABILITIES),
		 s5l_readl(host, SDHCI_CAPABILITIES_1));

	ret = mmc_of_parse(host->mmc);
	if (ret)
		goto err_free;
	sdhci_get_of_property(pdev);

	ret = sdhci_setup_host(host);
	if (ret)
		goto err_free;
	the_host = host;
	if (max_blk)
		host->mmc->max_blk_count = max_blk;
	if (pio_delay)
		host->quirks |= SDHCI_QUIRK_PIO_NEEDS_DELAY;
	INIT_DELAYED_WORK(&tr_work, tr_workfn);
	INIT_DELAYED_WORK(&live_work, live_workfn);
	schedule_delayed_work(&live_work, msecs_to_jiffies(LIVE_MS));
	schedule_delayed_work(&tr_work, msecs_to_jiffies(STALL_MS));
	dev_info(&pdev->dev, "TRACE2 max_blk_count %u max_req %u segs %u\n",
		 host->mmc->max_blk_count, host->mmc->max_req_size,
		 host->mmc->max_segs);

	ret = __sdhci_add_host(host);
	if (ret) {
		sdhci_cleanup_host(host);
		goto err_free;
	}
	return 0;

err_free:
	the_host = NULL;
	sdhci_pltfm_free(pdev);
	return ret;
}

static const struct of_device_id sdhci_s5l8940x_of_match[] = {
	{ .compatible = "apple,s5l8940x-sdhci" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdhci_s5l8940x_of_match);

static struct platform_driver sdhci_s5l8940x_driver = {
	.driver = {
		.name = "sdhci-s5l8940x",
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
		.of_match_table = sdhci_s5l8940x_of_match,
		.pm = &sdhci_pltfm_pmops,
	},
	.probe = sdhci_s5l8940x_probe,
	.remove_new = sdhci_pltfm_remove,
};
module_platform_driver(sdhci_s5l8940x_driver);

MODULE_DESCRIPTION("SDHCI driver for the Apple S5L8940X SDIO host (trace build)");
MODULE_LICENSE("GPL");

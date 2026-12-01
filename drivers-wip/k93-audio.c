// SPDX-License-Identifier: GPL-2.0-only
/*
 * The iPad 2's (k93, A5 S5L8940X) audio: I2S0 + CDMA, one CS42L63 codec.
 *
 * Unlike the iPad mini 1 (s5l-audio.c: MCA0 + two CS35L19 amps), this board
 * has no MCA and no amps: the codec drives the speaker and headphones and
 * takes the mic, all over I2S0.  Every value below is what iOS 9 runs, read
 * live with hwread during speaker playback and during a Camera video
 * recording (cascadia-k93 debug/audio/, K93-PORT-NOTES.md "Audio"):
 *
 *   PMGR PS 0x3f1010a0  I2S0's power state ("i2s" clock here)
 *   NCO0 (PMGR +0x110)  32 fs (iOS: 1411200 Hz at 44.1 kHz), 342 MHz
 *                       reference; 48 kHz works too, 22.05 kHz played
 *                       silent, so only these two
 *   AE2 ACS/MCS lane 0  I2S0's register-clock gate (0 = on) and clock source
 *   i2s-switch          +0x00 = 0x44, +0x30 = 1
 *   I2S0                CLKCON 0x181, TXCON 0x03000081, RXCON 0x1000;
 *                       TXCOM / RXCOM 0x01feca06 while a direction runs
 *   CDMA channel 0x1f   playback: request 1, DCR 0x000100a6, to I2S0 +0x10
 *   CDMA channel 0x20   capture:  request 0, DCR 0x000000a4, from I2S0 +0x38
 *
 * The two directions share I2S0's clocks, which run while either is open.
 * The CDMA part is s5l-audio's: a ring of commands per direction, no
 * interrupt while it runs, the period clock an hrtimer reading MAR.
 *
 * This is also the machine driver: one link, I2S0 <-> the codec named in
 * "apple,codec".
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#define I2S_CLKCON		0x00
#define I2S_TXCON		0x04
#define I2S_TXCOM		0x08
#define I2S_TXDATA		0x10
#define I2S_RXCON		0x30
#define I2S_RXCOM		0x34
#define I2S_RXDATA		0x38
#define I2S_STATUS		0x3c

#define I2S_CLKCON_RUN		0x181	/* iOS, playing and recording */
#define I2S_CLKCON_STOP		0x34	/* what s5l-audio writes to stop I2S1 */
#define I2S_TXCON_IOS		0x03000081
#define I2S_RXCON_IOS		0x1000
#define I2S_XCOM_RUN		0x01feca06	/* TXCOM and RXCOM alike */

#define AE2_LANE(i)		(0x10 + 4 * (i))
#define AE2_I2S0		0

#define SW_ROUTE		0x00
#define SW_ROUTE_I2S0		0x44
#define SW_ENABLE		0x30

#define CDMA_CLK_ON(ch)		(4 * ((ch) / 32))
#define CDMA_CH(ch)		(0x1000 * (ch))
#define CDMA_CSR		0x00
#define CDMA_DCR		0x04
#define CDMA_DAR		0x08
#define CDMA_DBR		0x0c
#define CDMA_MAR		0x10
#define CDMA_CAR		0x14
#define CDMA_ERR		0x18
#define CDMA_CSR_ABORT		BIT(1)
#define CDMA_CSR_RUNNING	BIT(16)
#define CDMA_CSR_CLEAR		(BIT(18) | BIT(19) | BIT(20))
#define CDMA_CSR_START		(0x02000000 | CDMA_CSR_CLEAR | BIT(3) | BIT(0))
#define CDMA_CMD_DATA		0x02000103
#define CDMA_DBR_MAX		0x7ffffff0
#define CDMA_MAX_CMDS		64
#define CDMA_DCR_TX_16		0xa6	/* iOS: 16-bit, memory -> device */
#define CDMA_DCR_RX_16		0xa4	/* iOS: 16-bit, device -> memory */

#define K93_NCO_I2S0		0

struct k93_audio;

struct k93_stream {
	struct k93_audio *a;
	bool capture;
	unsigned int ch, req;
	u32 fifo, dcr_lo, com_reg;

	struct snd_pcm_substream *substream;
	__le32 *cmds;
	dma_addr_t cmds_dma;
	dma_addr_t buf_dma;
	unsigned int buf_bytes, period_bytes, periods;
	unsigned int last_period;
	struct hrtimer timer;
	ktime_t tick;
	bool running;
};

struct k93_audio {
	struct device *dev;
	void __iomem *i2s, *mcs, *acs, *sw, *nco, *cdma;
	struct clk *i2s_clk;
	u32 nco_ref;
	spinlock_t lock;		/* the streams' running state and CDMA */
	struct mutex clk_lock;		/* the shared clocks */
	unsigned int clk_users, rate;
	bool clocks_on;
	struct k93_stream st[2];	/* SNDRV_PCM_STREAM_PLAYBACK, _CAPTURE */

	struct platform_device *card_pdev;
	struct snd_soc_card card;
	struct snd_soc_dai_link link;
	struct snd_soc_dai_link_component cpu, platform, codec;
};

static int k93_nco_set(struct k93_audio *a, int n, u32 hz)
{
	void __iomem *r = a->nco + 16 * n;
	u32 v;
	int ret;

	writel(hz ? 0x90000000 : 0, r);
	ret = readl_poll_timeout_atomic(r, v, !(v & BIT(30)), 1, 1000);
	if (ret || !hz)
		return ret;
	writel(2 * hz, r + 4);
	ret = readl_poll_timeout_atomic(r, v, !(v & BIT(9)), 1, 1000);
	writel(2 * hz - a->nco_ref, r + 8);
	ret |= readl_poll_timeout_atomic(r, v, !(v & BIT(9)), 1, 1000);
	writel(0x90000400, r);
	ret |= readl_poll_timeout_atomic(r, v, !(v & BIT(9)), 1, 1000);
	writel(0x90000c00, r);
	ret |= readl_poll_timeout_atomic(r, v, !(v & BIT(9)), 1, 1000);
	return ret ? -ETIMEDOUT : 0;
}

/* with clk_lock: I2S0 clocked and configured, neither direction asking for data */
static int k93_clocks_start(struct k93_audio *a, unsigned int rate)
{
	int ret;

	if (a->clocks_on) {
		if (rate != a->rate) {
			dev_err(a->dev, "I2S0 runs at %u Hz for the other direction, not %u\n",
				a->rate, rate);
			return -EBUSY;
		}
		return 0;
	}
	ret = k93_nco_set(a, K93_NCO_I2S0, 32 * rate);
	if (ret)
		return ret;
	writel(0, a->acs + AE2_LANE(AE2_I2S0));
	writel(0, a->mcs + AE2_LANE(AE2_I2S0));
	writel(1, a->i2s + I2S_STATUS);
	writel(I2S_TXCON_IOS, a->i2s + I2S_TXCON);
	writel(I2S_RXCON_IOS, a->i2s + I2S_RXCON);
	writel(0, a->i2s + I2S_TXCOM);
	writel(0, a->i2s + I2S_RXCOM);
	writel(I2S_CLKCON_RUN, a->i2s + I2S_CLKCON);
	writel(SW_ROUTE_I2S0, a->sw + SW_ROUTE);
	writel(1, a->sw + SW_ENABLE);
	a->rate = rate;
	a->clocks_on = true;
	return 0;
}

static void k93_clocks_stop(struct k93_audio *a)
{
	writel(0, a->i2s + I2S_TXCOM);
	writel(0, a->i2s + I2S_RXCOM);
	writel(I2S_CLKCON_STOP, a->i2s + I2S_CLKCON);
	k93_nco_set(a, K93_NCO_I2S0, 0);
	a->clocks_on = false;
}

/* --- CDMA (s5l-audio's), one channel per direction ------------------------- */

static void __iomem *k93_ch(struct k93_stream *s)
{
	return s->a->cdma + CDMA_CH(s->ch);
}

static void k93_dma_stop(struct k93_stream *s)
{
	void __iomem *ch = k93_ch(s);

	writel(CDMA_CSR_ABORT, ch + CDMA_CSR);
	udelay(10);
	writel(CDMA_CSR_CLEAR, ch + CDMA_CSR);
}

static int k93_dma_start(struct k93_stream *s, unsigned int first)
{
	void __iomem *ch = k93_ch(s);
	u32 dcr = (s->req << 16) | s->dcr_lo;

	writel(BIT(s->ch % 32), s->a->cdma + CDMA_CLK_ON(s->ch));
	writel(CDMA_CSR_CLEAR, ch + CDMA_CSR);
	writel(CDMA_CSR_ABORT, ch + CDMA_CSR);
	udelay(10);
	writel(dcr, ch + CDMA_DCR);
	writel(s->fifo & 0xffffff, ch + CDMA_DAR);
	writel(CDMA_DBR_MAX, ch + CDMA_DBR);
	writel(s->cmds_dma + 32 * first, ch + CDMA_CAR);
	if ((readl(ch + CDMA_DCR) & 0x003f00fe) != (dcr & 0x003f00fe)) {
		dev_err(s->a->dev, "CDMA channel %u is locked (DCR %08x)\n",
			s->ch, readl(ch + CDMA_DCR));
		return -EBUSY;
	}
	writel(CDMA_CSR_START, ch + CDMA_CSR);
	return 0;
}

static void k93_build_ring(struct k93_stream *s)
{
	unsigned int i;

	for (i = 0; i < s->periods; i++) {
		__le32 *c = s->cmds + 8 * i;

		c[0] = cpu_to_le32(s->cmds_dma + 32 * ((i + 1) % s->periods));
		c[1] = cpu_to_le32(CDMA_CMD_DATA);
		c[2] = cpu_to_le32(s->buf_dma + i * s->period_bytes);
		c[3] = cpu_to_le32(s->period_bytes);
	}
	wmb();
}

static unsigned int k93_dma_pos(struct k93_stream *s)
{
	u32 mar = readl(k93_ch(s) + CDMA_MAR);

	if (mar < s->buf_dma || mar >= s->buf_dma + s->buf_bytes)
		return 0;
	return mar - s->buf_dma;
}

static enum hrtimer_restart k93_tick(struct hrtimer *t)
{
	struct k93_stream *s = container_of(t, struct k93_stream, timer);
	struct k93_audio *a = s->a;
	struct snd_pcm_substream *ss;
	unsigned int period;
	unsigned long flags;
	u32 csr;

	spin_lock_irqsave(&a->lock, flags);
	if (!s->running) {
		spin_unlock_irqrestore(&a->lock, flags);
		return HRTIMER_NORESTART;
	}
	ss = s->substream;
	period = k93_dma_pos(s) / s->period_bytes;
	csr = readl(k93_ch(s) + CDMA_CSR);
	if (!(csr & CDMA_CSR_RUNNING)) {
		dev_dbg(a->dev, "CDMA %u stopped (CSR %08x ERR %08x), restarting\n",
			s->ch, csr, readl(k93_ch(s) + CDMA_ERR));
		k93_dma_start(s, (period + 1) % s->periods);
	}
	spin_unlock_irqrestore(&a->lock, flags);

	if (period != s->last_period) {
		s->last_period = period;
		snd_pcm_period_elapsed(ss);
	}
	hrtimer_forward_now(t, s->tick);
	return HRTIMER_RESTART;
}

/* --- PCM -------------------------------------------------------------------- */

static const struct snd_pcm_hardware k93_pcm_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_MMAP |
		SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
	.rate_min = 44100,
	.rate_max = 48000,
	.channels_min = 2,
	.channels_max = 2,
	.buffer_bytes_max = 512 * 1024,
	.period_bytes_min = 256,
	.period_bytes_max = 64 * 1024,
	.periods_min = 2,
	.periods_max = CDMA_MAX_CMDS,
};

static struct k93_stream *k93_stream_of(struct snd_soc_component *component,
					struct snd_pcm_substream *substream)
{
	struct k93_audio *a = snd_soc_component_get_drvdata(component);

	return &a->st[substream->stream];
}

static int k93_pcm_open(struct snd_soc_component *component,
			struct snd_pcm_substream *substream)
{
	struct k93_audio *a = snd_soc_component_get_drvdata(component);
	struct k93_stream *s = k93_stream_of(component, substream);
	struct snd_pcm_runtime *rt = substream->runtime;
	int ret;

	snd_soc_set_runtime_hwparams(substream, &k93_pcm_hw);
	ret = snd_pcm_hw_constraint_step(rt, 0, SNDRV_PCM_HW_PARAM_PERIOD_BYTES, 16);
	if (ret)
		return ret;
	ret = snd_pcm_hw_constraint_integer(rt, SNDRV_PCM_HW_PARAM_PERIODS);
	if (ret < 0)
		return ret;
	ret = clk_prepare_enable(a->i2s_clk);
	if (ret)
		return ret;
	mutex_lock(&a->clk_lock);
	a->clk_users++;
	mutex_unlock(&a->clk_lock);
	s->substream = substream;
	return 0;
}

static int k93_pcm_close(struct snd_soc_component *component,
			 struct snd_pcm_substream *substream)
{
	struct k93_audio *a = snd_soc_component_get_drvdata(component);
	struct k93_stream *s = k93_stream_of(component, substream);

	hrtimer_cancel(&s->timer);
	mutex_lock(&a->clk_lock);
	if (!--a->clk_users && a->clocks_on)
		k93_clocks_stop(a);
	mutex_unlock(&a->clk_lock);
	clk_disable_unprepare(a->i2s_clk);
	s->substream = NULL;
	return 0;
}

static int k93_pcm_hw_params(struct snd_soc_component *component,
			     struct snd_pcm_substream *substream,
			     struct snd_pcm_hw_params *params)
{
	struct k93_stream *s = k93_stream_of(component, substream);

	s->period_bytes = params_period_bytes(params);
	s->periods = params_periods(params);
	return 0;
}

static int k93_pcm_hw_free(struct snd_soc_component *component,
			   struct snd_pcm_substream *substream)
{
	struct k93_stream *s = k93_stream_of(component, substream);

	hrtimer_cancel(&s->timer);
	return 0;
}

/* runs before the codec's DAI prepare: the codec powers up on live clocks */
static int k93_pcm_prepare(struct snd_soc_component *component,
			   struct snd_pcm_substream *substream)
{
	struct k93_audio *a = snd_soc_component_get_drvdata(component);
	struct k93_stream *s = k93_stream_of(component, substream);
	struct snd_pcm_runtime *rt = substream->runtime;
	int ret;

	hrtimer_cancel(&s->timer);
	k93_dma_stop(s);
	s->buf_dma = rt->dma_addr;
	s->buf_bytes = snd_pcm_lib_buffer_bytes(substream);
	s->last_period = 0;

	mutex_lock(&a->clk_lock);
	ret = k93_clocks_start(a, rt->rate);
	mutex_unlock(&a->clk_lock);
	if (ret)
		return ret;
	k93_build_ring(s);

	s->tick = ns_to_ktime(min_t(u64, div_u64((u64)NSEC_PER_SEC *
				   bytes_to_frames(rt, s->period_bytes), 2 * rt->rate),
				   10 * NSEC_PER_MSEC));
	return 0;
}

static int k93_pcm_trigger(struct snd_soc_component *component,
			   struct snd_pcm_substream *substream, int cmd)
{
	struct k93_audio *a = snd_soc_component_get_drvdata(component);
	struct k93_stream *s = k93_stream_of(component, substream);
	unsigned long flags;
	int ret = 0;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
	case SNDRV_PCM_TRIGGER_PAUSE_RELEASE:
		spin_lock_irqsave(&a->lock, flags);
		ret = k93_dma_start(s, s->last_period);
		if (!ret) {
			writel(I2S_XCOM_RUN, a->i2s + s->com_reg);
			s->running = true;
		}
		spin_unlock_irqrestore(&a->lock, flags);
		if (!ret)
			hrtimer_start(&s->timer, s->tick, HRTIMER_MODE_REL);
		return ret;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
	case SNDRV_PCM_TRIGGER_PAUSE_PUSH:
		spin_lock_irqsave(&a->lock, flags);
		s->running = false;
		writel(0, a->i2s + s->com_reg);
		k93_dma_stop(s);
		spin_unlock_irqrestore(&a->lock, flags);
		hrtimer_try_to_cancel(&s->timer);
		return 0;
	}
	return -EINVAL;
}

static snd_pcm_uframes_t k93_pcm_pointer(struct snd_soc_component *component,
					 struct snd_pcm_substream *substream)
{
	struct k93_stream *s = k93_stream_of(component, substream);

	return bytes_to_frames(substream->runtime, k93_dma_pos(s));
}

static int k93_pcm_construct(struct snd_soc_component *component,
			     struct snd_soc_pcm_runtime *rtd)
{
	return snd_pcm_set_managed_buffer_all(rtd->pcm, SNDRV_DMA_TYPE_DEV,
					      component->dev, 128 * 1024,
					      k93_pcm_hw.buffer_bytes_max);
}

static const struct snd_soc_component_driver k93_component = {
	.name = "k93-audio",
	.open = k93_pcm_open,
	.close = k93_pcm_close,
	.hw_params = k93_pcm_hw_params,
	.hw_free = k93_pcm_hw_free,
	.prepare = k93_pcm_prepare,
	.trigger = k93_pcm_trigger,
	.pointer = k93_pcm_pointer,
	.pcm_construct = k93_pcm_construct,
};

static struct snd_soc_dai_driver k93_dai = {
	.name = "k93-i2s0",
	.playback = {
		.stream_name = "I2S0 Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE,
	},
	.capture = {
		.stream_name = "I2S0 Capture",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE,
	},
	.symmetric_rate = 1,
};

/* --- the card ---------------------------------------------------------------- */

static int k93_card_setup(struct k93_audio *a, struct device *dev)
{
	struct device_node *np = a->dev->of_node;
	struct snd_soc_dai_link *l = &a->link;

	a->codec.of_node = of_parse_phandle(np, "apple,codec", 0);
	if (!a->codec.of_node)
		return dev_err_probe(a->dev, -EINVAL, "no apple,codec\n");
	a->codec.dai_name = "cs42l63";

	a->cpu.of_node = np;
	a->cpu.dai_name = k93_dai.name;
	a->platform.of_node = np;
	l->name = "CS42L63";
	l->stream_name = "CS42L63";
	l->cpus = &a->cpu;
	l->num_cpus = 1;
	l->codecs = &a->codec;
	l->num_codecs = 1;
	l->platforms = &a->platform;
	l->num_platforms = 1;

	a->card.dev = dev;
	a->card.owner = THIS_MODULE;
	a->card.name = "iPad2";
	a->card.long_name = "iPad 2 (k93) speaker, headphones, mic";
	a->card.driver_name = "k93-audio";
	a->card.dai_link = l;
	a->card.num_links = 1;
	return devm_snd_soc_register_card(dev, &a->card);
}

static int k93_card_probe(struct platform_device *pdev)
{
	struct k93_audio *a = *(struct k93_audio **)dev_get_platdata(&pdev->dev);

	return k93_card_setup(a, &pdev->dev);
}

static struct platform_driver k93_card_driver = {
	.driver = {
		.name = "k93-audio-card",
	},
	.probe = k93_card_probe,
};

static void k93_card_unregister(void *data)
{
	platform_device_unregister(data);
}

static void k93_put_codec(void *data)
{
	struct k93_audio *a = data;

	of_node_put(a->codec.of_node);
}

static int k93_stream_init(struct k93_audio *a, struct k93_stream *s, bool capture,
			   const char *prop, u32 def_ch, u32 def_req, u32 fifo)
{
	s->a = a;
	s->capture = capture;
	if (of_property_read_u32_index(a->dev->of_node, prop, 0, &s->ch) ||
	    of_property_read_u32_index(a->dev->of_node, prop, 1, &s->req)) {
		s->ch = def_ch;
		s->req = def_req;
	}
	s->fifo = fifo;
	s->dcr_lo = capture ? CDMA_DCR_RX_16 : CDMA_DCR_TX_16;
	s->com_reg = capture ? I2S_RXCOM : I2S_TXCOM;
	s->cmds = dmam_alloc_coherent(a->dev, 32 * CDMA_MAX_CMDS, &s->cmds_dma, GFP_KERNEL);
	if (!s->cmds)
		return -ENOMEM;
	hrtimer_init(&s->timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	s->timer.function = k93_tick;
	return 0;
}

static int k93_audio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *res;
	struct k93_audio *a;
	int ret;

	a = devm_kzalloc(dev, sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	a->dev = dev;
	spin_lock_init(&a->lock);
	mutex_init(&a->clk_lock);
	platform_set_drvdata(pdev, a);

#define MAP(field, name) do {							\
		res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);	\
		if (!res)							\
			return dev_err_probe(dev, -EINVAL, "no %s window\n", name); \
		a->field = devm_ioremap(dev, res->start, resource_size(res));	\
		if (!a->field)							\
			return -ENOMEM;						\
	} while (0)
	MAP(i2s, "i2s");
	MAP(mcs, "mcs");
	MAP(acs, "acs");
	MAP(sw, "switch");
	MAP(nco, "nco");
	MAP(cdma, "cdma");
#undef MAP
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "i2s");

	if (of_property_read_u32(dev->of_node, "apple,nco-reference-hz", &a->nco_ref))
		a->nco_ref = 342000000;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	/* the ADT's i2s0 dma-channels: TX 0x1f request 1, RX 0x20 request 0 */
	ret = k93_stream_init(a, &a->st[SNDRV_PCM_STREAM_PLAYBACK], false,
			      "apple,dma-channel", 0x1f, 1, res->start + I2S_TXDATA);
	if (ret)
		return ret;
	ret = k93_stream_init(a, &a->st[SNDRV_PCM_STREAM_CAPTURE], true,
			      "apple,dma-channel-rx", 0x20, 0, res->start + I2S_RXDATA);
	if (ret)
		return ret;

	a->i2s_clk = devm_clk_get(dev, "i2s");
	if (IS_ERR(a->i2s_clk))
		return dev_err_probe(dev, PTR_ERR(a->i2s_clk), "no I2S0 power state\n");

	ret = devm_snd_soc_register_component(dev, &k93_component, &k93_dai, 1);
	if (ret)
		return ret;
	ret = devm_add_action(dev, k93_put_codec, a);
	if (ret)
		return ret;

	a->card_pdev = platform_device_register_data(dev, "k93-audio-card",
						     PLATFORM_DEVID_AUTO, &a, sizeof(a));
	if (IS_ERR(a->card_pdev))
		return PTR_ERR(a->card_pdev);
	return devm_add_action_or_reset(dev, k93_card_unregister, a->card_pdev);
}

static const struct of_device_id k93_audio_of_match[] = {
	{ .compatible = "apple,s5l8940x-i2s-audio" },
	{ }
};
MODULE_DEVICE_TABLE(of, k93_audio_of_match);

static struct platform_driver k93_audio_driver = {
	.driver = {
		.name = "k93-audio",
		.of_match_table = k93_audio_of_match,
	},
	.probe = k93_audio_probe,
};

static struct platform_driver * const k93_drivers[] = {
	&k93_audio_driver,
	&k93_card_driver,
};

static int __init k93_audio_init(void)
{
	return platform_register_drivers(k93_drivers, ARRAY_SIZE(k93_drivers));
}
module_init(k93_audio_init);

static void __exit k93_audio_exit(void)
{
	platform_unregister_drivers(k93_drivers, ARRAY_SIZE(k93_drivers));
}
module_exit(k93_audio_exit);

MODULE_DESCRIPTION("Apple A5 (S5L8940X, iPad 2) audio: I2S0, CDMA, CS42L63 card");
MODULE_LICENSE("GPL");

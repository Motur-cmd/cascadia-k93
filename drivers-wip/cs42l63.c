// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cirrus Logic CS42L63, the iPad 2's (k93) codec.
 *
 * Device ID 0x42A63 (regs 0x01-0x03 = 42 a6 30), the same ID scheme and I2C
 * address (0x4a) as the CS42L73, but not the same register map, and Linux has
 * no driver for it.  This one does not model the codec: it replays what iOS 9
 * writes, as read live from AppleCS42L63Audio's CodecRegisterData idle, with
 * the speaker playing and with headphones playing (cascadia-k93
 * debug/audio/, K93-PORT-NOTES.md "Audio"), and every value here was then
 * tried by ear on Linux.
 *
 * The mic (built in) is iOS's Camera-video recording state: cs42l63_cap plus
 * three power words after the route.  The headset mic is not done yet.
 *
 * Outputs are exclusive, as on iOS: the speaker (line out 2, plus its own
 * mute, ADT function-spkr_mute = SoC GPIO 39 active low, "spkr-mute-gpios")
 * or headphones.  Headphones also need the TS3A8235 headset switch (i2c0
 * 0x3b) closed: AppleTS3A8235HeadsetSwitch writes only its register 2,
 * 0x40 | mode with modes 1 = 0x42, 2 = 0x43 (headset with mic: very quiet on
 * plain earphones), 3 = 0x46; 0x42 is what this uses.  The switch is the
 * "cirrus,headset-switch" i2c node if the DT has one, else 0x3b on this bus.
 *
 * Jack detect: with iOS's 0x70/0x71/0x73/0x75/0x76/0x79 values written, bit 7
 * of 0x77 is the jack (0x96 in, 0x16 out; GPIO 15 follows it too).  It is
 * polled twice a second and reported as the "Headphone" jack; a change while
 * playing moves the output.
 *
 * Volume: 0x21/0x22 are the speaker's analog gain in the CS42L73's line-out
 * format (signed 7-bit, 0x41 = -76 dB .. 0x0b = +12 dB; 0x40 is below the
 * range and silent), verified by ear.  iOS runs the speaker at 0x06 = +6 dB,
 * the ADT's spkr-gain-db.  0x23 is taken to be the headphone level in the
 * same format (iOS: 0x65 = -27 dB, the only level register its headphone
 * state changes).  Both are set once at probe and never rewritten.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>
#include <sound/jack.h>
#include <sound/soc.h>
#include <sound/tlv.h>

#define CS42L63_DEVID_AB	0x01
#define CS42L63_DEVID		0x42a63
#define CS42L63_PWRCTL2		0x07
#define CS42L63_SPK_VOL_L	0x21
#define CS42L63_SPK_VOL_R	0x22
#define CS42L63_HP_VOL		0x23
#define CS42L63_JACK		0x77
#define CS42L63_JACK_IN		BIT(7)
#define CS42L63_MAX_REG		0x7d

#define CS42L63_SPK_VOL_IOS	0x06	/* +6 dB */
#define CS42L63_HP_VOL_IOS	0x65	/* -27 dB */

#define TS3A8235_ADDR		0x3b
#define TS3A8235_MODE		0x02
#define TS3A8235_OPEN		0x40
#define TS3A8235_HEADPHONE	0x42

struct cs42l63 {
	struct device *dev;
	struct regmap *regmap;
	struct gpio_desc *spkr_mute;
	struct i2c_client *hsw;
	struct snd_soc_jack jack;
	struct delayed_work poll;
	struct mutex lock;
	bool hp, playing, capturing, muted, jack_ready;
};

/* iOS, playing at 44.1 kHz: what both outputs share, in register order */
static const struct reg_sequence cs42l63_common[] = {
	{ 0x0c, 0x11 }, { 0x0d, 0x80 }, { 0x0e, 0x11 }, { 0x10, 0x91 },
	{ 0x11, 0x08 }, { 0x12, 0xc9 }, { 0x1c, 0x82 }, { 0x27, 0x0c },
	{ 0x42, 0x3f }, { 0x4a, 0x3f }, { 0x5f, 0x88 },
};

/* playback only (iOS, speaker playing) */
static const struct reg_sequence cs42l63_noncap[] = {
	{ 0x14, 0x00 }, { 0x15, 0x00 }, { 0x16, 0x34 }, { 0x17, 0x34 },
	{ 0x18, 0x34 }, { 0x19, 0xe0 }, { 0x1a, 0xe0 }, { 0x1b, 0xe0 },
	{ 0x40, 0x7f }, { 0x48, 0x7f }, { 0x50, 0x7f }, { 0x54, 0x3f },
	{ 0x58, 0x7f }, { 0x5e, 0x00 },
};

/* the mic: iOS's Camera app recording video (debug/audio/ios-codec-camera-video.txt) */
static const struct reg_sequence cs42l63_cap[] = {
	{ 0x14, 0x10 }, { 0x15, 0xc0 }, { 0x16, 0x00 }, { 0x17, 0x00 },
	{ 0x18, 0x00 }, { 0x19, 0x00 }, { 0x1a, 0x00 }, { 0x1b, 0x00 },
	{ 0x40, 0x3f }, { 0x48, 0x3f }, { 0x50, 0x3f }, { 0x54, 0x00 },
	{ 0x58, 0x3f }, { 0x5e, 0x20 },
};

/* and, after the route's power words, the mic's power: iOS 06 1e -> 0e,
 * 08 7c -> 3c, 63 04 -> 0c */
static const struct reg_sequence cs42l63_cap_power[] = {
	{ 0x08, 0x3c }, { 0x06, 0x0e }, { 0x63, 0x0c },
};

static const struct reg_sequence cs42l63_route_spk[] = {
	{ 0x1d, 0x19 }, { 0x1f, 0x00 }, { 0x20, 0x00 }, { 0x3b, 0x01 },
	{ 0x3d, 0x3f }, { 0x41, 0x7f }, { 0x45, 0x00 }, { 0x49, 0x40 },
	{ 0x08, 0x7c }, { 0x07, 0x63 }, { 0x06, 0x1e },
};

static const struct reg_sequence cs42l63_route_hp[] = {
	{ 0x1d, 0x00 }, { 0x1f, 0x19 }, { 0x20, 0x19 }, { 0x3b, 0x00 },
	{ 0x3d, 0x00 }, { 0x41, 0x40 }, { 0x45, 0x80 }, { 0x49, 0xbf },
	{ 0x08, 0x7c }, { 0x07, 0x3b }, { 0x06, 0x1e },
};

/* iOS idle (nothing open) for every register playback or the mic changes */
static const struct reg_sequence cs42l63_idle[] = {
	{ 0x07, 0x7f }, { 0x08, 0xfc }, { 0x06, 0x1e }, { 0x14, 0x00 },
	{ 0x15, 0x00 }, { 0x1d, 0x19 }, { 0x1f, 0x19 }, { 0x20, 0x19 },
	{ 0x3b, 0x03 }, { 0x3d, 0x3f }, { 0x40, 0x7f }, { 0x41, 0x7f },
	{ 0x45, 0x3f }, { 0x48, 0x7f }, { 0x49, 0x7f }, { 0x50, 0x7f },
	{ 0x54, 0x3f }, { 0x58, 0x7f }, { 0x5e, 0x00 }, { 0x63, 0x00 },
};

/* iOS's jack-detect setup; with it 0x77 bit 7 follows the jack */
static const struct reg_sequence cs42l63_detect[] = {
	{ 0x70, 0x01 }, { 0x71, 0xe0 }, { 0x73, 0xc0 }, { 0x75, 0x9f },
	{ 0x76, 0x8f }, { 0x79, 0x80 },
};

/* the CS42L73's hpaloa_tlv */
static const DECLARE_TLV_DB_RANGE(cs42l63_vol_tlv,
	0, 13, TLV_DB_SCALE_ITEM(-7600, 200, 0),
	14, 75, TLV_DB_SCALE_ITEM(-4900, 100, 0)
);

static const struct snd_kcontrol_new cs42l63_controls[] = {
	SOC_DOUBLE_R_SX_TLV("Speaker Playback Volume", CS42L63_SPK_VOL_L,
			    CS42L63_SPK_VOL_R, 0, 0x41, 0x4b, cs42l63_vol_tlv),
	SOC_SINGLE_SX_TLV("Headphone Playback Volume", CS42L63_HP_VOL,
			  0, 0x41, 0x4b, cs42l63_vol_tlv),
};

static void cs42l63_hsw(struct cs42l63 *c, u8 mode)
{
	if (c->hsw && i2c_smbus_write_byte_data(c->hsw, TS3A8235_MODE, mode) < 0)
		dev_warn_ratelimited(c->dev, "headset switch: no answer\n");
}

static void cs42l63_spkr_gpio(struct cs42l63 *c)
{
	gpiod_set_value_cansleep(c->spkr_mute, c->muted || c->hp || !c->playing);
}

/* with c->lock held: put the output where the jack says */
static int cs42l63_route(struct cs42l63 *c)
{
	int ret;

	if (c->hp) {
		cs42l63_spkr_gpio(c);
		cs42l63_hsw(c, TS3A8235_HEADPHONE);
		ret = regmap_multi_reg_write(c->regmap, cs42l63_route_hp,
					     ARRAY_SIZE(cs42l63_route_hp));
	} else {
		cs42l63_hsw(c, TS3A8235_OPEN);
		ret = regmap_multi_reg_write(c->regmap, cs42l63_route_spk,
					     ARRAY_SIZE(cs42l63_route_spk));
		cs42l63_spkr_gpio(c);
	}
	return ret;
}

#define MULTI(c, seq) regmap_multi_reg_write((c)->regmap, (seq), ARRAY_SIZE(seq))

/* with c->lock held: the whole codec state for what is open now */
static int cs42l63_apply(struct cs42l63 *c)
{
	int ret;

	if (!c->playing && !c->capturing) {
		cs42l63_spkr_gpio(c);
		return MULTI(c, cs42l63_idle);
	}
	ret = MULTI(c, cs42l63_common);
	if (!ret)
		ret = c->capturing ? MULTI(c, cs42l63_cap) : MULTI(c, cs42l63_noncap);
	if (ret)
		return ret;
	usleep_range(5000, 6000);
	ret = cs42l63_route(c);
	if (!ret)
		ret = c->capturing ? MULTI(c, cs42l63_cap_power)
				   : regmap_write(c->regmap, 0x63, 0x04);
	return ret;
}

static int cs42l63_prepare(struct snd_pcm_substream *substream, struct snd_soc_dai *dai)
{
	struct cs42l63 *c = snd_soc_component_get_drvdata(dai->component);
	int ret;

	mutex_lock(&c->lock);
	if (substream->stream == SNDRV_PCM_STREAM_CAPTURE)
		c->capturing = true;
	else
		c->playing = true;
	ret = cs42l63_apply(c);
	mutex_unlock(&c->lock);
	return ret;
}

static int cs42l63_mute_stream(struct snd_soc_dai *dai, int mute, int stream)
{
	struct cs42l63 *c = snd_soc_component_get_drvdata(dai->component);

	mutex_lock(&c->lock);
	c->muted = mute;
	cs42l63_spkr_gpio(c);
	mutex_unlock(&c->lock);
	return 0;
}

static void cs42l63_shutdown(struct snd_pcm_substream *substream, struct snd_soc_dai *dai)
{
	struct cs42l63 *c = snd_soc_component_get_drvdata(dai->component);

	mutex_lock(&c->lock);
	if (substream->stream == SNDRV_PCM_STREAM_CAPTURE)
		c->capturing = false;
	else
		c->playing = false;
	cs42l63_apply(c);
	mutex_unlock(&c->lock);
}

static void cs42l63_poll(struct work_struct *work)
{
	struct cs42l63 *c = container_of(work, struct cs42l63, poll.work);
	unsigned int v;
	bool hp;

	if (regmap_read(c->regmap, CS42L63_JACK, &v) == 0) {
		hp = v & CS42L63_JACK_IN;
		mutex_lock(&c->lock);
		if (hp != c->hp) {
			c->hp = hp;
			dev_dbg(c->dev, "headphones %s\n", hp ? "in" : "out");
			if (c->playing || c->capturing)
				cs42l63_apply(c);
			if (c->jack_ready)
				snd_soc_jack_report(&c->jack, hp ? SND_JACK_HEADPHONE : 0,
						    SND_JACK_HEADPHONE);
		}
		mutex_unlock(&c->lock);
	}
	schedule_delayed_work(&c->poll, msecs_to_jiffies(500));
}

static int cs42l63_component_probe(struct snd_soc_component *component)
{
	struct cs42l63 *c = snd_soc_component_get_drvdata(component);
	int ret;

	ret = snd_soc_card_jack_new(component->card, "Headphone", SND_JACK_HEADPHONE, &c->jack);
	if (ret)
		return ret;
	mutex_lock(&c->lock);
	c->jack_ready = true;
	snd_soc_jack_report(&c->jack, c->hp ? SND_JACK_HEADPHONE : 0, SND_JACK_HEADPHONE);
	mutex_unlock(&c->lock);
	return 0;
}

static void cs42l63_component_remove(struct snd_soc_component *component)
{
	struct cs42l63 *c = snd_soc_component_get_drvdata(component);

	mutex_lock(&c->lock);
	c->jack_ready = false;
	mutex_unlock(&c->lock);
}

static const struct snd_soc_dai_ops cs42l63_dai_ops = {
	.prepare = cs42l63_prepare,
	.mute_stream = cs42l63_mute_stream,
	.shutdown = cs42l63_shutdown,
	.no_capture_mute = 1,
};

static struct snd_soc_dai_driver cs42l63_dai = {
	.name = "cs42l63",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE,
	},
	.capture = {
		.stream_name = "Capture",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE,
	},
	.symmetric_rate = 1,
	.ops = &cs42l63_dai_ops,
};

static const struct snd_soc_component_driver cs42l63_component = {
	.name = "cs42l63",
	.probe = cs42l63_component_probe,
	.remove = cs42l63_component_remove,
	.controls = cs42l63_controls,
	.num_controls = ARRAY_SIZE(cs42l63_controls),
	.endianness = 1,
};

static bool cs42l63_volatile(struct device *dev, unsigned int reg)
{
	return reg <= 0x03 || reg >= 0x70;
}

static const struct regmap_config cs42l63_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = CS42L63_MAX_REG,
	.volatile_reg = cs42l63_volatile,
	.cache_type = REGCACHE_NONE,
};

static void cs42l63_stop_poll(void *data)
{
	struct cs42l63 *c = data;

	cancel_delayed_work_sync(&c->poll);
}

static void cs42l63_put_hsw(void *data)
{
	put_device(&((struct i2c_client *)data)->dev);
}

static int cs42l63_get_hsw(struct cs42l63 *c, struct i2c_client *i2c)
{
	struct device_node *np = of_parse_phandle(c->dev->of_node, "cirrus,headset-switch", 0);
	struct i2c_client *hsw;

	if (np) {
		hsw = of_find_i2c_device_by_node(np);
		of_node_put(np);
		if (!hsw)
			return -EPROBE_DEFER;
		c->hsw = hsw;
		return devm_add_action_or_reset(c->dev, cs42l63_put_hsw, hsw);
	}
	hsw = devm_i2c_new_dummy_device(c->dev, i2c->adapter, TS3A8235_ADDR);
	if (IS_ERR(hsw)) {
		dev_warn(c->dev, "no headset switch at %#x: headphones stay silent\n",
			 TS3A8235_ADDR);
		return 0;
	}
	c->hsw = hsw;
	return 0;
}

static int cs42l63_i2c_probe(struct i2c_client *i2c)
{
	struct device *dev = &i2c->dev;
	unsigned int id[3], v;
	struct cs42l63 *c;
	u32 devid;
	int ret, i;

	c = devm_kzalloc(dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	c->dev = dev;
	mutex_init(&c->lock);
	INIT_DELAYED_WORK(&c->poll, cs42l63_poll);
	c->regmap = devm_regmap_init_i2c(i2c, &cs42l63_regmap);
	if (IS_ERR(c->regmap))
		return PTR_ERR(c->regmap);
	i2c_set_clientdata(i2c, c);

	c->spkr_mute = devm_gpiod_get_optional(dev, "spkr-mute", GPIOD_OUT_HIGH);
	if (IS_ERR(c->spkr_mute))
		return dev_err_probe(dev, PTR_ERR(c->spkr_mute), "spkr-mute gpio\n");

	for (i = 0; i < 3; i++) {
		ret = regmap_read(c->regmap, CS42L63_DEVID_AB + i, &id[i]);
		if (ret)
			return dev_err_probe(dev, ret, "no answer at %#x\n", i2c->addr);
	}
	devid = (id[0] << 12) | (id[1] << 4) | (id[2] >> 4);
	if (devid != CS42L63_DEVID)
		return dev_err_probe(dev, -ENODEV, "device ID %05x, not CS42L63\n", devid);

	ret = cs42l63_get_hsw(c, i2c);
	if (ret)
		return ret;
	cs42l63_hsw(c, TS3A8235_OPEN);

	regmap_write(c->regmap, CS42L63_SPK_VOL_L, CS42L63_SPK_VOL_IOS);
	regmap_write(c->regmap, CS42L63_SPK_VOL_R, CS42L63_SPK_VOL_IOS);
	regmap_write(c->regmap, CS42L63_HP_VOL, CS42L63_HP_VOL_IOS);
	regmap_multi_reg_write(c->regmap, cs42l63_detect, ARRAY_SIZE(cs42l63_detect));
	msleep(50);
	if (regmap_read(c->regmap, CS42L63_JACK, &v) == 0)
		c->hp = v & CS42L63_JACK_IN;
	dev_info(dev, "CS42L63 rev %x, headphones %s\n", id[2] & 0xf, c->hp ? "in" : "out");

	ret = devm_add_action_or_reset(dev, cs42l63_stop_poll, c);
	if (ret)
		return ret;
	schedule_delayed_work(&c->poll, msecs_to_jiffies(500));

	return devm_snd_soc_register_component(dev, &cs42l63_component, &cs42l63_dai, 1);
}

static const struct of_device_id cs42l63_of_match[] = {
	{ .compatible = "cirrus,cs42l63" },
	{ }
};
MODULE_DEVICE_TABLE(of, cs42l63_of_match);

static const struct i2c_device_id cs42l63_id[] = {
	{ "cs42l63" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cs42l63_id);

static struct i2c_driver cs42l63_driver = {
	.driver = {
		.name = "cs42l63",
		.of_match_table = cs42l63_of_match,
	},
	.probe = cs42l63_i2c_probe,
	.id_table = cs42l63_id,
};
module_i2c_driver(cs42l63_driver);

MODULE_DESCRIPTION("Cirrus Logic CS42L63 (iPad 2) codec: speaker, headphones, jack detect");
MODULE_LICENSE("GPL");

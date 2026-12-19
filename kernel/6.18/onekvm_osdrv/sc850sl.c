// SPDX-License-Identifier: GPL-2.0
/*
 * SmartSens SC850SL image sensor: 3840x2160, 10-bit Bayer, 30 fps, four CSI-2 lanes
 * at 1080 Mbps, 24 MHz input clock.
 *
 * The register table and the gain and exposure rules come from Rockchip's driver,
 * Copyright (C) 2023 Rockchip Electronics Co., Ltd.
 * (github.com/rockchip-linux/kernel, drivers/media/i2c/sc850sl.c)
 *
 * The camera board supplies power and releases reset by itself; the only thing the
 * host controls is the clock. Without it the sensor does not answer on I2C.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>

#include <media/v4l2-async.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-event.h>
#include <media/v4l2-subdev.h>

#define SC850SL_XVCLK		24000000
#define SC850SL_LINK_FREQ	540000000LL
#define SC850SL_PIXEL_RATE	432000000	/* 540 MHz * 2 edges * 4 lanes / 10 bits */
#define SC850SL_WIDTH		3840
#define SC850SL_HEIGHT		2160
#define SC850SL_HTS		6400		/* PIXEL_RATE / 30 fps / VTS_DEF */
#define SC850SL_VTS_DEF		2250
#define SC850SL_VTS_MAX		0x7fff
#define SC850SL_EXP_MARGIN	4		/* lines between exposure and VTS */
#define SC850SL_EXP_DEF		2080
#define SC850SL_CODE		MEDIA_BUS_FMT_SBGGR10_1X10

#define SC850SL_STREAMING	CCI_REG8(0x0100)
#define SC850SL_SOFT_RESET	CCI_REG8(0x0103)
#define SC850SL_CHIP_ID		CCI_REG16(0x3107)
#define SC850SL_CHIP_ID_VAL	0x9d1e
#define SC850SL_VTS		CCI_REG16(0x320e)
#define SC850SL_NR		CCI_REG8(0x363c)
#define SC850SL_EXPOSURE	CCI_REG24(0x3e00)	/* lines << 4 */
#define SC850SL_DGAIN		CCI_REG16(0x3e06)
#define SC850SL_AGAIN		CCI_REG8(0x3e08)
#define SC850SL_AGAIN_FINE	CCI_REG8(0x3e09)	/* 1/64 */
#define SC850SL_TEST_PATTERN	CCI_REG8(0x4501)

/* Analogue gain in 1/64. */
#define SC850SL_GAIN_MIN	64
#define SC850SL_GAIN_MAX	3199	/* below 50x, where digital gain begins */

static const struct cci_reg_sequence sc850sl_4k30_regs[] = {
	{ CCI_REG8(0x0100), 0x00 },
	{ CCI_REG8(0x36e9), 0x80 },
	{ CCI_REG8(0x36f9), 0x80 },
	{ CCI_REG8(0x36ea), 0x09 },
	{ CCI_REG8(0x36eb), 0x0c },
	{ CCI_REG8(0x36ec), 0x4a },
	{ CCI_REG8(0x36ed), 0x24 },
	{ CCI_REG8(0x36fa), 0x0b },
	{ CCI_REG8(0x36fb), 0x33 },
	{ CCI_REG8(0x36fc), 0x10 },
	{ CCI_REG8(0x36fd), 0x37 },
	{ CCI_REG8(0x36e9), 0x24 },
	{ CCI_REG8(0x36f9), 0x53 },
	{ CCI_REG8(0x3018), 0x7a },
	{ CCI_REG8(0x3019), 0xf0 },
	{ CCI_REG8(0x301a), 0x30 },
	{ CCI_REG8(0x301e), 0x3c },
	{ CCI_REG8(0x301f), 0x20 },
	{ CCI_REG8(0x302a), 0x00 },
	{ CCI_REG8(0x3031), 0x0a },
	{ CCI_REG8(0x3032), 0x20 },
	{ CCI_REG8(0x3033), 0x22 },
	{ CCI_REG8(0x3037), 0x00 },
	{ CCI_REG8(0x303e), 0xb4 },
	{ CCI_REG8(0x320c), 0x04 },
	{ CCI_REG8(0x320d), 0x4c },
	{ CCI_REG8(0x3226), 0x00 },
	{ CCI_REG8(0x3227), 0x03 },
	{ CCI_REG8(0x3250), 0x40 },
	{ CCI_REG8(0x3253), 0x08 },
	{ CCI_REG8(0x327e), 0x00 },
	{ CCI_REG8(0x3280), 0x00 },
	{ CCI_REG8(0x3281), 0x00 },
	{ CCI_REG8(0x3301), 0x3c },
	{ CCI_REG8(0x3304), 0x30 },
	{ CCI_REG8(0x3306), 0xe8 },
	{ CCI_REG8(0x3308), 0x10 },
	{ CCI_REG8(0x3309), 0x70 },
	{ CCI_REG8(0x330a), 0x01 },
	{ CCI_REG8(0x330b), 0xe0 },
	{ CCI_REG8(0x330d), 0x10 },
	{ CCI_REG8(0x3314), 0x92 },
	{ CCI_REG8(0x331e), 0x29 },
	{ CCI_REG8(0x331f), 0x69 },
	{ CCI_REG8(0x3333), 0x10 },
	{ CCI_REG8(0x3347), 0x05 },
	{ CCI_REG8(0x3348), 0xd0 },
	{ CCI_REG8(0x3352), 0x01 },
	{ CCI_REG8(0x3356), 0x38 },
	{ CCI_REG8(0x335d), 0x60 },
	{ CCI_REG8(0x3362), 0x70 },
	{ CCI_REG8(0x338f), 0x80 },
	{ CCI_REG8(0x33af), 0x48 },
	{ CCI_REG8(0x33fe), 0x00 },
	{ CCI_REG8(0x3400), 0x12 },
	{ CCI_REG8(0x3406), 0x04 },
	{ CCI_REG8(0x3410), 0x12 },
	{ CCI_REG8(0x3416), 0x06 },
	{ CCI_REG8(0x3433), 0x01 },
	{ CCI_REG8(0x3440), 0x12 },
	{ CCI_REG8(0x3446), 0x08 },
	{ CCI_REG8(0x3478), 0x01 },
	{ CCI_REG8(0x3479), 0x01 },
	{ CCI_REG8(0x347a), 0x02 },
	{ CCI_REG8(0x347b), 0x01 },
	{ CCI_REG8(0x347c), 0x04 },
	{ CCI_REG8(0x347d), 0x01 },
	{ CCI_REG8(0x3616), 0x0c },
	{ CCI_REG8(0x3620), 0x92 },
	{ CCI_REG8(0x3622), 0x74 },
	{ CCI_REG8(0x3629), 0x74 },
	{ CCI_REG8(0x362a), 0xf0 },
	{ CCI_REG8(0x362b), 0x0f },
	{ CCI_REG8(0x362d), 0x00 },
	{ CCI_REG8(0x3630), 0x68 },
	{ CCI_REG8(0x3633), 0x22 },
	{ CCI_REG8(0x3634), 0x22 },
	{ CCI_REG8(0x3635), 0x20 },
	{ CCI_REG8(0x3637), 0x06 },
	{ CCI_REG8(0x3638), 0x26 },
	{ CCI_REG8(0x363b), 0x06 },
	{ CCI_REG8(0x363c), 0x07 },
	{ CCI_REG8(0x363d), 0x05 },
	{ CCI_REG8(0x363e), 0x8f },
	{ CCI_REG8(0x3648), 0xe0 },
	{ CCI_REG8(0x3649), 0x0a },
	{ CCI_REG8(0x364a), 0x06 },
	{ CCI_REG8(0x364c), 0x6a },
	{ CCI_REG8(0x3650), 0x3d },
	{ CCI_REG8(0x3654), 0x40 },
	{ CCI_REG8(0x3656), 0x68 },
	{ CCI_REG8(0x3657), 0x0f },
	{ CCI_REG8(0x3658), 0x3d },
	{ CCI_REG8(0x365c), 0x40 },
	{ CCI_REG8(0x365e), 0x68 },
	{ CCI_REG8(0x3901), 0x04 },
	{ CCI_REG8(0x3904), 0x20 },
	{ CCI_REG8(0x3905), 0x91 },
	{ CCI_REG8(0x391e), 0x83 },
	{ CCI_REG8(0x3928), 0x04 },
	{ CCI_REG8(0x3933), 0x90 },
	{ CCI_REG8(0x3934), 0x10 },
	{ CCI_REG8(0x3935), 0x70 },
	{ CCI_REG8(0x3936), 0x00 },
	{ CCI_REG8(0x3937), 0x10 },
	{ CCI_REG8(0x3938), 0x14 },
	{ CCI_REG8(0x3946), 0x20 },
	{ CCI_REG8(0x3961), 0x40 },
	{ CCI_REG8(0x3962), 0x40 },
	{ CCI_REG8(0x3963), 0xc8 },
	{ CCI_REG8(0x3964), 0xc8 },
	{ CCI_REG8(0x3965), 0x40 },
	{ CCI_REG8(0x3966), 0x40 },
	{ CCI_REG8(0x3967), 0x00 },
	{ CCI_REG8(0x39cd), 0xc8 },
	{ CCI_REG8(0x39ce), 0xc8 },
	{ CCI_REG8(0x3e01), 0x82 },
	{ CCI_REG8(0x3e02), 0x00 },
	{ CCI_REG8(0x3e0e), 0x02 },
	{ CCI_REG8(0x3e0f), 0x00 },
	{ CCI_REG8(0x3e1c), 0x0f },
	{ CCI_REG8(0x3e23), 0x00 },
	{ CCI_REG8(0x3e24), 0x00 },
	{ CCI_REG8(0x3e53), 0x00 },
	{ CCI_REG8(0x3e54), 0x00 },
	{ CCI_REG8(0x3e68), 0x00 },
	{ CCI_REG8(0x3e69), 0x80 },
	{ CCI_REG8(0x3e73), 0x00 },
	{ CCI_REG8(0x3e74), 0x00 },
	{ CCI_REG8(0x3e86), 0x03 },
	{ CCI_REG8(0x3e87), 0x40 },
	{ CCI_REG8(0x3f02), 0x24 },
	{ CCI_REG8(0x4424), 0x02 },
	{ CCI_REG8(0x4501), 0xc4 },
	{ CCI_REG8(0x4509), 0x20 },
	{ CCI_REG8(0x4561), 0x12 },
	{ CCI_REG8(0x4800), 0x24 },
	{ CCI_REG8(0x4837), 0x0f },
	{ CCI_REG8(0x4900), 0x24 },
	{ CCI_REG8(0x4937), 0x0f },
	{ CCI_REG8(0x5000), 0x0e },
	{ CCI_REG8(0x500f), 0x35 },
	{ CCI_REG8(0x5020), 0x00 },
	{ CCI_REG8(0x5787), 0x10 },
	{ CCI_REG8(0x5788), 0x06 },
	{ CCI_REG8(0x5789), 0x00 },
	{ CCI_REG8(0x578a), 0x18 },
	{ CCI_REG8(0x578b), 0x0c },
	{ CCI_REG8(0x578c), 0x00 },
	{ CCI_REG8(0x5790), 0x10 },
	{ CCI_REG8(0x5791), 0x06 },
	{ CCI_REG8(0x5792), 0x01 },
	{ CCI_REG8(0x5793), 0x18 },
	{ CCI_REG8(0x5794), 0x0c },
	{ CCI_REG8(0x5795), 0x01 },
	{ CCI_REG8(0x5799), 0x06 },
	{ CCI_REG8(0x57a2), 0x60 },
	{ CCI_REG8(0x57ab), 0x7f },
	{ CCI_REG8(0x57ac), 0x7f },
	{ CCI_REG8(0x57ad), 0x7f },
	{ CCI_REG8(0x59e0), 0xfe },
	{ CCI_REG8(0x59e1), 0x40 },
	{ CCI_REG8(0x59e2), 0x38 },
	{ CCI_REG8(0x59e3), 0x30 },
	{ CCI_REG8(0x59e4), 0x20 },
	{ CCI_REG8(0x59e5), 0x38 },
	{ CCI_REG8(0x59e6), 0x30 },
	{ CCI_REG8(0x59e7), 0x20 },
	{ CCI_REG8(0x59e8), 0x3f },
	{ CCI_REG8(0x59e9), 0x38 },
	{ CCI_REG8(0x59ea), 0x30 },
	{ CCI_REG8(0x59eb), 0x3f },
	{ CCI_REG8(0x59ec), 0x38 },
	{ CCI_REG8(0x59ed), 0x30 },
	{ CCI_REG8(0x59ee), 0xfe },
	{ CCI_REG8(0x59ef), 0x40 },
	{ CCI_REG8(0x59f4), 0x38 },
	{ CCI_REG8(0x59f5), 0x30 },
	{ CCI_REG8(0x59f6), 0x20 },
	{ CCI_REG8(0x59f7), 0x38 },
	{ CCI_REG8(0x59f8), 0x30 },
	{ CCI_REG8(0x59f9), 0x20 },
	{ CCI_REG8(0x59fa), 0x3f },
	{ CCI_REG8(0x59fb), 0x38 },
	{ CCI_REG8(0x59fc), 0x30 },
	{ CCI_REG8(0x59fd), 0x3f },
	{ CCI_REG8(0x59fe), 0x38 },
	{ CCI_REG8(0x59ff), 0x30 },
	{ CCI_REG8(0x363c), 0x07 },
	{ CCI_REG8(0x5799), 0x77 },
};

static const s64 sc850sl_link_freqs[] = { SC850SL_LINK_FREQ };
static const char * const sc850sl_test_patterns[] = { "Disabled", "Grey ramp" };

struct sc850sl {
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *exposure;
	struct regmap *regmap;
	struct clk *xvclk;
};

static struct sc850sl *to_sc850sl(struct v4l2_subdev *sd)
{
	return container_of(sd, struct sc850sl, sd);
}

static int sc850sl_set_gain(struct sc850sl *sensor, u32 gain)
{
	/* From this gain: the coarse gain's register value and size, in 1/64. */
	static const struct {
		u32 from, gain;
		u8 reg;
	} steps[] = {
		{ 1600, 1600, 0x3f },	/* 3.125 * 8 */
		{ 800, 800, 0x2f },
		{ 400, 400, 0x27 },
		{ 200, 200, 0x23 },	/* 3.125: high conversion gain */
		{ 128, 128, 0x07 },
		{ 0, 64, 0x03 },
	};
	unsigned int i = 0;
	int ret = 0;

	while (gain < steps[i].from)
		i++;
	cci_write(sensor->regmap, SC850SL_DGAIN, 0x0080, &ret);
	cci_write(sensor->regmap, SC850SL_AGAIN, steps[i].reg, &ret);
	cci_write(sensor->regmap, SC850SL_AGAIN_FINE,
		  gain * 64 / steps[i].gain, &ret);
	cci_write(sensor->regmap, SC850SL_NR, gain < 128 ? 0x05 : 0x07, &ret);
	return ret;
}

static int sc850sl_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct sc850sl *sensor =
		container_of(ctrl->handler, struct sc850sl, ctrls);
	struct device *dev = regmap_get_device(sensor->regmap);
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		u32 max = SC850SL_HEIGHT + ctrl->val - SC850SL_EXP_MARGIN;

		ret = __v4l2_ctrl_modify_range(sensor->exposure,
					       sensor->exposure->minimum, max, 1,
					       min(max, SC850SL_EXP_DEF));
		if (ret)
			return ret;
	}

	/* The controls are written again when streaming starts. */
	if (!pm_runtime_get_if_in_use(dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		cci_write(sensor->regmap, SC850SL_EXPOSURE, ctrl->val << 4, &ret);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		ret = sc850sl_set_gain(sensor, ctrl->val);
		break;
	case V4L2_CID_VBLANK:
		cci_write(sensor->regmap, SC850SL_VTS,
			  SC850SL_HEIGHT + ctrl->val, &ret);
		break;
	case V4L2_CID_TEST_PATTERN:
		cci_update_bits(sensor->regmap, SC850SL_TEST_PATTERN, BIT(3),
				ctrl->val ? BIT(3) : 0, &ret);
		break;
	}
	pm_runtime_put(dev);
	return ret;
}

static const struct v4l2_ctrl_ops sc850sl_ctrl_ops = {
	.s_ctrl = sc850sl_set_ctrl,
};

static int sc850sl_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct sc850sl *sensor = to_sc850sl(sd);
	struct device *dev = regmap_get_device(sensor->regmap);
	int ret;

	if (!enable) {
		ret = cci_write(sensor->regmap, SC850SL_STREAMING, 0, NULL);
		pm_runtime_put(dev);
		return ret;
	}

	ret = pm_runtime_resume_and_get(dev);
	if (ret)
		return ret;
	cci_write(sensor->regmap, SC850SL_SOFT_RESET, 1, &ret);
	usleep_range(5000, 6000);
	cci_multi_reg_write(sensor->regmap, sc850sl_4k30_regs,
			    ARRAY_SIZE(sc850sl_4k30_regs), &ret);
	if (!ret)
		ret = v4l2_ctrl_handler_setup(&sensor->ctrls);
	cci_write(sensor->regmap, SC850SL_STREAMING, 1, &ret);
	if (ret)
		pm_runtime_put(dev);
	return ret;
}

static int sc850sl_init_state(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt = v4l2_subdev_state_get_format(state, 0);

	fmt->code = SC850SL_CODE;
	fmt->width = SC850SL_WIDTH;
	fmt->height = SC850SL_HEIGHT;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
	return 0;
}

static int sc850sl_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;
	code->code = SC850SL_CODE;
	return 0;
}

static int sc850sl_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index || fse->code != SC850SL_CODE)
		return -EINVAL;
	fse->min_width = SC850SL_WIDTH;
	fse->max_width = SC850SL_WIDTH;
	fse->min_height = SC850SL_HEIGHT;
	fse->max_height = SC850SL_HEIGHT;
	return 0;
}

static const struct v4l2_subdev_core_ops sc850sl_core_ops = {
	.subscribe_event = v4l2_ctrl_subdev_subscribe_event,
	.unsubscribe_event = v4l2_event_subdev_unsubscribe,
};

static const struct v4l2_subdev_video_ops sc850sl_video_ops = {
	.s_stream = sc850sl_s_stream,
};

static const struct v4l2_subdev_pad_ops sc850sl_pad_ops = {
	.enum_mbus_code = sc850sl_enum_mbus_code,
	.enum_frame_size = sc850sl_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = v4l2_subdev_get_fmt,		/* there is one format */
};

static const struct v4l2_subdev_ops sc850sl_subdev_ops = {
	.core = &sc850sl_core_ops,
	.video = &sc850sl_video_ops,
	.pad = &sc850sl_pad_ops,
};

static const struct v4l2_subdev_internal_ops sc850sl_internal_ops = {
	.init_state = sc850sl_init_state,
};

static int sc850sl_init_ctrls(struct sc850sl *sensor)
{
	const struct v4l2_ctrl_ops *ops = &sc850sl_ctrl_ops;
	struct v4l2_ctrl_handler *h = &sensor->ctrls;
	struct v4l2_ctrl *ctrl;

	v4l2_ctrl_handler_init(h, 7);
	ctrl = v4l2_ctrl_new_int_menu(h, NULL, V4L2_CID_LINK_FREQ, 0, 0,
				      sc850sl_link_freqs);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	v4l2_ctrl_new_std(h, NULL, V4L2_CID_PIXEL_RATE, SC850SL_PIXEL_RATE,
			  SC850SL_PIXEL_RATE, 1, SC850SL_PIXEL_RATE);
	ctrl = v4l2_ctrl_new_std(h, NULL, V4L2_CID_HBLANK,
				 SC850SL_HTS - SC850SL_WIDTH,
				 SC850SL_HTS - SC850SL_WIDTH, 1,
				 SC850SL_HTS - SC850SL_WIDTH);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	/* Before VBLANK, whose handler changes the exposure's range. */
	sensor->exposure =
		v4l2_ctrl_new_std(h, ops, V4L2_CID_EXPOSURE, 2,
				  SC850SL_VTS_DEF - SC850SL_EXP_MARGIN, 1,
				  SC850SL_EXP_DEF);
	v4l2_ctrl_new_std(h, ops, V4L2_CID_VBLANK,
			  SC850SL_VTS_DEF - SC850SL_HEIGHT,
			  SC850SL_VTS_MAX - SC850SL_HEIGHT, 1,
			  SC850SL_VTS_DEF - SC850SL_HEIGHT);
	v4l2_ctrl_new_std(h, ops, V4L2_CID_ANALOGUE_GAIN, SC850SL_GAIN_MIN,
			  SC850SL_GAIN_MAX, 1, SC850SL_GAIN_MIN);
	v4l2_ctrl_new_std_menu_items(h, ops, V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(sc850sl_test_patterns) - 1, 0, 0,
				     sc850sl_test_patterns);
	sensor->sd.ctrl_handler = h;
	return h->error;
}

static int sc850sl_resume(struct device *dev)
{
	struct sc850sl *sensor = to_sc850sl(dev_get_drvdata(dev));
	int ret = clk_prepare_enable(sensor->xvclk);

	if (!ret)
		usleep_range(5000, 6000);
	return ret;
}

static int sc850sl_suspend(struct device *dev)
{
	struct sc850sl *sensor = to_sc850sl(dev_get_drvdata(dev));

	clk_disable_unprepare(sensor->xvclk);
	return 0;
}

static int sc850sl_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sc850sl *sensor;
	u64 id = 0;
	int ret;

	sensor = devm_kzalloc(dev, sizeof(*sensor), GFP_KERNEL);
	if (!sensor)
		return -ENOMEM;
	sensor->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(sensor->regmap))
		return PTR_ERR(sensor->regmap);
	sensor->xvclk = devm_clk_get(dev, NULL);
	if (IS_ERR(sensor->xvclk))
		return dev_err_probe(dev, PTR_ERR(sensor->xvclk), "clock\n");
	ret = clk_set_rate(sensor->xvclk, SC850SL_XVCLK);
	if (ret || clk_get_rate(sensor->xvclk) != SC850SL_XVCLK)
		return dev_err_probe(dev, ret ?: -EINVAL, "the clock is %lu Hz\n",
				     clk_get_rate(sensor->xvclk));

	v4l2_i2c_subdev_init(&sensor->sd, client, &sc850sl_subdev_ops);
	sensor->sd.internal_ops = &sc850sl_internal_ops;

	ret = sc850sl_resume(dev);
	if (ret)
		return ret;
	ret = cci_read(sensor->regmap, SC850SL_CHIP_ID, &id, NULL);
	if (ret || id != SC850SL_CHIP_ID_VAL) {
		ret = dev_err_probe(dev, ret ?: -ENODEV, "no SC850SL (ID %#llx)\n",
				    id);
		goto err_clk;
	}

	ret = sc850sl_init_ctrls(sensor);
	if (ret)
		goto err_ctrls;
	sensor->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	sensor->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	sensor->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&sensor->sd.entity, 1, &sensor->pad);
	if (ret)
		goto err_ctrls;
	ret = v4l2_subdev_init_finalize(&sensor->sd);
	if (ret)
		goto err_entity;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	ret = v4l2_async_register_subdev_sensor(&sensor->sd);
	if (ret)
		goto err_pm;
	pm_runtime_idle(dev);
	dev_info(dev, "SC850SL found\n");
	return 0;

err_pm:
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	v4l2_subdev_cleanup(&sensor->sd);
err_entity:
	media_entity_cleanup(&sensor->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(&sensor->ctrls);
err_clk:
	clk_disable_unprepare(sensor->xvclk);
	return ret;
}

static void sc850sl_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct sc850sl *sensor = to_sc850sl(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&sensor->ctrls);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		sc850sl_suspend(&client->dev);
	pm_runtime_set_suspended(&client->dev);
}

static DEFINE_RUNTIME_DEV_PM_OPS(sc850sl_pm_ops, sc850sl_suspend, sc850sl_resume,
				 NULL);

static const struct of_device_id sc850sl_of_match[] = {
	{ .compatible = "smartsens,sc850sl" },
	{ }
};
MODULE_DEVICE_TABLE(of, sc850sl_of_match);

static struct i2c_driver sc850sl_driver = {
	.driver = {
		.name = "sc850sl",
		.of_match_table = sc850sl_of_match,
		.pm = pm_ptr(&sc850sl_pm_ops),
	},
	.probe = sc850sl_probe,
	.remove = sc850sl_remove,
};
module_i2c_driver(sc850sl_driver);

MODULE_DESCRIPTION("SmartSens SC850SL image sensor");
MODULE_LICENSE("GPL");

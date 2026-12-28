// SPDX-License-Identifier: GPL-2.0
/*
 * ztl-panel/B/panel-ztl-b.c
 *
 * 路线 B：自写 MIPI-DSI panel 驱动（ZTL 800x1280，ILI9881C 兼容屏）
 * 由顶层 Makefile（PANEL_ROUTE=B）通过 drivers-y += ztl-panel/B/ 编入内核，
 * 不依赖任何 CONFIG_DRM_PANEL_* 符号；与路线 A/C 共用同一份 DTS 与 compatible
 * "ztl,ili9881c-800x1280"。
 *
 * 行为与路线 A（drivers/gpu/drm/panel/panel-ztl-ili9881c.c）一致：
 *   - 4 lane、RGB888、video burst + LPM + NO_EOT_PACKET
 *   - 191 条初始化表，尾部顺序：page0 -> 0x11 -> 120ms -> 0x29 -> 120ms -> 0x35
 *   - 上电 -> prepare-delay -> 拉低复位(reset-delay) -> 释放(init-delay) -> init 表
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/gpio/consumer.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/property.h>
#include <linux/regulator/consumer.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include <video/mipi_display.h>

enum ztl_b_op {
	ZTL_B_SWITCH_PAGE,
	ZTL_B_COMMAND,
};

struct ztl_b_instr {
	enum ztl_b_op op;
	union arg {
		struct cmd {
			u8 cmd;
			u8 data;
		} cmd;
		u8 page;
	} arg;
};

struct ztl_b {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct regulator *power;
	struct gpio_desc *reset;
	unsigned int reset_delay_ms;
	unsigned int enable_delay_ms;
	unsigned int prepare_delay_ms;
	unsigned int unprepare_delay_ms;
	unsigned int disable_delay_ms;
	unsigned int init_delay_ms;
};

#define ZTL_B_SWITCH_PAGE(_page)		\
	{					\
		.op = ZTL_B_SWITCH_PAGE,	\
		.arg = { .page = (_page) },	\
	}

#define ZTL_B_CMD(_cmd, _data)			\
	{					\
		.op = ZTL_B_COMMAND,		\
		.arg = {			\
			.cmd = {		\
				.cmd = (_cmd),	\
				.data = (_data),\
			},			\
		},				\
	}

static const struct ztl_b_instr ztl_b_init[] = {
	ZTL_B_SWITCH_PAGE(3),
	ZTL_B_CMD(0x01, 0x00),
	ZTL_B_CMD(0x02, 0x00),
	ZTL_B_CMD(0x03, 0x53),
	ZTL_B_CMD(0x04, 0xd3),
	ZTL_B_CMD(0x05, 0x00),
	ZTL_B_CMD(0x06, 0x0d),
	ZTL_B_CMD(0x07, 0x08),
	ZTL_B_CMD(0x08, 0x00),
	ZTL_B_CMD(0x09, 0x00),
	ZTL_B_CMD(0x0a, 0x00),
	ZTL_B_CMD(0x0b, 0x00),
	ZTL_B_CMD(0x0c, 0x00),
	ZTL_B_CMD(0x0d, 0x00),
	ZTL_B_CMD(0x0e, 0x00),
	ZTL_B_CMD(0x0f, 0x28),
	ZTL_B_CMD(0x10, 0x28),
	ZTL_B_CMD(0x11, 0x00),
	ZTL_B_CMD(0x12, 0x00),
	ZTL_B_CMD(0x13, 0x00),
	ZTL_B_CMD(0x14, 0x00),
	ZTL_B_CMD(0x15, 0x00),
	ZTL_B_CMD(0x16, 0x00),
	ZTL_B_CMD(0x17, 0x00),
	ZTL_B_CMD(0x18, 0x00),
	ZTL_B_CMD(0x19, 0x00),
	ZTL_B_CMD(0x1a, 0x00),
	ZTL_B_CMD(0x1b, 0x00),
	ZTL_B_CMD(0x1c, 0x00),
	ZTL_B_CMD(0x1d, 0x00),
	ZTL_B_CMD(0x1e, 0x40),
	ZTL_B_CMD(0x1f, 0x80),
	ZTL_B_CMD(0x20, 0x06),
	ZTL_B_CMD(0x21, 0x01),
	ZTL_B_CMD(0x22, 0x00),
	ZTL_B_CMD(0x23, 0x00),
	ZTL_B_CMD(0x24, 0x00),
	ZTL_B_CMD(0x25, 0x00),
	ZTL_B_CMD(0x26, 0x00),
	ZTL_B_CMD(0x27, 0x00),
	ZTL_B_CMD(0x28, 0x33),
	ZTL_B_CMD(0x29, 0x33),
	ZTL_B_CMD(0x2a, 0x00),
	ZTL_B_CMD(0x2b, 0x00),
	ZTL_B_CMD(0x2c, 0x00),
	ZTL_B_CMD(0x2d, 0x00),
	ZTL_B_CMD(0x2e, 0x00),
	ZTL_B_CMD(0x2f, 0x00),
	ZTL_B_CMD(0x30, 0x00),
	ZTL_B_CMD(0x31, 0x00),
	ZTL_B_CMD(0x32, 0x00),
	ZTL_B_CMD(0x33, 0x00),
	ZTL_B_CMD(0x34, 0x03),
	ZTL_B_CMD(0x35, 0x00),
	ZTL_B_CMD(0x36, 0x00),
	ZTL_B_CMD(0x37, 0x00),
	ZTL_B_CMD(0x38, 0x96),
	ZTL_B_CMD(0x39, 0x00),
	ZTL_B_CMD(0x3a, 0x00),
	ZTL_B_CMD(0x3b, 0x00),
	ZTL_B_CMD(0x3c, 0x00),
	ZTL_B_CMD(0x3d, 0x00),
	ZTL_B_CMD(0x3e, 0x00),
	ZTL_B_CMD(0x3f, 0x00),
	ZTL_B_CMD(0x40, 0x00),
	ZTL_B_CMD(0x41, 0x00),
	ZTL_B_CMD(0x42, 0x00),
	ZTL_B_CMD(0x43, 0x00),
	ZTL_B_CMD(0x44, 0x00),
	ZTL_B_CMD(0x50, 0x00),
	ZTL_B_CMD(0x51, 0x23),
	ZTL_B_CMD(0x52, 0x45),
	ZTL_B_CMD(0x53, 0x67),
	ZTL_B_CMD(0x54, 0x89),
	ZTL_B_CMD(0x55, 0xab),
	ZTL_B_CMD(0x56, 0x01),
	ZTL_B_CMD(0x57, 0x23),
	ZTL_B_CMD(0x58, 0x45),
	ZTL_B_CMD(0x59, 0x67),
	ZTL_B_CMD(0x5a, 0x89),
	ZTL_B_CMD(0x5b, 0xab),
	ZTL_B_CMD(0x5c, 0xcd),
	ZTL_B_CMD(0x5d, 0xef),
	ZTL_B_CMD(0x5e, 0x00),
	ZTL_B_CMD(0x5f, 0x08),
	ZTL_B_CMD(0x60, 0x08),
	ZTL_B_CMD(0x61, 0x06),
	ZTL_B_CMD(0x62, 0x06),
	ZTL_B_CMD(0x63, 0x01),
	ZTL_B_CMD(0x64, 0x01),
	ZTL_B_CMD(0x65, 0x00),
	ZTL_B_CMD(0x66, 0x00),
	ZTL_B_CMD(0x67, 0x02),
	ZTL_B_CMD(0x68, 0x15),
	ZTL_B_CMD(0x69, 0x15),
	ZTL_B_CMD(0x6a, 0x14),
	ZTL_B_CMD(0x6b, 0x14),
	ZTL_B_CMD(0x6c, 0x0d),
	ZTL_B_CMD(0x6d, 0x0d),
	ZTL_B_CMD(0x6e, 0x0c),
	ZTL_B_CMD(0x6f, 0x0c),
	ZTL_B_CMD(0x70, 0x0f),
	ZTL_B_CMD(0x71, 0x0f),
	ZTL_B_CMD(0x72, 0x0e),
	ZTL_B_CMD(0x73, 0x0e),
	ZTL_B_CMD(0x74, 0x02),
	ZTL_B_CMD(0x75, 0x08),
	ZTL_B_CMD(0x76, 0x08),
	ZTL_B_CMD(0x77, 0x06),
	ZTL_B_CMD(0x78, 0x06),
	ZTL_B_CMD(0x79, 0x01),
	ZTL_B_CMD(0x7a, 0x01),
	ZTL_B_CMD(0x7b, 0x00),
	ZTL_B_CMD(0x7c, 0x00),
	ZTL_B_CMD(0x7d, 0x02),
	ZTL_B_CMD(0x7e, 0x15),
	ZTL_B_CMD(0x7f, 0x15),
	ZTL_B_CMD(0x80, 0x14),
	ZTL_B_CMD(0x81, 0x14),
	ZTL_B_CMD(0x82, 0x0d),
	ZTL_B_CMD(0x83, 0x0d),
	ZTL_B_CMD(0x84, 0x0c),
	ZTL_B_CMD(0x85, 0x0c),
	ZTL_B_CMD(0x86, 0x0f),
	ZTL_B_CMD(0x87, 0x0f),
	ZTL_B_CMD(0x88, 0x0e),
	ZTL_B_CMD(0x89, 0x0e),
	ZTL_B_CMD(0x8a, 0x02),
	ZTL_B_SWITCH_PAGE(4),
	ZTL_B_CMD(0x6e, 0x2b),
	ZTL_B_CMD(0x6f, 0x37),
	ZTL_B_CMD(0x3a, 0x24),
	ZTL_B_CMD(0x8d, 0x1a),
	ZTL_B_CMD(0x87, 0xba),
	ZTL_B_CMD(0xb2, 0xd1),
	ZTL_B_CMD(0x88, 0x0b),
	ZTL_B_CMD(0x38, 0x01),
	ZTL_B_CMD(0x39, 0x00),
	ZTL_B_CMD(0xb5, 0x02),
	ZTL_B_CMD(0x31, 0x25),
	ZTL_B_CMD(0x3b, 0x98),
	ZTL_B_SWITCH_PAGE(1),
	ZTL_B_CMD(0x22, 0x0a),
	ZTL_B_CMD(0x31, 0x00),
	ZTL_B_CMD(0x53, 0x3d),
	ZTL_B_CMD(0x55, 0x3d),
	ZTL_B_CMD(0x50, 0xb5),
	ZTL_B_CMD(0x51, 0xad),
	ZTL_B_CMD(0x60, 0x06),
	ZTL_B_CMD(0x62, 0x20),
	ZTL_B_CMD(0xa0, 0x00),
	ZTL_B_CMD(0xa1, 0x21),
	ZTL_B_CMD(0xa2, 0x35),
	ZTL_B_CMD(0xa3, 0x19),
	ZTL_B_CMD(0xa4, 0x1e),
	ZTL_B_CMD(0xa5, 0x33),
	ZTL_B_CMD(0xa6, 0x27),
	ZTL_B_CMD(0xa7, 0x26),
	ZTL_B_CMD(0xa8, 0xaf),
	ZTL_B_CMD(0xa9, 0x1b),
	ZTL_B_CMD(0xaa, 0x27),
	ZTL_B_CMD(0xab, 0x8d),
	ZTL_B_CMD(0xac, 0x1a),
	ZTL_B_CMD(0xad, 0x1b),
	ZTL_B_CMD(0xae, 0x50),
	ZTL_B_CMD(0xaf, 0x26),
	ZTL_B_CMD(0xb0, 0x2b),
	ZTL_B_CMD(0xb1, 0x54),
	ZTL_B_CMD(0xb2, 0x5e),
	ZTL_B_CMD(0xb3, 0x23),
	ZTL_B_CMD(0xc0, 0x00),
	ZTL_B_CMD(0xc1, 0x21),
	ZTL_B_CMD(0xc2, 0x35),
	ZTL_B_CMD(0xc3, 0x19),
	ZTL_B_CMD(0xc4, 0x1e),
	ZTL_B_CMD(0xc5, 0x33),
	ZTL_B_CMD(0xc6, 0x27),
	ZTL_B_CMD(0xc7, 0x26),
	ZTL_B_CMD(0xc8, 0xaf),
	ZTL_B_CMD(0xc9, 0x1b),
	ZTL_B_CMD(0xca, 0x27),
	ZTL_B_CMD(0xcb, 0x8d),
	ZTL_B_CMD(0xcc, 0x1a),
	ZTL_B_CMD(0xcd, 0x1b),
	ZTL_B_CMD(0xce, 0x50),
	ZTL_B_CMD(0xcf, 0x26),
	ZTL_B_CMD(0xd0, 0x2b),
	ZTL_B_CMD(0xd1, 0x54),
	ZTL_B_CMD(0xd2, 0x5e),
	ZTL_B_CMD(0xd3, 0x23),
	ZTL_B_SWITCH_PAGE(0),
};

static const struct drm_display_mode ztl_b_default_mode = {
	.clock = 67000,
	.hdisplay = 800, .hsync_start = 800 + 12, .hsync_end = 800 + 12 + 24,
	.htotal = 800 + 12 + 24 + 24,
	.vdisplay = 1280, .vsync_start = 1280 + 7, .vsync_end = 1280 + 7 + 2,
	.vtotal = 1280 + 7 + 2 + 9,
	.width_mm = 94, .height_mm = 151,
	/* 与 5.10 参考 DTS 的 hsync-active=<0>; vsync-active=<0> 对齐：
	 * dw-mipi-dsi 据此置位 DSI_DPI_CFG_POL 的 HSYNC_ACTIVE_LOW/VSYNC_ACTIVE_LOW，
	 * 缺少这两个 flag 会导致左边缘竖彩线。
	 */
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

static inline struct ztl_b *panel_to_ztl_b(struct drm_panel *panel)
{
	return container_of(panel, struct ztl_b, panel);
}

static int ztl_b_switch_page(struct mipi_dsi_device *dsi, u8 page)
{
	u8 buf[4] = { 0xff, 0x98, 0x81, page };
	ssize_t ret;

	ret = mipi_dsi_dcs_write_buffer(dsi, buf, sizeof(buf));
	return ret < 0 ? (int)ret : 0;
}

static int ztl_b_send_cmd(struct mipi_dsi_device *dsi, u8 cmd, u8 data)
{
	u8 buf[2] = { cmd, data };
	ssize_t ret;

	ret = mipi_dsi_dcs_write_buffer(dsi, buf, sizeof(buf));
	return ret < 0 ? (int)ret : 0;
}

static int ztl_b_prepare(struct drm_panel *panel)
{
	struct ztl_b *ctx = panel_to_ztl_b(panel);
	struct mipi_dsi_device *dsi = ctx->dsi;
	unsigned int i;
	int ret;

	ret = regulator_enable(ctx->power);
	if (ret)
		return ret;

	msleep(ctx->prepare_delay_ms);

	if (ctx->reset) {
		/* reset-gpios 为 GPIO_ACTIVE_LOW：逻辑 1 拉低复位，0 释放 */
		gpiod_set_value_cansleep(ctx->reset, 1);
		msleep(ctx->reset_delay_ms);
		gpiod_set_value_cansleep(ctx->reset, 0);
		msleep(ctx->init_delay_ms);
	} else {
		ret = mipi_dsi_dcs_soft_reset(dsi);
		if (ret < 0)
			goto err_disable_power;
		msleep(120);
	}

	for (i = 0; i < ARRAY_SIZE(ztl_b_init); i++) {
		const struct ztl_b_instr *instr = &ztl_b_init[i];

		if (instr->op == ZTL_B_SWITCH_PAGE)
			ret = ztl_b_switch_page(dsi, instr->arg.page);
		else
			ret = ztl_b_send_cmd(dsi, instr->arg.cmd.cmd,
					     instr->arg.cmd.data);
		if (ret < 0) {
			dev_err(&dsi->dev, "init instruction %u failed: %d\n", i, ret);
			goto err_disable_power;
		}
	}

	ret = ztl_b_switch_page(dsi, 0);
	if (ret < 0)
		goto err_disable_power;

	ret = mipi_dsi_dcs_exit_sleep_mode(dsi);
	if (ret < 0)
		goto err_disable_power;
	msleep(120);

	ret = mipi_dsi_dcs_set_display_on(dsi);
	if (ret < 0)
		goto err_disable_power;
	msleep(120);

	ret = mipi_dsi_dcs_set_tear_on(dsi, MIPI_DSI_DCS_TEAR_MODE_VBLANK);
	if (ret < 0)
		goto err_disable_power;

	return 0;

err_disable_power:
	regulator_disable(ctx->power);
	return ret;
}

static int ztl_b_unprepare(struct drm_panel *panel)
{
	struct ztl_b *ctx = panel_to_ztl_b(panel);

	mipi_dsi_dcs_set_display_off(ctx->dsi);
	mipi_dsi_dcs_enter_sleep_mode(ctx->dsi);
	regulator_disable(ctx->power);
	if (ctx->reset)
		gpiod_set_value_cansleep(ctx->reset, 1);
	msleep(ctx->unprepare_delay_ms);

	return 0;
}

static int ztl_b_enable(struct drm_panel *panel)
{
	struct ztl_b *ctx = panel_to_ztl_b(panel);

	msleep(ctx->enable_delay_ms);
	return 0;
}

static int ztl_b_disable(struct drm_panel *panel)
{
	struct ztl_b *ctx = panel_to_ztl_b(panel);

	msleep(ctx->disable_delay_ms);
	return 0;
}

static int ztl_b_get_modes(struct drm_panel *panel,
			   struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ztl_b_default_mode);
	if (!mode)
		return -ENOMEM;

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = ztl_b_default_mode.width_mm;
	connector->display_info.height_mm = ztl_b_default_mode.height_mm;
	connector->display_info.subpixel_order = SubPixelHorizontalRGB;

	return 1;
}

static const struct drm_panel_funcs ztl_b_funcs = {
	.prepare	= ztl_b_prepare,
	.unprepare	= ztl_b_unprepare,
	.enable		= ztl_b_enable,
	.disable	= ztl_b_disable,
	.get_modes	= ztl_b_get_modes,
};

static int ztl_b_probe(struct mipi_dsi_device *dsi)
{
	struct ztl_b *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(&dsi->dev, struct ztl_b, panel, &ztl_b_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	mipi_dsi_set_drvdata(dsi, ctx);
	ctx->dsi = dsi;

	ctx->power = devm_regulator_get(&dsi->dev, "power");
	if (IS_ERR(ctx->power))
		return dev_err_probe(&dsi->dev, PTR_ERR(ctx->power),
				     "Couldn't get power regulator\n");

	ctx->reset = devm_gpiod_get_optional(&dsi->dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset))
		return dev_err_probe(&dsi->dev, PTR_ERR(ctx->reset),
				     "Couldn't get reset GPIO\n");

	/* 缺省延时与 5.10 参考面板一致，可由 DT 覆盖 */
	ctx->reset_delay_ms = 100;
	ctx->enable_delay_ms = 60;
	ctx->prepare_delay_ms = 60;
	ctx->unprepare_delay_ms = 60;
	ctx->disable_delay_ms = 60;
	ctx->init_delay_ms = 80;
	device_property_read_u32(&dsi->dev, "reset-delay-ms", &ctx->reset_delay_ms);
	device_property_read_u32(&dsi->dev, "enable-delay-ms", &ctx->enable_delay_ms);
	device_property_read_u32(&dsi->dev, "prepare-delay-ms", &ctx->prepare_delay_ms);
	device_property_read_u32(&dsi->dev, "unprepare-delay-ms", &ctx->unprepare_delay_ms);
	device_property_read_u32(&dsi->dev, "disable-delay-ms", &ctx->disable_delay_ms);
	device_property_read_u32(&dsi->dev, "init-delay-ms", &ctx->init_delay_ms);

	ctx->panel.prepare_prev_first = true;

	ret = drm_panel_of_backlight(&ctx->panel);
	if (ret)
		return ret;

	drm_panel_add(&ctx->panel);

	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_NO_EOT_PACKET;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->lanes = 4;

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void ztl_b_remove(struct mipi_dsi_device *dsi)
{
	struct ztl_b *ctx = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id ztl_b_of_match[] = {
	{ .compatible = "ztl,ili9881c-800x1280" },
	{ }
};
MODULE_DEVICE_TABLE(of, ztl_b_of_match);

static struct mipi_dsi_driver ztl_b_dsi_driver = {
	.probe	= ztl_b_probe,
	.remove	= ztl_b_remove,
	.driver	= {
		.name		= "panel-ztl-b-dsi",
		.of_match_table	= ztl_b_of_match,
	},
};
module_mipi_dsi_driver(ztl_b_dsi_driver);

MODULE_AUTHOR("ZTL");
MODULE_DESCRIPTION("ZTL 800x1280 ILI9881C-compatible DSI panel (route B)");
MODULE_LICENSE("GPL v2");

// SPDX-License-Identifier: GPL-2.0
/*
 * ztl-panel/C/panel-ztl-c.c
 *
 * 路线 C：从零自写的 ZTL 800x1280 MIPI-DSI panel 驱动（ILI9881C 兼容初始化）。
 * PANEL_ROUTE=C 时由顶层 Makefile 的 drivers-y += ztl-panel/C/ 编入内核（built-in），
 * 不依赖任何 CONFIG_DRM_PANEL_* 符号，与路线 A/B 共用 DTS，同一 compatible
 * "ztl,ili9881c-800x1280"。
 *
 * 与路线 B 的差别（只是组织方式不同，对外行为一致）：
 *   - 初始化表不再用“结构体数组 + 每条枚举”，而是一段扁平的 DSI 字节流：
 *       * 切页 = 4 字节  FF 98 81 <page>
 *       * 命令 = 2 字节  <cmd> <data>
 *     初始化表中不存在 cmd == 0xff 的普通命令，因此用首字节 0xff 区分两种记录；
 *   - 发送流程统一走 ztl_c_write()，每次检查返回值；
 *   - 表尾已含切回 page0，prepare 中不再重复切页。
 *
 * 上电时序与 A/B 一致：
 *   power on -> prepare-delay -> 拉低复位(reset-delay) -> 释放(init-delay)
 *   -> 191 条初始化 -> 0x11(120ms) -> 0x29(120ms) -> 0x35(tear on)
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

#define ZTL_C_PAGE_TAG		0xff
#define ZTL_C_PAGE_LEN		4
#define ZTL_C_CMD_LEN		2

struct ztl_c_panel {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct regulator *vcc;
	struct gpio_desc *rst;
	u32 reset_ms;
	u32 enable_ms;
	u32 prepare_ms;
	u32 unprepare_ms;
	u32 disable_ms;
	u32 init_ms;
};

/*
 * 初始化字节流（191 条记录，与路线 A 的 ztl_800x1280_init[] 逐条一致）：
 *   切页：0xff 0x98 0x81 <page>（page 依次为 3 / 4 / 1 / 0）
 *   命令：<cmd> <data>
 */
static const u8 ztl_c_init_seq[] = {
	0xff, 0x98, 0x81, 0x03, 0x01, 0x00, 0x02, 0x00,
	0x03, 0x53, 0x04, 0xd3, 0x05, 0x00, 0x06, 0x0d,
	0x07, 0x08, 0x08, 0x00, 0x09, 0x00, 0x0a, 0x00,
	0x0b, 0x00, 0x0c, 0x00, 0x0d, 0x00, 0x0e, 0x00,
	0x0f, 0x28, 0x10, 0x28, 0x11, 0x00, 0x12, 0x00,
	0x13, 0x00, 0x14, 0x00, 0x15, 0x00, 0x16, 0x00,
	0x17, 0x00, 0x18, 0x00, 0x19, 0x00, 0x1a, 0x00,
	0x1b, 0x00, 0x1c, 0x00, 0x1d, 0x00, 0x1e, 0x40,
	0x1f, 0x80, 0x20, 0x06, 0x21, 0x01, 0x22, 0x00,
	0x23, 0x00, 0x24, 0x00, 0x25, 0x00, 0x26, 0x00,
	0x27, 0x00, 0x28, 0x33, 0x29, 0x33, 0x2a, 0x00,
	0x2b, 0x00, 0x2c, 0x00, 0x2d, 0x00, 0x2e, 0x00,
	0x2f, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00,
	0x33, 0x00, 0x34, 0x03, 0x35, 0x00, 0x36, 0x00,
	0x37, 0x00, 0x38, 0x96, 0x39, 0x00, 0x3a, 0x00,
	0x3b, 0x00, 0x3c, 0x00, 0x3d, 0x00, 0x3e, 0x00,
	0x3f, 0x00, 0x40, 0x00, 0x41, 0x00, 0x42, 0x00,
	0x43, 0x00, 0x44, 0x00, 0x50, 0x00, 0x51, 0x23,
	0x52, 0x45, 0x53, 0x67, 0x54, 0x89, 0x55, 0xab,
	0x56, 0x01, 0x57, 0x23, 0x58, 0x45, 0x59, 0x67,
	0x5a, 0x89, 0x5b, 0xab, 0x5c, 0xcd, 0x5d, 0xef,
	0x5e, 0x00, 0x5f, 0x08, 0x60, 0x08, 0x61, 0x06,
	0x62, 0x06, 0x63, 0x01, 0x64, 0x01, 0x65, 0x00,
	0x66, 0x00, 0x67, 0x02, 0x68, 0x15, 0x69, 0x15,
	0x6a, 0x14, 0x6b, 0x14, 0x6c, 0x0d, 0x6d, 0x0d,
	0x6e, 0x0c, 0x6f, 0x0c, 0x70, 0x0f, 0x71, 0x0f,
	0x72, 0x0e, 0x73, 0x0e, 0x74, 0x02, 0x75, 0x08,
	0x76, 0x08, 0x77, 0x06, 0x78, 0x06, 0x79, 0x01,
	0x7a, 0x01, 0x7b, 0x00, 0x7c, 0x00, 0x7d, 0x02,
	0x7e, 0x15, 0x7f, 0x15, 0x80, 0x14, 0x81, 0x14,
	0x82, 0x0d, 0x83, 0x0d, 0x84, 0x0c, 0x85, 0x0c,
	0x86, 0x0f, 0x87, 0x0f, 0x88, 0x0e, 0x89, 0x0e,
	0x8a, 0x02, 0xff, 0x98, 0x81, 0x04, 0x6e, 0x2b,
	0x6f, 0x37, 0x3a, 0x24, 0x8d, 0x1a, 0x87, 0xba,
	0xb2, 0xd1, 0x88, 0x0b, 0x38, 0x01, 0x39, 0x00,
	0xb5, 0x02, 0x31, 0x25, 0x3b, 0x98, 0xff, 0x98,
	0x81, 0x01, 0x22, 0x0a, 0x31, 0x00, 0x53, 0x3d,
	0x55, 0x3d, 0x50, 0xb5, 0x51, 0xad, 0x60, 0x06,
	0x62, 0x20, 0xa0, 0x00, 0xa1, 0x21, 0xa2, 0x35,
	0xa3, 0x19, 0xa4, 0x1e, 0xa5, 0x33, 0xa6, 0x27,
	0xa7, 0x26, 0xa8, 0xaf, 0xa9, 0x1b, 0xaa, 0x27,
	0xab, 0x8d, 0xac, 0x1a, 0xad, 0x1b, 0xae, 0x50,
	0xaf, 0x26, 0xb0, 0x2b, 0xb1, 0x54, 0xb2, 0x5e,
	0xb3, 0x23, 0xc0, 0x00, 0xc1, 0x21, 0xc2, 0x35,
	0xc3, 0x19, 0xc4, 0x1e, 0xc5, 0x33, 0xc6, 0x27,
	0xc7, 0x26, 0xc8, 0xaf, 0xc9, 0x1b, 0xca, 0x27,
	0xcb, 0x8d, 0xcc, 0x1a, 0xcd, 0x1b, 0xce, 0x50,
	0xcf, 0x26, 0xd0, 0x2b, 0xd1, 0x54, 0xd2, 0x5e,
	0xd3, 0x23, 0xff, 0x98, 0x81, 0x00,
};

static const struct drm_display_mode ztl_c_mode = {
	.clock		= 67000,
	.hdisplay	= 800,
	.hsync_start	= 800 + 12,
	.hsync_end	= 800 + 12 + 24,
	.htotal		= 800 + 12 + 24 + 24,
	.vdisplay	= 1280,
	.vsync_start	= 1280 + 7,
	.vsync_end	= 1280 + 7 + 2,
	.vtotal		= 1280 + 7 + 2 + 9,
	.width_mm	= 94,
	.height_mm	= 151,
	/* 与 5.10 参考 DTS 的 hsync-active=<0> / vsync-active=<0> 对齐：
	 * dw-mipi-dsi 据此把 DSI_DPI_CFG_POL 的 HSYNC/VSYNC 设为 active-low，
	 * 缺这两个 flag 会在左边缘出现竖彩线。
	 */
	.flags		= DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

static struct ztl_c_panel *panel_to_ztl_c(struct drm_panel *panel)
{
	return container_of(panel, struct ztl_c_panel, panel);
}

static int ztl_c_write(struct mipi_dsi_device *dsi, const u8 *buf, size_t len)
{
	ssize_t ret;

	ret = mipi_dsi_dcs_write_buffer(dsi, buf, len);
	return ret < 0 ? (int)ret : 0;
}

static int ztl_c_run_init_seq(struct mipi_dsi_device *dsi)
{
	size_t off = 0;
	size_t len;
	int ret;

	while (off < sizeof(ztl_c_init_seq)) {
		if (ztl_c_init_seq[off] == ZTL_C_PAGE_TAG) {
			len = ZTL_C_PAGE_LEN;
			if (off + len > sizeof(ztl_c_init_seq))
				return -EINVAL;
		} else {
			len = ZTL_C_CMD_LEN;
			if (off + len > sizeof(ztl_c_init_seq))
				return -EINVAL;
		}

		ret = ztl_c_write(dsi, &ztl_c_init_seq[off], len);
		if (ret)
			return ret;
		off += len;
	}

	return 0;
}

static int ztl_c_prepare(struct drm_panel *panel)
{
	struct ztl_c_panel *priv = panel_to_ztl_c(panel);
	struct mipi_dsi_device *dsi = priv->dsi;
	int ret;

	ret = regulator_enable(priv->vcc);
	if (ret)
		return ret;

	msleep(priv->prepare_ms);

	if (priv->rst) {
		/* reset-gpios 为 GPIO_ACTIVE_LOW：逻辑 1 = 拉低复位，0 = 释放 */
		gpiod_set_value_cansleep(priv->rst, 1);
		msleep(priv->reset_ms);
		gpiod_set_value_cansleep(priv->rst, 0);
		msleep(priv->init_ms);
	} else {
		ret = mipi_dsi_dcs_soft_reset(dsi);
		if (ret < 0)
			goto err_vcc;
		msleep(120);
	}

	ret = ztl_c_run_init_seq(dsi);
	if (ret)
		goto err_vcc;

	ret = mipi_dsi_dcs_exit_sleep_mode(dsi);
	if (ret < 0)
		goto err_vcc;
	msleep(120);

	ret = mipi_dsi_dcs_set_display_on(dsi);
	if (ret < 0)
		goto err_vcc;
	msleep(120);

	ret = mipi_dsi_dcs_set_tear_on(dsi, MIPI_DSI_DCS_TEAR_MODE_VBLANK);
	if (ret < 0)
		goto err_vcc;

	return 0;

err_vcc:
	regulator_disable(priv->vcc);
	return ret;
}

static int ztl_c_unprepare(struct drm_panel *panel)
{
	struct ztl_c_panel *priv = panel_to_ztl_c(panel);
	struct mipi_dsi_device *dsi = priv->dsi;

	mipi_dsi_dcs_set_display_off(dsi);
	mipi_dsi_dcs_enter_sleep_mode(dsi);
	regulator_disable(priv->vcc);
	if (priv->rst)
		gpiod_set_value_cansleep(priv->rst, 1);
	msleep(priv->unprepare_ms);

	return 0;
}

static int ztl_c_enable(struct drm_panel *panel)
{
	struct ztl_c_panel *priv = panel_to_ztl_c(panel);

	msleep(priv->enable_ms);
	return 0;
}

static int ztl_c_disable(struct drm_panel *panel)
{
	struct ztl_c_panel *priv = panel_to_ztl_c(panel);

	msleep(priv->disable_ms);
	return 0;
}

static int ztl_c_get_modes(struct drm_panel *panel,
			   struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ztl_c_mode);
	if (!mode)
		return -ENOMEM;

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = ztl_c_mode.width_mm;
	connector->display_info.height_mm = ztl_c_mode.height_mm;
	connector->display_info.subpixel_order = SubPixelHorizontalRGB;

	return 1;
}

static const struct drm_panel_funcs ztl_c_panel_funcs = {
	.prepare	= ztl_c_prepare,
	.unprepare	= ztl_c_unprepare,
	.enable		= ztl_c_enable,
	.disable	= ztl_c_disable,
	.get_modes	= ztl_c_get_modes,
};

static void ztl_c_read_delays(struct device *dev, struct ztl_c_panel *priv)
{
	priv->reset_ms = 100;
	priv->enable_ms = 60;
	priv->prepare_ms = 60;
	priv->unprepare_ms = 60;
	priv->disable_ms = 60;
	priv->init_ms = 80;

	device_property_read_u32(dev, "reset-delay-ms", &priv->reset_ms);
	device_property_read_u32(dev, "enable-delay-ms", &priv->enable_ms);
	device_property_read_u32(dev, "prepare-delay-ms", &priv->prepare_ms);
	device_property_read_u32(dev, "unprepare-delay-ms", &priv->unprepare_ms);
	device_property_read_u32(dev, "disable-delay-ms", &priv->disable_ms);
	device_property_read_u32(dev, "init-delay-ms", &priv->init_ms);
}

static int ztl_c_probe(struct mipi_dsi_device *dsi)
{
	struct ztl_c_panel *priv;
	int ret;

	priv = devm_drm_panel_alloc(&dsi->dev, struct ztl_c_panel, panel,
				    &ztl_c_panel_funcs,
				    DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(priv))
		return PTR_ERR(priv);

	mipi_dsi_set_drvdata(dsi, priv);
	priv->dsi = dsi;

	priv->vcc = devm_regulator_get(&dsi->dev, "power");
	if (IS_ERR(priv->vcc))
		return dev_err_probe(&dsi->dev, PTR_ERR(priv->vcc),
				     "ztl-c: power regulator not available\n");

	priv->rst = devm_gpiod_get_optional(&dsi->dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(priv->rst))
		return dev_err_probe(&dsi->dev, PTR_ERR(priv->rst),
				     "ztl-c: reset gpio not available\n");

	ztl_c_read_delays(&dsi->dev, priv);

	priv->panel.prepare_prev_first = true;

	ret = drm_panel_of_backlight(&priv->panel);
	if (ret)
		return ret;

	drm_panel_add(&priv->panel);

	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_NO_EOT_PACKET;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->lanes = 4;

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&priv->panel);
		return ret;
	}

	dev_info(&dsi->dev,
		 "ztl-c: 800x1280 panel attached (4 lanes, RGB888, burst+LPM)\n");

	return 0;
}

static void ztl_c_remove(struct mipi_dsi_device *dsi)
{
	struct ztl_c_panel *priv = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&priv->panel);
}

static const struct of_device_id ztl_c_of_match[] = {
	{ .compatible = "ztl,ili9881c-800x1280" },
	{ }
};
MODULE_DEVICE_TABLE(of, ztl_c_of_match);

static struct mipi_dsi_driver ztl_c_driver = {
	.probe		= ztl_c_probe,
	.remove		= ztl_c_remove,
	.driver		= {
		.name		= "panel-ztl-c-dsi",
		.of_match_table	= ztl_c_of_match,
	},
};
module_mipi_dsi_driver(ztl_c_driver);

MODULE_AUTHOR("ZTL");
MODULE_DESCRIPTION("ZTL 800x1280 ILI9881C-compatible DSI panel (route C)");
MODULE_LICENSE("GPL v2");

# 路线 B —— 自写 panel 驱动（仿写，作为 C 的基础）

> **状态（2026-12-27 16:48）：已完成并实板验证通过。** 驱动实现位于本目录 `panel-ztl-b.c`（518 行，驱动名 `panel-ztl-b-dsi`），内核 `#16 SMP PREEMPT Sun Dec 27 16:36:50 CST 2026` 烧板后 `/sys/bus/mipi-dsi/drivers/panel-ztl-b-dsi` 存在、`card0-DSI-1/status=connected`，纯红全屏正常（无光标、无边缘彩线），回读 md5 与写入一致。下面内容保留作为实现约定和路线 C 的参考。

- 开关：`kernel-7.3.8/panel_route.conf` 里 `PANEL_ROUTE=B`（**当前已是 B**）。
- 在**本目录**写你的驱动代码（`*.c` / `*.h` 直接放这里，Makefile 会自动编）。
- 目的：对照现成驱动仿写，熟悉 Linux DRM panel / MIPI DSI 驱动套路，为路线 C 打基础。
- 可参考的模板（只读参考，不要改它们）：
  - 路线 A 的完整实现：`drivers/gpu/drm/panel/panel-ztl-ili9881c.c`
    （已实板点亮验证，直接对照它写 B 最靠谱）
  - `drivers/gpu/drm/panel/panel-raydium-rm67200.c`（7.3.8 现成 DSI panel，结构最接近）
  - `drivers/gpu/drm/panel/panel-ilitek-ili9881c.c`（7.3.8 现成 ILI9881C 驱动，原文件保持不动）
  - 参考内核：`~/ztl/kernel-zhengdianyuanzi`（5.10，`simple-panel-dsi` 方案）

## 当前配置状态（已由 A 切到 B）

已完成，无需再手动切换：

1. `panel_route.conf`：`PANEL_ROUTE=B`（顶层 Makefile 会打印 `[ztl-panel] PANEL_ROUTE=B`，并自动把本目录所有 `.c` 以 `drivers-y` 编入 `Image`）。
2. `arch/arm64/configs/rk3568_minimal_defconfig` 与 `.config`：`# CONFIG_DRM_PANEL_ZTL_ILI9881C is not set`（路线 A 驱动的 `CONFIG` 已关闭，避免两个驱动争同一个 compatible）。
3. 配置备份在 `arch/arm64/configs/屏幕配置方案/`：
   - `A/rk3568_minimal_defconfig`：A 方案原配置（回退用）
   - `B/rk3568_minimal_defconfig`、`C/rk3568_minimal_defconfig`：已关 A 的配置，与当前一致
4. 不需要为本目录新增任何 `CONFIG_*` 符号：`CONFIG_DRM_PANEL`、`CONFIG_DRM_MIPI_DSI`、`CONFIG_DRM_KMS_HELPER` 已由 `DRM_ROCKCHIP` 等 `select` 为 `y`；`FB_DEVICE`、`DEVTMPFS`、`BACKLIGHT_CLASS_DEVICE`、触摸三项均保持开启。
5. **DTS 已经适配好，不需要改**（A/B/C 共用同一份、同一个 compatible）。

回退 A：把 `屏幕配置方案/A/rk3568_minimal_defconfig` 拷回 `arch/arm64/configs/rk3568_minimal_defconfig`，`.config` 恢复 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`，`panel_route.conf` 改回 `PANEL_ROUTE=A`。

## 编写约定

- 建议文件名：`panel-ztl-b.c`（多文件也行，本目录所有 `.c` 都会被编进去；**不要留编译不过的临时 `.c`**）。
- **compatible 必须与路线 A/C 相同**：`"ztl,ili9881c-800x1280"`
  （三条路线共用一份 DTS，不要用 `ztl,panel-b` 之类的私有串）。
- 驱动名用唯一的，例如 `.name = "panel-ztl-b-dsi"`，方便从 dmesg 区分。
- 共用的 DT 属性（当前 `rk3568-evb1-v10.dts` 的 `panel@0`）：

  | 属性 | 当前值 | 说明 |
  |---|---|---|
  | `power-supply` | `<&vcc3v3_lcd0_n>` | 3.3V LCD 供电（**不是 `vcc5v0_sys`**），与触摸共用；DTS 已加 `regulator-boot-on/always-on` |
  | `reset-gpios` | `<&gpio2 RK_PC1 GPIO_ACTIVE_LOW>` | **低有效**，`gpiod_set_value(1)` = 拉低复位，`0` = 释放 |
  | `backlight` | `<&backlight>` | 用 `drm_panel_of_backlight()` 对接 |
  | `reset-delay-ms` | 100 | 保持复位时间 |
  | `prepare-delay-ms` | 60 | 上电后等待 |
  | `init-delay-ms` | 80 | 释放复位后、发初始化表前 |
  | `enable-delay-ms` / `disable-delay-ms` / `unprepare-delay-ms` | 60 | 各自阶段延时 |

  延时属性建议统一用 `device_property_read_u32()` 读取，缺省值 100/60/60/60/60/80（顺序：reset/prepare/init/enable/disable/unprepare）。

- 全局供电前提（DTS 已完成，不在 B 驱动里）：RK809 `vdda0v9_image`(LDO1)、`vcca1v8_image`(LDO9) 已 `regulator-always-on/boot-on`，否则 D-PHY 模拟供电会在 late cleanup 被关、DSI 命令超时 `-110`。B 驱动按正常流程 `regulator_enable(ctx->power)` 即可。

## 必须与 A 对齐的关键数据（抄错就会黑屏或边缘亮线）

**mode：**

```c
static const struct drm_display_mode ztl_b_mode = {
    .clock = 67000,
    .hdisplay = 800, .hsync_start = 812, .hsync_end = 836, .htotal = 860,
    .vdisplay = 1280, .vsync_start = 1287, .vsync_end = 1289, .vtotal = 1298,
    .width_mm = 94, .height_mm = 151,
    .flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,  /* 不能漏，漏了左边缘有彩线 */
};
```

**DSI 参数：**

- `dsi->lanes = 4`
- `dsi->format = MIPI_DSI_FMT_RGB888`
- `dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST | MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_NO_EOT_PACKET`
- 注意 7.3.8 里叫 `MIPI_DSI_MODE_NO_EOT_PACKET`（没有 `MIPI_DSI_MODE_EOT_PACKET`）

**初始化表：** 共 191 条，顺序不能变；切页发 4 字节 `FF 98 81 page`，普通命令发 2 字节 `cmd data`；末尾顺序必须是 `切回 page0 → 0x11 → 延时 → 0x29 → 延时 → 0x35`。数据本体可直接对照 A 文件 `ztl_800x1280_init[]`（或参考 DTS 的 `panel-init-sequence`）。

- 切页/普通命令都可以直接走 `mipi_dsi_dcs_write_buffer(dsi, buf, len)`。
- 睡眠/退出睡眠/开显示：`mipi_dsi_dcs_exit_sleep_mode()`、`mipi_dsi_dcs_set_display_on()`、`mipi_dsi_dcs_set_tear_on(dsi, MIPI_DSI_DCS_TEAR_MODE_VBLANK)`。

## prepare / unprepare 流程（A 路线实测可用）

**prepare：**

1. `regulator_enable(ctx->power)`，失败直接返回
2. `msleep(prepare_delay_ms)`（60ms）
3. 复位：`gpiod_set_value_cansleep(ctx->reset, 1)`（拉低）→ `msleep(reset_delay_ms)`（100ms）→ `gpiod_set_value_cansleep(ctx->reset, 0)`（释放）→ `msleep(init_delay_ms)`（80ms）
4. 遍历 191 条 init 表：切页发 4 字节，其余发 2 字节；任一失败则回滚并返回错误
5. `mipi_dsi_dcs_exit_sleep_mode(dsi)` → `msleep(120)`
6. `mipi_dsi_dcs_set_display_on(dsi)` → `msleep(120)`
7. `mipi_dsi_dcs_set_tear_on(dsi, MIPI_DSI_DCS_TEAR_MODE_VBLANK)`

**unprepare：**

1. `mipi_dsi_dcs_set_display_off(dsi)`
2. `mipi_dsi_dcs_enter_sleep_mode(dsi)`
3. `regulator_disable(ctx->power)`
4. `gpiod_set_value_cansleep(ctx->reset, 1)`（重新拉低）
5. `msleep(unprepare_delay_ms)`

`enable` / `disable` 只做对应的 `msleep(enable_delay_ms)` / `msleep(disable_delay_ms)` 即可。

## probe / remove 要点

```c
ctx = devm_drm_panel_alloc(&dsi->dev, struct ztl_b_panel, panel,
                           &ztl_b_panel_funcs, DRM_MODE_CONNECTOR_DSI);
mipi_dsi_set_drvdata(dsi, ctx);
ctx->dsi = dsi;

ctx->power = devm_regulator_get(&dsi->dev, "power");   /* 失败 return dev_err_probe */
ctx->reset = devm_gpiod_get_optional(&dsi->dev, "reset", GPIOD_OUT_LOW);
/* device_property_read_u32 读取 6 个延时，缺省 100/60/60/60/60/80 */

ctx->panel.prepare_prev_first = true;

ret = drm_panel_of_backlight(&ctx->panel);
if (ret)
    return ret;                 /* -EPROBE_DEFER 必须原样返回，让内核重试 */

drm_panel_add(&ctx->panel);

dsi->mode_flags = ...;          /* 见上 */
dsi->format = MIPI_DSI_FMT_RGB888;
dsi->lanes = 4;
return mipi_dsi_attach(dsi);
```

- 7.3.8 的 `.remove` 返回 `void`：里面调用 `mipi_dsi_detach(dsi)` 和 `drm_panel_remove(&ctx->panel)`。
- `get_modes`：`drm_mode_duplicate` → `drm_mode_set_name` → `mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED` → `drm_mode_probed_add`，设置 `connector->display_info.width_mm/height_mm`，返回 1。
- `backlight` 节点已在 DTS 配好 `enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>`，驱动侧用 `drm_panel_of_backlight()` 即可，不需要再碰背光使能脚。

## 编译与验证

```bash
cd ~/ztl && ./build.sh k738
# make 第一行应打印 [ztl-panel] PANEL_ROUTE=B，日志里应出现 ztl-panel/B/panel-ztl-b.o
./build.sh linux-updateimg
```

板端检查：

```sh
dmesg | grep -iE 'ztl|panel|dsi|drm' | tail -n 40
cat /sys/class/drm/card0-DSI-1/status      # connected
cat /sys/class/drm/card0-DSI-1/enabled     # enabled
cat /proc/fb                               # 0 rockchipdrmfb
echo 0 > /sys/class/graphics/fb0/blank
cat /sys/class/graphics/fb0/blank          # 0
```

纯色验证（XRGB8888 红 `00 00 FF 00`，4096000 字节，md5 `ad6d70fa422328f9049ae5d460ee9bb9`）：

```sh
echo 0 > /sys/class/vtconsole/vtcon1/bind  # 解绑 fbcon，去掉软件光标
echo 0 > /sys/class/graphics/fb0/blank
printf '\000\000\377\000' > /tmp/px
i=0; while [ $i -lt 1024 ]; do cat /tmp/px; i=$((i+1)); done > /tmp/red4k
i=0; while [ $i -lt 1000 ]; do cat /tmp/red4k; i=$((i+1)); done > /tmp/full
md5sum /tmp/full
cat /tmp/full > /dev/fb0
dd if=/dev/fb0 of=/tmp/fbback bs=4096 count=1000 2>/dev/null
md5sum /tmp/full /tmp/fbback
```

预期：整屏纯红、无鼠标光标、无左边缘彩线，两个 md5 一致。若屏幕全黑先查 `blank` 是否为 `4`（`echo 0` 恢复）；若 `fb0` 仍黑但状态正常，可做一次 `echo 1 > blank; echo 0 > blank` 触发重新提交。

## 常见坑

1. **开着 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`** → `ztl-panel/B/Makefile` 直接在编译期报错拦截（A/B 不能同时编）
2. **`reset-gpios` 极性写反** → DT 是 `GPIO_ACTIVE_LOW`：`gpiod_set_value(1)` 才是拉低复位
3. **漏 `.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC`** → 同步极性不对，左边缘出现竖彩线
4. **写成 `MIPI_DSI_MODE_EOT_PACKET`** → 编译报未声明，7.3.8 要用 `MIPI_DSI_MODE_NO_EOT_PACKET`
5. **`.remove` 写成返回 `int`** → 7.3.8 要求 `void`；忘记把 `drm_panel_of_backlight()` 的 `-EPROBE_DEFER` 原样返回会导致 probe 失败不重试
6. **`power-supply` 写成 `vcc5v0_sys`** → 当前共用 DTS 是 `vcc3v3_lcd0_n`，直接按 DT 取即可（`devm_regulator_get(&dsi->dev, "power")`）

# 路线 A —— 现成主驱动路线（默认，项目通用路径）

> **状态：已实板验证通过（路线 B/C 验证后，2026-12-27 已把配置切回 A）。**
> 当前 `panel_route.conf`=`A`、`rk3568_minimal_defconfig`/`.config` 已恢复
> `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`，并追加了内核开机 logo 配置（`CONFIG_LOGO` /
> `CONFIG_LOGO_LINUX_CLUT224` / `CONFIG_FRAMEBUFFER_CONSOLE`，见 `doc/屏幕驱动移植/readme.md` §11）。

- `PANEL_ROUTE=A` 时顶层 Makefile **不编译** `ztl-panel/B|C/`；路线 A 的代码放在
  **`drivers/gpu/drm/panel/` 下自己新建的文件**里，**原 `panel-ilitek-ili9881c.c` 保留不动**。
- 路线 A 驱动文件：`drivers/gpu/drm/panel/panel-ztl-ili9881c.c`（由用户自建）。
- 内核开关：`CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（已写入 `rk3568_minimal_defconfig`）。
  该符号已在 `drivers/gpu/drm/panel/Kconfig` 登记、在 `panel/Makefile` 里挂好
  `obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o`。
- **设备树与 B/C 共用**：`panel@0` 的 `compatible = "ztl,ili9881c-800x1280"`、
  `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>`、`power-supply = <&vcc5v0_sys>`、
  `backlight = <&backlight>`；背光 `pwms = <&pwm5 0 25000 0>` + `&pwm5 { status = "okay"; }`。
  切换 A/B/C 路线时 **DTS 不用改**。
- 本目录（`ztl-panel/A/`）只作说明/占位，不要在这里写驱动代码。

## 路线 A 已配好的东西

1. 显示基础栈（`rk3568_minimal_defconfig` 末尾 10 项）：
   `DRM`、`DRM_ROCKCHIP`、`ROCKCHIP_VOP2`、`ROCKCHIP_DW_MIPI_DSI`、
   `PHY_ROCKCHIP_INNO_DSIDPHY`、`PWM`/`PWM_ROCKCHIP`、
   `BACKLIGHT_CLASS_DEVICE`/`BACKLIGHT_PWM`、`DRM_FBDEV_EMULATION`。
2. 路线 A 的 panel 驱动开关：`CONFIG_DRM_PANEL_ZTL_ILI9881C=y`
   （取代原来的 `CONFIG_DRM_PANEL_ILITEK_ILI9881C`；原驱动文件不再参与编译）。
3. 面板注册脚手架：
   - `drivers/gpu/drm/panel/Kconfig`：新增 `config DRM_PANEL_ZTL_ILI9881C`
     （depends on OF / DRM_MIPI_DSI / BACKLIGHT_CLASS_DEVICE）
   - `drivers/gpu/drm/panel/Makefile`：末行
     `obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o`
4. 实板屏：**1280×800，Ilitek ILI9881C 系**，800×1280@67MHz 竖屏时序，4 lane；
   初始化表已由 5.10 实板 dts 转成主线格式：`doc/屏幕驱动移植/ztl-ili9881c-init.inc`
   （4 条 `SWITCH_PAGE_INSTR` + 187 条 `COMMAND_INSTR`，191 行）。

## 用户要写的（`panel-ztl-ili9881c.c`，独立文件，参考原驱动但不改它）

- 从原 `panel-ilitek-ili9881c.c` 参考/自抄一套自己的结构体与宏
  （`ili9881c_instr`/页切换/命令发送/desc），或直接用 `mipi_dsi_dcs_write_buffer()`
  + `drm_panel` 自己组织；**独立文件不能 include 原 `.c`**，原文件里的符号都是私有。
- 4 段核心内容（时序 mode、init 表、panel 描述、`of_match`）与
  `probe`/`prepare`/`unprepare` 的实现要点、DTS 通用写法、验证与故障对照，
  详见 `doc/屏幕驱动移植/readme.md` **§8.4**。
- **注意**：文件建好之前跑 `./build.sh k738` 会报找不到
  `drivers/gpu/drm/panel/panel-ztl-ili9881c.o`，建好 `.c` 即恢复正常。

## 切到 B / C 时

- 把 `defconfig` 里的 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 去掉/注释，再把 `panel_route.conf`
  改成 `B` 或 `C`；否则 `ztl-panel/B|C/Makefile` 的互斥守卫会直接报错。
- DTS 保持原样，不动。

# kernel-7.3.8 屏幕（MIPI DSI）驱动移植记录

> 平台：RK3568 + 1280×800 ILI9881C MIPI DSI 屏（panel 驱动模式为竖屏 800×1280）+ GT928 电容触摸
> 内核：主线 Linux 7.3.8（工程目录 `~/ztl/kernel-7.3.8`）
> 更新：2026-12-30 重写整理（合并 2026-12-26 ~ 12-27 多次追加的排查记录并去重；旧版备份 `readme.md.bak-ztl-escape`）
> 说明：旧版在写入时混入了 `\0`、`\a`、`\f`、`\v`、`\r` 转义残留（控制字符），导致 Git 预览整篇异常；本版已重写为纯 UTF-8 文本、LF 换行、无控制字符。

## 当前状态

| 功能 | 状态 | 说明 |
|---|---|---|
| MIPI DSI 800×1280 点亮 | ✅ | VOP2 VP1 → DSI0 → inno D-PHY → ILI9881C，fb0 已注册 |
| Panel 三条路线 A / B / C | ✅ | 均已实板验证；当前 `panel_route.conf` 为 A |
| 触摸 Goodix GT928（I2C5） | ✅ | 主线 `goodix` 驱动，`/dev/input/event0` |
| 内核开机 logo | ✅ | `CONFIG_LOGO` + 自定义 PPM（800×1280，`upright` + `flipud`，`y_shift=-60`） |
| HDMI 1080p 输出 | ✅ | 内部 PHY，`CONFIG_ROCKCHIP_DW_HDMI=y`，HDMI 走 vp0 |
| HDMI + DSI 双屏 | ✅ | 合并 fb 1920×1280，CMA 64MB，`drm_fb_helper.c` 补丁（见 §7） |
| HDMI 音频 | ⏳ | DTS 已 okay，内核未开 SOUND/SND_SOC，未验证 |

---

## 0. 调试前提：先确认电源域 / 模拟供电

**凡调 MIPI DSI、HDMI、M.2（PCIe）、CSI 等外设，第一步不是看驱动或寄存器，而是确认它的电源域和模拟供电真的开了。**

本次踩坑（2026-12-27，DSI 800×1280）：

- **现象**：`dw-mipi-dsi-rockchip fe060000.dsi: failed to write command FIFO`；
  `ili9881c-dsi fe060000.dsi.0: sending dcs data ff 98 81 03 failed: -110`；
  寄存器回读、PLL 分频都正常，但 `PHY_LOCK=0`，命令 FIFO 永远不排空。
- **根因**：RK809 的 **LDO1 `vdda0v9_image`（0.9V）** 与 **LDO9 `vcca1v8_image`（1.8V）** 是 D-PHY 模拟供电。
  mainline 里这两路没有任何消费者（panel 用 `vcc5v0_sys`/`vcc3v3_lcd0_n`，HDMI 驱动当时没编入），
  在 regulator late cleanup 被关断 → PHY PLL 不起振 → 没有 `txbyteclk` → 命令发不出去。
- **修复**：在 `rk3568-evb1-v10.dts` 给这两路 LDO 加 `regulator-always-on; regulator-boot-on;`
  （备份 `rk3568-evb1-v10.dts.bak-ztl-reg`）。加完后 `-110`、`failed to write command FIFO` 全部消失。

通用检查步骤（之后调任何外设都先做）：

1. **看供电有没有消费者**：DTS 里找该外设的 `*-supply`，确认对应 regulator/power-domain 有驱动请求；
   没有就给 regulator 加 `regulator-always-on; regulator-boot-on;`，或保证 power-domain 已 okay 且被引用。
2. **看驱动/配置有没有编入**：`.config` 的 `CONFIG_*` 为 `=y`，DTS 节点 `status = "okay"`；
   驱动没编入时，挂着的 supply 没人消费，电会被关。
3. **看 regulator 实际状态**（sysfs）：
   ```sh
   for d in /sys/class/regulator/regulator.*; do
     echo "$(cat $d/name) state=$(cat $d/state) uV=$(cat $d/microvolts)"
   done
   ```
4. 供电确认无误后，再查时钟、复位、PHY、时序和驱动流程。

---

## 1. 硬件与引脚

原理图：`~/ztl/原理图/ATOMPI-CA1_V1.1.1.pdf`（ALIENTEK ATK_RK3568）。
注：原理图是 ALIENTEK 参考板，与 ztl-YM568 实板细节可能有差异，最终以实板验证结果为准。

### 1.1 DSI（J20，26 pin）与背光 / 触摸

| 功能 | 引脚 / 网络 | 说明 |
|---|---|---|
| DSI0 4 lane 差分 | D0P/N、D1P/N、D2P/N、D3P/N + CLKP/N（各 1 对，共 10 pin） | SoC 专用 MIPI 高速脚，不经 pinctrl；差分 100Ω±10%，J20 的 GND 夹在差分对之间 |
| DSI 复位 | J20-2 `MIPI_DSI_RESET` → **GPIO2_C1**（球 G23） | 低有效；DTS `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>` |
| 背光 PWM | J20-20 `LCD1_BL_PWM5` → **GPIO0_C4**（球 AD21，func1 = PWM5） | DTS 用 `&pwm5`（`pwm5_pins` 自带），不是 evb1 的 pwm4 |
| 背光使能 | 参考板 J20 无此脚；按 5.10 参考用 **GPIO4_PC5** | 早期原理图核对认为该脚是 SPI3_MISO_M1；实板最终按参考值，若背光异常优先核对/回退 `enable-gpios` |
| 屏供电 | J20-25/26 = `VCC5V0_SYS` | 最终按 5.10 参考给 `power-supply = <&vcc3v3_lcd0_n>`；若屏不亮可回退 `vcc5v0_sys` 验证 |
| 触摸 I2C | I2C5（SCL/SDA）+ 复位/中断（GPIO3，见 §5） | 触摸与屏共用模组供电 |
| 触摸/屏 3.3V | `vcc3v3_lcd0_n` | 已改为无 GPIO、常开（`regulator-boot-on; regulator-always-on;`） |
| 屏 ID | J20-19 `SARADC_VIN2_LCD_ID` | 主线 panel 不用 |
| 地 | J20 的 1/3/6/9/12/15/18 + 外壳脚 | — |

- **DSI0 差分引脚**（RK3568_R ↔ J20）：D0P/N = AH17/AG17；D1P/N = AH16/AG16；
  D2P/N = AH14/AG14；D3P/N = AH13/AG13；CLKP/N = AH15/AG15。
- **DSI1 未用**：`RK3568_S(MIPI_DSI_TX1)` 打叉悬空；7.3.8 保持 `dsi1` 关闭。
- **D-PHY 模拟供电**：AVDD_0V9（球 W16）来自 `VDDA0V9_IMAGE` 经 FB5；
  AVDD_1V8（球 Y17）来自 `VCCA1V8_IMAGE` 经 FB6。即 §0 的两路 LDO；DTS 不需要给 `dsi0/dsi_dphy0` 配 supply。

### 1.2 HDMI（P1 TYPE A）

| 功能 | 引脚 / 电路 | 说明 |
|---|---|---|
| TMDS 4 对差分 | D2P/N = AG22/AH22（P1-1/3）；D1P/N = AG21/AH21（4/6）；D0P/N = AG20/AH20（7/9）；CLKP/N = AH19/AG19（10/12） | 各串 2.2R，无 AC 耦合电容；100Ω±10% |
| DDC SCL / SDA | **GPIO4_C7 / GPIO4_D0**（func1 `HDMITX_SCL/SDA`） | 经 MOS3/MOS4 电平转换到连接器 |
| CEC | **GPIO0_C7**（func1 `HDMITX_CEC_M1`，球 A7） | 主线默认 M0 = GPIO4_D1，板级需改成 M1 |
| HPD 输入 | **AB18**（专用 HPDIN，非 GPIO） | 连接器 19 → R202 1K → 节点（R203 100K↓、C150 100nF↓）；不能用 `hpd-gpios` 替代 |
| REXT | **AA18** → R82 1.62K 1% 到 GND | 内部 PHY 基准，不可改 |
| AVDD 0.9V / 1.8V | 球 V17/V18、W18 | 分别由 `VDDA0V9_IMAGE` 经 FB7、`VCCA1V8_IMAGE` 经 FB8 供电（即 §0 两路 LDO，已常开） |
| 连接器 18 脚 | +5V | `VCC5V0_SYS` 经 D6 1N5819WS 供电 |
| 其他 | 14 Utility = NC；17 G_DDC、2/5/8/11 差分地 = GND | — |

- 无需外部 HDMI PHY：rk3568 用内部 PHY（`rk3568_chip_data`，GRF 配置），不依赖 `CONFIG_PHY_ROCKCHIP_INNO_HDMI`。
- **GPIO0_C7 冲突**：它同时是 HDMI CEC M1；`vcc3v3_lcd0_n` 早期照抄 evb1 时占用了 GPIO0_PC7，
  已删除 `vcc3v3_lcd0_n` 的 `gpio/enable-active-high/pinctrl-*` 与 `vcc3v3_lcd0_n_en` 分组，把引脚让给 CEC。

---

## 2. 显示架构（DSI 不依赖 PCIe）

```
用户态（libdrm / fb console）
  → DRM 核心 + rockchip_drm_drv.c（rockchip,display-subsystem）
  → VOP2：rockchip_drm_vop2.c（vop@fe040000）
       ├─ VP0 → HDMI（hdmi_in_vp0 / vp0_out_hdmi）
       └─ VP1 → DSI0（dsi0_in_vp1 / vp1_out_dsi0）  ★屏走这条
  → DSI host：dw-mipi-dsi-rockchip.c + bridge/synopsys/dw-mipi-dsi.c（dsi@fe060000）
  → D-PHY：phy-rockchip-inno-dsidphy.c（rockchip,rk3568-dsi-dphy，mipi-dphy@fe850000）
  → Panel：drivers/gpu/drm/panel/panel-ztl-ili9881c.c（drm_panel）
  → 背光：pwm-backlight + pwm-rochchip（PWM5）
```

- 架构图与程序流程图：同目录 `dsi-framework.png`、`dsi-flow.svg`。
- DSI 用 `dw-mipi-dsi-rockchip.c` + `phy-rockchip-inno-dsidphy.c`；其 `clocks/resets/phys/power-domains`
  只指向 `&cru`、`&pmucru`、`&dsi_dphy0`、`RK3568_PD_VO`，**全链无 PCIe 依赖**，无需开任何 `CONFIG_PCI*`。
- 关键代码：`rockchip_drm_drv.c`（:499 match）、`rockchip_drm_vop2.c`、`dw-mipi-dsi-rockchip.c`
  （:1686 chip_data，:1740 match）、`phy-rockchip-inno-dsidphy.c`（:856 match）、
  `drivers/video/backlight/pwm_bl.c`、`drivers/pwm/pwm-rockchip.c`。
- 协议层细节单独见 `dsi的协议层.md`（D-PHY/DSI/CSI-2、速率计算、DCS、ILI9881C 页命令、5.10 DT 序列映射）。

---

## 3. 内核配置与设备树

### 3.1 配置

`arch/arm64/configs/rk3568_minimal_defconfig`（以及 `屏幕配置方案/A|B|C/rk3568_minimal_defconfig` 同步）：

```make
# 显示基础栈
CONFIG_DRM=y
CONFIG_DRM_ROCKCHIP=y
CONFIG_ROCKCHIP_VOP2=y
CONFIG_ROCKCHIP_DW_MIPI_DSI=y
CONFIG_PHY_ROCKCHIP_INNO_DSIDPHY=y
CONFIG_PWM=y
CONFIG_PWM_ROCKCHIP=y
CONFIG_BACKLIGHT_PWM=y
CONFIG_BACKLIGHT_CLASS_DEVICE=y
CONFIG_DRM_FBDEV_EMULATION=y
CONFIG_FRAMEBUFFER_CONSOLE=y
CONFIG_LOGO=y
CONFIG_LOGO_LINUX_CLUT224=y

# fbdev 设备节点 / 开机自动挂载
CONFIG_FB_DEVICE=y
CONFIG_DEVTMPFS=y
CONFIG_DEVTMPFS_MOUNT=y

# 双屏 fbdev 连续内存
CONFIG_CMA=y
CONFIG_DMA_CMA=y
CONFIG_CMA_SIZE_MBYTES=64

# 路线 A panel 驱动（B/C 时关掉）
CONFIG_DRM_PANEL_ZTL_ILI9881C=y

# HDMI（7.3.8 默认未开）
CONFIG_ROCKCHIP_DW_HDMI=y

# 触摸
CONFIG_INPUT_EVDEV=y
CONFIG_INPUT_TOUCHSCREEN=y
CONFIG_TOUCHSCREEN_GOODIX=y
```

- `CONFIG_ROCKCHIP_DW_HDMI=y` 会由 Kconfig 自动 select `DRM_DW_HDMI` 等；A/B/C 三份 defconfig 与 `.config` 已同步。
- `CONFIG_DEBUG_FS=y` 为排查期打开（`vop2/summary|regs|active_regs`），收尾可按需关闭。
- 早期 `.config` 一个显示配置都没有（`grep -cE '^CONFIG_(DRM|PWM|BACKLIGHT)'` = 0），
  U-Boot 能点屏 ≠ 内核能点屏；`./build.sh k738` 用 defconfig 重新生成后才生效。

### 3.2 DTS 关键节点（`rk3568-evb1-v10.dts`，A/B/C 共用）

```dts
/* DSI0：VP1 输出、D-PHY、panel */
&dsi0 {
	status = "okay";
	panel@0 {
		compatible = "ztl,ili9881c-800x1280";
		reg = <0>;
		backlight = <&backlight>;
		power-supply = <&vcc3v3_lcd0_n>;
		reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>;
		reset-delay-ms = <100>;
		enable-delay-ms = <60>;
		prepare-delay-ms = <60>;
		unprepare-delay-ms = <60>;
		disable-delay-ms = <60>;
		init-delay-ms = <80>;
		port {
			panel_in_dsi: endpoint { remote-endpoint = <&dsi0_out_panel>; };
		};
	};
};
&dsi_dphy0 { status = "okay"; };

/* 背光：PWM5 + 使能脚 */
&backlight {
	pwms = <&pwm5 0 25000 0>;
	enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>;
};
&pwm5 { status = "okay"; };

/* 触摸：I2C5（详见 §5） */
&i2c5 {
	status = "okay";
	clock-frequency = <100000>;
	gt911@14 {
		compatible = "goodix,gt911";
		reg = <0x14>;
		interrupt-parent = <&gpio3>;
		interrupts = <RK_PA7 IRQ_TYPE_LEVEL_LOW>;
		irq-gpios = <&gpio3 RK_PA7 GPIO_ACTIVE_HIGH>;
		reset-gpios = <&gpio3 RK_PB0 GPIO_ACTIVE_HIGH>;
		AVDD28-supply = <&vcc3v3_lcd0_n>;
		VDDIO-supply = <&vcc3v3_lcd0_n>;
		touchscreen-size-x = <800>;
		touchscreen-size-y = <1280>;
		status = "okay";
	};
};

/* HDMI：CEC 用 M1（GPIO0_C7），供电与使能 */
&hdmi {
	pinctrl-names = "default";
	pinctrl-0 = <&hdmitx_scl &hdmitx_sda &hdmitxm1_cec>;
	avdd-0v9-supply = <&vdda0v9_image>;
	avdd-1v8-supply = <&vcca1v8_image>;
	status = "okay";
};
```

- `&dsi0_in` → vp1、`&vp1_out_dsi0`→panel；`&hdmi_in` → vp0；HDMI 与 DSI 不冲突。
- `vcc3v3_lcd0_n`：最终为 `regulator-fixed`，删除了 `gpio`/`enable-active-high`/`pinctrl-*`，
  仅保留 `regulator-boot-on; regulator-always-on;`（避免与 CEC M1 抢 GPIO0_C7）。
- 早期按原理图判断的“用 `vcc5v0_sys`、不要 `enable-gpios`/`vcc3v3_lcd0_n`”与 5.10 参考冲突，
  最终按参考对齐；如遇屏不亮/背光异常，优先回退 `power-supply` 与 `enable-gpios` 两项验证板级差异。

---

## 4. Panel 驱动三条路线

三条路线**共用同一份 DTS、同一个 compatible `ztl,ili9881c-800x1280`** 和同一套 DT 属性
（`reset-gpios` / `power-supply` / `backlight`）；切换只改编译开关，不改 DTS。

| 路线 | 代码位置 | 开关 | 状态 |
|---|---|---|---|
| A（默认） | `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`（自建独立文件） | `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` | ✅ 实板验证 |
| B（仿写） | `ztl-panel/B/panel-ztl-b.c`（518 行） | `panel_route.conf` 的 `PANEL_ROUTE=B` + 关掉路线 A 的 CONFIG | ✅ 实板验证 |
| C（从零写） | `ztl-panel/C/panel-ztl-c.c`（373 行） | `panel_route.conf` 的 `PANEL_ROUTE=C` + 关掉路线 A 的 CONFIG | ✅ 实板验证 |

- 路线 A 保留主线 `panel-ilitek-ili9881c.c` 不动（不参与编译，只作参考）；原文件私有符号无法直接复用。
- 路线 B/C 的 `Makefile` 带互斥守卫：`CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 时切 B/C 会 `$(error)` 报错；
  顶层 Makefile 顶部解析 `panel_route.conf`，`PANEL_ROUTE=B|C` 时追加 `drivers-y += ztl-panel/<路线>/`。
- 切路线步骤：改 `panel_route.conf` → 同步 `rk3568_minimal_defconfig` / `.config` 里的
  `CONFIG_DRM_PANEL_ZTL_ILI9881C`（B/C 关闭、A 打开）→ `./build.sh k738`。
  三套 defconfig 备份在 `arch/arm64/configs/屏幕配置方案/{A,B,C}/`。

### 4.1 路线 A 驱动要点（`panel-ztl-ili9881c.c`）

- 屏参数：800×1280 @67MHz，4 lane，RGB888；
  HFP/HBP/HBL = 12/24/24（htotal 860），VFP/VPW/VBP = 7/2/9（vtotal 1298），约 60.0Hz；
  `width_mm=94`、`height_mm=151`（仅 DPI 上报用）。
- **pol flags 必须加**：`.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC`。
  漏掉会导致 DSI 侧按 active-high 处理同步，纯色画面左边缘出现一条竖线；5.10 的 `hsync-active=<0>; vsync-active=<0>;` 等价。
- DSI 模式：`MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST | MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_NO_EOT_PACKET`
  （7.3.8 的 `NO_EOT_PACKET` 与 5.10 `EOT_PACKET` 都是 BIT(9)，只是命名相反）。
- 初始化表：191 条（4 次切页 + 187 条命令，取自 5.10 `panel-init-sequence`，剔除末尾 3 条），
  存在 `doc/屏幕驱动移植/ztl-ili9881c-init.inc`。
- prepare 尾部顺序（按 5.10 参考对齐）：发完 init → 切回 page0 → `0x11`（sleep out）→ sleep 120ms →
  `0x29`（display on）→ sleep 120ms → `0x35`（TE on，`MIPI_DSI_DCS_TEAR_MODE_VBLANK`）。
- 6 个延时属性由驱动解析，DT 未配时默认 `reset=100 / enable=60 / prepare=60 / unprepare=60 / disable=60 / init=80` ms；
  逐条命令后的 5ms 未加（若花屏/偶发不亮可加 `msleep(5)` 或加大复位延时）。
- 供电：`power-supply` 必取（`devm_regulator_get("power")`）；`reset-gpios` 用
  `devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)`；背光用 `drm_panel_of_backlight()`。
- 调试痕迹：probe 里曾保留 `ZTL_PANEL_DEBUG` 与描述符 dump，属排查用，可按需清理。

### 4.2 路线 B / C

- B 为仿写驱动（`panel-ztl-b-dsi`），结构与 A 等价：191 条 init 表逐条一致、同样的时序和 flags、
  `prepare_prev_first = true`、6 个延时属性、`get_modes` 填 `display_info`；
  实板验证纯红整屏、回读 md5 一致、无光标/彩线。
- C 为完全自写（`panel-ztl-c-dsi`，扁平 390 字节 DSI 初始化流），实板验证通过，功能等价。
- `ztl-panel/{A,B,C}/README.md` 分别记录了要求与实现说明。

---

## 5. 触摸：Goodix GT928（I2C5）

- 原状态：`/dev/input/` 不存在，`/proc/bus/input/devices` 为空；旧 DTS 在 `&i2c1` 挂了 `goodix,gt1151`
  （gpio0 PB5/PB6），与实板不符；内核未开 goodix 相关配置。
- 方案：直接用主线 `goodix.c`（不移植厂商 gt9xx）。芯片回读 **ID 928**，主线已支持
  （`"928"` → `gt911_chip_data`），`compatible = "goodix,gt911"`；支持 `irq-gpios`/`reset-gpios`、
  `AVDD28-supply`/`VDDIO-supply`、`touchscreen-size-x/y` 等属性。
- 修改：
  1. 配置 `CONFIG_INPUT_EVDEV=y`、`CONFIG_INPUT_TOUCHSCREEN=y`、`CONFIG_TOUCHSCREEN_GOODIX=y`。
  2. 删除 `&i2c1` 下旧的 `touchscreen0: goodix@14` 及旧 pinctrl，`&i2c1` 仅保留 `status = "okay";`。
  3. 新增 `&i2c5`（100kHz）与 `gt911@14` 节点（见 §3.2）；pinctrl `gtxx_gpio`
     把 GPIO3 PA7/PB0 配为 GPIO、pull-none；`irq/reset` 均 `GPIO_ACTIVE_HIGH`
     （主线在 addr=0x14 时拉高 INT 选地址，再拉高 RST）。
- 验证日志：
  ```
  Goodix-TS 5-0014: ID 928, version: 6010
  input: Goodix Capacitive TouchScreen as /devices/platform/fe5e0000.i2c/i2c-5/5-0014/input/input0
  ```
  `/proc/bus/input/devices` 中 `Handlers=kbd event0`，`hexdump -C /dev/input/event0` 可见
  `ABS_MT_TRACKING_ID`、`ABS_MT_POSITION_X/Y`（800×1280 内）、`BTN_TOUCH`、`SYN_REPORT` 事件完整。
- 忽略开头 `Direct firmware load for goodix_928_cfg.bin failed with error -2`（主线无该 cfg 文件时会回落读芯片内部配置；
  5.10 参考里的 `goodix,cfg-group0` 校验字节不符合主线 8 位补码校验，不能直接当 firmware 用）。
- 方向调整（改后需重打 resource.img）：
  - 左右反：`touchscreen-inverted-x;`
  - 上下反：`touchscreen-inverted-y;`
  - X/Y 互换：`touchscreen-swapped-x-y;`
- 排障：无 `5-0014` 查 `i2c5` 状态、GPIO3 PA7/PB0 占用、`vcc3v3_lcd0_n`；有 `5-0014` 无 `event0` 看 `dmesg | grep Goodix`。

---

## 6. 内核开机 logo

- U-Boot 的 `logo.bmp` 未生效：主线 DTS 无 `logo,uboot` 属性，且 U-Boot 的 panel 驱动不认 `ztl,ili9881c-800x1280`。
- BSP 的 `logo_kernel.bmp`（`rockchip_drm_logo.c`）主线没有，打进 resource.img 也不会显示。
- 因此走主线通用方案：`CONFIG_FRAMEBUFFER_CONSOLE=y` + `CONFIG_LOGO=y` + `CONFIG_LOGO_LINUX_CLUT224=y`，
  替换 `drivers/video/logo/logo_linux_clut224.ppm`。

转换命令（脚本 `doc/屏幕驱动移植/logo_bmp_to_ppm.py`）：

```sh
python3 doc/屏幕驱动移植/logo_bmp_to_ppm.py logo_kernel.bmp \
    drivers/video/logo/logo_linux_clut224.ppm 224 upright preview.png flipud -60
# upright strip: 738x160 pasted at (271,260) on 1280x800
```

关键点：

- `pnmtologo` 只接受 ASCII PNM（P3），不认 P6，且 CLUT224 最多 224 色；脚本把 256 级灰度映射到 224 级。
- fb0 是 **800×1280 竖屏**（`var.xres=800, yres=1280`），而 `logo_kernel.bmp` 是 1280×800 横图；
  `fb_do_show_logo()` 会因 `image->width > var.xres` 静默丢弃，所以 PPM 必须是 800×1280。
- 面板对 fb 的显示映射等价于把 fb 内容顺时针旋转 90°（`V = rot_cw(P)`）。实板最终效果：
  可读横向 logo（738×160）居中放在 1280×800 可见画面；取 `P = rot_ccw(V)`，再对 P 做一次 `flipud`
  （否则左右镜像），并用 `y_shift=-60` 把横条上移到 y=260~419（屏幕可视区纵向偏心的补偿）。
- 校验：`rot_cw(P) == preview.png` 全部 1,024,000 像素一致。
- 原图备份 `drivers/video/logo/logo_linux_clut224.ppm.bak-ztl-orig`。
- 注意：`bootargs` 不要加 `quiet`（console loglevel ≤ 4 时 fbcon 会隐藏 logo）；
  `fbcon=logo-pos:center` 不需要（PPM 已是全屏图）。
- 若要让 U-Boot 第一屏也显示 `logo.bmp`，需要给 U-Boot 补该 panel 驱动与 `logo,uboot/logo,kernel`，本次未做。

---

## 7. HDMI 与双屏

### 7.1 改动清单

| 文件 | 改动 |
|---|---|
| `arch/arm64/configs/rk3568_minimal_defconfig`、A/B/C 方案、`.config` | 加 `CONFIG_ROCKCHIP_DW_HDMI=y`；CMA 三项；B/C 补齐 `FRAMEBUFFER_CONSOLE/LOGO/LOGO_LINUX_CLUT224` |
| `rk3568-evb1-v10.dts` | `&hdmi` 加 `pinctrl-0 = <&hdmitx_scl &hdmitx_sda &hdmitxm1_cec>`；`vcc3v3_lcd0_n` 去掉 GPIO/pinctrl，改常开 |
| `drivers/gpu/drm/drm_fb_helper.c` | 多屏 fbdev `var` 改为整个 fb 的包围盒（见 §7.3） |

- DTS 里 `&hdmi` 原本已有 `avdd-0v9-supply = <&vdda0v9_image>`、`avdd-1v8-supply = <&vcca1v8_image>`、
  `status = "okay"`。
- 5.10 参考里的 `rockchip,phy-table` 与 `route_hdmi` 是 BSP 私有，7.3.8 驱动不解析，未抄。
- 首次烧板日志：`Detected HDMI TX controller v2.11a ...`、`registered DesignWare HDMI I2C bus driver`、
  `bound fe0a0000.hdmi`；`card0-HDMI-A-1` 接显示器后 `connected`，有 1920×1080 等 modes。

### 7.2 完整排查链（8 步）

| # | 现象 | 关键证据 | 结论 / 修复 |
|---|---|---|---|
| 1 | HDMI 驱动不 probe | dmesg 无 `fe0a0000.hdmi` | 配置没开 `CONFIG_ROCKCHIP_DW_HDMI=y` |
| 2 | probe 成功、两屏全黑、`/proc/fb` 空 | `failed to allocate 9830400 byte dma buffer`、`fbdev: Failed to setup emulation (ret=-12)`；9830400 = 1920×1280×4 | 合并 fb 需要 9.4MB 连续 DMA。开 `CONFIG_CMA=y`、`CONFIG_DMA_CMA=y`、`CONFIG_CMA_SIZE_MBYTES=64` |
| 3 | CMA 后 connector `enabled/On`，屏仍黑 | `/sys/class/graphics/fb0/blank` = 4（`FB_BLANK_POWERDOWN`） | `drm_fb_helper_blank(POWERDOWN)` 会关掉所有 CRTC；`echo 0 > /sys/class/graphics/fb0/blank` |
| 4 | HDMI 正常，DSI 只显示 0~1119 行，下方恒黑 | 色带：白/红/绿可见，1120+ 不可见；断开 HDMI 仍截断；不插 HDMI 开机（fb 800×1280）整屏白 | 与 vp0 无关；只在 fb 被撑成 1920×1280（stride 7680）时出现；单 DSI 正常 |
| 5 | 怀疑扫描侧或显存没写 | debugfs `vop2/summary` + `active_regs`：VP1 800x1280p60、`VACT_ST_END=0x000b050b`（11..1290=1280 行）、Smart1 `YRGB_MST=0x7b900000`、`YRGB_VIR=0x780`、`ACT_INFO=DSP_INFO=0x04ff031f` | 扫描/stride 全对，问题在 fbdev 写入侧 |
| 6 | 根因 | `drm_fb_helper.c` 的 `__drm_fb_helper_find_sizes()`：`surface_width/height = max(...)`（分配 1920×1280），但 `fb_width/fb_height = min(...)` = 800×1080；`fill_var()` 得 `var.xres/yres = 800×1080`；`memory_range_to_clip()` 用 `var.xres/yres` 裁 damage | shadow→GEM 只回写左上 800×1080；写 1080 行以下 clip 高度 0 不 blit；`fb_do_show_logo()` 也因 `1280 > var.yres` 丢 logo |
| 7 | 只把 `min_t` 改 `max_t` → 单屏也黑 | `Cannot find any crtc or sizes`、`/proc/fb` 为空 | 原代码用 `(u32)-1` 作哨兵；`max_t(u32, x, 0xFFFFFFFF)` 恒为 0xFFFFFFFF，判空永远成立 → `-EAGAIN`，fbdev 没注册 |
| 8 | 最终修复 | 单屏 800×1280、双屏 1920×1280；两屏填白均整屏纯白 | ✅ 通过 |

根因补充：

- 单 DSI 时 `fb_width/fb_height = 800×1280`，不裁剪；双屏时 var 取 min 导致写入被裁；
  断开 HDMI 后 fb 仍是 1920×1280、var 仍是 1080 高，所以仍截断。
- `/dev/fb0` 读回只能证明 **shadow 缓冲** 正确，不能证明 GEM 显存正确；要看 GEM 靠内核打印或 debugfs。

### 7.3 最终补丁（`drivers/gpu/drm/drm_fb_helper.c`）

```c
/* __drm_fb_helper_find_sizes() */
memset(sizes, 0, sizeof(*sizes));   /* 删掉原来的 sizes->fb_width/fb_height = (u32)-1 两行哨兵 */
...
if (lasth)
        sizes->fb_width  = max_t(u32, desired_mode->hdisplay + x, sizes->fb_width);
if (lastv)
        sizes->fb_height = max_t(u32, desired_mode->vdisplay + y, sizes->fb_height);
...
if (crtc_count == 0 || !sizes->fb_width || !sizes->fb_height)
        return -EAGAIN;
```

- `fb_width/fb_height` 是 `var.xres/var.yres` 的来源（`drm_fb_helper_fill_var()`），被
  `drm_fb_helper_memory_range_to_clip()` 和 `fb_do_show_logo()` 当作可见范围使用。
- 多屏不同分辨率时，它必须是整个 fb 的包围盒（与 `surface_width/height` 一致），不能取各屏交集。
- 单屏/克隆/平铺行为不变；升级内核时注意该补丁是否被覆盖。
- 正因 var 等于整个合并 fb，fbcon/logo 以 fb 左上角为原点：DSI 显示 (0,0)-(800,1280)，
  HDMI 显示 (0,0)-(1920,1080)。

### 7.4 验证命令

```sh
# 0) 解除消隐
echo 0 > /sys/class/graphics/fb0/blank
cat /sys/class/graphics/fb0/virtual_size      # 双屏 1920,1280；单屏 800,1280

# 1) 整屏填白（必须 head -c 精确字节数；dd 走管道会因短读少写）
head -c 9830400 /dev/zero | tr '\0' '\377' > /dev/fb0

# 2) 诊断（需 CONFIG_DEBUG_FS=y）
mount -t debugfs none /sys/kernel/debug
cat /sys/kernel/debug/dri/0/vop2/summary
cat /sys/kernel/debug/dri/0/vop2/active_regs
```

纯色/单屏验证时（800×1280，4096000 字节）：

```sh
echo 0 > /sys/class/vtconsole/vtcon1/bind    # 解绑 fbcon，消除光标/文本干扰
echo 0 > /sys/class/graphics/fb0/blank
printf '\000\000\377\000' > /tmp/px           # XRGB8888 纯红像素
i=0; while [ $i -lt 1024 ]; do cat /tmp/px; i=$((i+1)); done > /tmp/red4k
i=0; while [ $i -lt 1000 ]; do cat /tmp/red4k; i=$((i+1)); done > /tmp/full
cat /tmp/full > /dev/fb0
dd if=/dev/fb0 of=/tmp/fbback bs=4096 count=1000 2>/dev/null
md5sum /tmp/full /tmp/fbback                 # 期望 ad6d70fa422328f9049ae5d460ee9bb9
```

### 7.5 限制与遗留

- 芯片上限：VOP2 `max_input/max_output = {4096, 2304}`；`rk3568_chip_data.max_tmds_clock = 594000`
  （4K60 8bpc 上限；10bpc 需 742.5MHz 不支持）。当前 HDMI 实际模式由显示器 EDID 决定（当前为 1080p），
  DSI 由 panel 固定的 800×1280 模式决定。
- 遗留（不影响当前功能）：
  - 删除 `drivers/gpu/drm/drm_fbdev_dma.c` 的 `ZTLBLIT` 临时打印（备份 `drm_fbdev_dma.c.bak-ztl-dbg`）；
  - 按需关 `CONFIG_DEBUG_FS`；
  - 开机自动 `echo 0 > /sys/class/graphics/fb0/blank`（或查清 HDMI 热插拔后 fbdev 再次掉电的时序）；
  - logo/控制台在 HDMI 与 DSI 之间的归属；
  - HDMI 音频：`i2s0_8ch` + `hdmi_sound` DTS 已 okay，需补 `CONFIG_SOUND` / `SND_SOC_*`。

---

## 8. 编译、烧录与验证

```sh
cd ~/ztl
./build.sh k738              # 首行应打印 [ztl-panel] PANEL_ROUTE=A；重编 Image/dtb/resource/boot
./build.sh linux-updateimg   # 重打 update.img（dtb 在 resource 分区，必须重打）
# 烧 output/linux-7.3.8/update.img（改 Image / DTS 都要重打包并整包烧录；只换 Image 不生效）
```

- 改了驱动/配置需重编 Image 并重打 `boot.img`；改了 DTS 需重打 `resource.img`；整包烧录最稳。
- 编译日志关键项：`panel-ztl-ili9881c.o`（路线 A）、`drivers/video/logo/logo_linux_clut224.o`、`dw_hdmi-rockchip.o`。
- 期望 dmesg：`rockchip-drm display-subsystem: bound fe040000.vop / fe060000.dsi`、
  `mipi-dphy@fe850000` probe、panel 驱动匹配、`fb0: rockchipdrmfb frame buffer device`。
- 板端检查：
  ```sh
  cat /proc/fb                                   # 0 rockchipdrmfb
  ls /sys/class/drm/                             # card0-DSI-1、card0-HDMI-A-1
  cat /sys/class/drm/card0-DSI-1/status          # connected
  cat /sys/class/drm/card0-HDMI-A-1/status       # 接显示器 connected
  ls /sys/bus/mipi-dsi/drivers/                  # ili9881c-dsi（路线 A）
  ls /dev/input/                                 # event0（触摸）
  ```

---

## 9. 常见故障速查

| 现象 | 先查 |
|---|---|
| 编译报 `No rule to make target ...panel-ztl-ili9881c.o` | 路线 A 的 `.c` 未建/文件名不对，或切 B/C 时忘了关 `CONFIG_DRM_PANEL_ZTL_ILI9881C` |
| 编译报 `PANEL_ROUTE=B conflicts with CONFIG_DRM_PANEL_ZTL_ILI9881C=y` | 切 B/C 但路线 A 的 CONFIG 没关 |
| `Couldn't get our power regulator` | `panel@0` 缺 `power-supply` 或驱动必取 |
| `Couldn't get our reset GPIO` | `reset-gpios` 写错或 GPIO2_PC1 被占 |
| 无 `/dev/dri`，dmesg 无 drm 行 | defconfig 没生效或未重编；看编译首行 `[ztl-panel]` |
| DSI 命令 `-110` / `failed to write command FIFO` | 先查 `vdda0v9_image` / `vcca1v8_image` 是否 enabled（§0） |
| 屏黑但背光已亮 | 核对 `dsi0/dphy` 日志、lane=4、mode_flags、init 表 |
| 背光不亮 | `&pwm5` 未 okay、`backlight` 的 `pwms` 仍指 pwm4、缺 `backlight` 属性 |
| 纯色左边缘一条竖线 | mode 缺 `DRM_MODE_FLAG_NHSYNC \| DRM_MODE_FLAG_NVSYNC`（§4.1） |
| 纯色画面有光标/小矩形，md5 不一致 | fbcon 未解绑：`echo 0 > /sys/class/vtconsole/vtcon1/bind` |
| 写 fb0 无显示 | `cat /sys/class/graphics/fb0/blank` 是否为 4；先 `echo 0` |
| 双屏两屏全黑，`/proc/fb` 空 | CMA 未开或不足，看 `dmesg \| grep -iE 'cma\|dma buffer'`（§7.2 第 2 步） |
| 双屏时 DSI 下方恒黑 | `drm_fb_helper.c` 的 `fb_width/fb_height` 取 min 问题（§7.2/§7.3） |
| DSI 黑屏且 `Cannot find any crtc or sizes` | `fb_width/fb_height` 哨兵 `(u32)-1` 与 `max_t` 冲突，改为 0 起算（§7.3） |
| 无 `/dev/input/event0` | 三项触摸配置未生效，或 DTS/`resource.img` 未重新打包 |
| 无 `5-0014` | `i2c5` 状态、GPIO3 PA7/PB0 占用、`vcc3v3_lcd0_n` 是否 enabled |

---

## 10. 文件索引

| 文件 | 说明 |
|---|---|
| `doc/屏幕驱动移植/readme.md` | 本文（总览与操作手册） |
| `doc/屏幕驱动移植/dsi的协议层.md` | MIPI D-PHY / DSI / CSI-2 协议层详解 |
| `doc/屏幕驱动移植/dsi-framework.png`、`dsi-flow.svg` | 显示架构图、驱动流程图 |
| `doc/屏幕驱动移植/ztl-ili9881c-init.inc` | 实板 191 条初始化序列（主线格式） |
| `doc/屏幕驱动移植/logo_bmp_to_ppm.py` | `logo_kernel.bmp` → CLUT224 PPM 转换（旋转/flip/偏移） |
| `doc/驱动移植步骤.md` | 项目整体阶段记录（eMMC、最简系统、显示、后续网络） |
| `arch/arm64/configs/rk3568_minimal_defconfig` | 当前 defconfig（路线 A） |
| `arch/arm64/configs/屏幕配置方案/{A,B,C}/` | 三路线 defconfig 备份 |
| `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 板级 DTS（显示/触摸/HDMI 均在此） |
| `drivers/gpu/drm/panel/panel-ztl-ili9881c.c` | 路线 A 自建 panel 驱动 |
| `kernel-7.3.8/ztl-panel/{A,B,C}/` | 路线说明；B/C 驱动与 Makefile |
| `kernel-7.3.8/panel_route.conf` | 路线开关 `PANEL_ROUTE=A/B/C` |
| `drivers/gpu/drm/drm_fb_helper.c` | 多屏 fbdev var 包围盒补丁（§7.3） |
| `drivers/gpu/drm/drm_fbdev_dma.c` | 带临时 ZTLBLIT 打印（备份 `.bak-ztl-dbg`） |
| `drivers/video/logo/logo_linux_clut224.ppm` | 自定义开机 logo（备份 `.bak-ztl-orig`） |
| `rk3568-evb1-v10.dts` 备份 | `*.bak-ztl-reg`（LDO 常开前）、`*.bak-ztl`、`*.bak-ztl-hdmi` |

---

## 修订记录

- **2026-12-26**：建立文档；确认屏参数 800×1280@67MHz、ILI9881C 系；核对 7.3.8 缺口与三路线方案。
- **2026-12-27**：DSI 点亮（LDO1/LDO9 常开根因）；纯色/彩线修复；触摸 GT928；路线 B/C 验证；
  开机 logo；HDMI 移植（CMA、blank、DSI 1120 行截断、`drm_fb_helper.c` 补丁与哨兵回归修复）。
- **2026-12-30**：全文重写整理；修复旧版 12.8 节中混入的 12 个控制字符（`\x07`/`\x00`/`\x0c`/`\x0b`/`\x0d`），
  它们使 Git 预览把整篇显示成乱码/一段；统一为纯 UTF-8 + LF。

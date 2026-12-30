# kernel-7.3.8 屏幕（MIPI DSI）驱动移植分析记录

> 日期：2026-12-26（2026-12-27 更新）　状态：**显示基础配置 + 三条路线切换机制已建立；路线 A DSI 屏已点亮（DRM connected/enabled、800×1280、fb0 注册、背光已亮）；电源域/模拟供电根因已定位并修复，见下方“调试前提”**（panel 驱动代码 / DTS 由用户自行修改）
> 目标：弄清 RK3568 显示子系统整体框架、确认 DSI 是否依赖 PCIe、对照 5.10 实板 dts 列出待改点。

---

## 调试前提（最优先）：先确认电源域 / 模拟供电已开启

> **凡是调 MIPI DSI、HDMI、M.2（PCIe）、CSI 等外设，第一步都不是看驱动/寄存器，而是先确认它的电源域和模拟供电已经真的打开。** 这一步没确认就去查寄存器，很容易把“没供电”误判成“驱动/时序/时钟问题”。

### 本次踩坑记录（2026-12-27，MIPI DSI 800×1280 屏）

- **现象**：RK3568 EVB 上接 1280×800 ILI9881C 屏，`dmesg` 报：
  - `dw-mipi-dsi-rockchip fe060000.dsi: failed to write command FIFO`
  - `ili9881c-dsi fe060000.dsi.0: sending dcs data ff 98 81 03 failed: -110`
  - 诊断轮询显示 `LPCLK/CLKMGR/RSTZ` 正常、外部 inno D-PHY 的寄存器回读和 PLL 分频都正常，但 `PHY_LOCK=0`，命令写入 FIFO 后永远不排空。
- **根因**：RK809 的 **LDO1 `vdda0v9_image`（0.9V）** 和 **LDO9 `vcca1v8_image`（1.8V）** 是 D-PHY 的模拟供电。  
  mainline 7.3.8 里：
  - `.config` 中 `# CONFIG_ROCKCHIP_DW_HDMI is not set`，HDMI 驱动没编入，不会去 `regulator_get_enable("avdd-0v9"/"avdd-1v8")`；
  - 面板驱动用的是 `vcc5v0_sys`，不是这两路电；
  - DTS 里这两路 LDO 原来既没有 `regulator-always-on` 也没有 `regulator-boot-on`。  
  → 两路 LDO **没有任何消费者，在 regulator late cleanup 阶段被关断**。APB 寄存器还能读写（`pclk` 在），但 PHY PLL 没模拟供电不起振 → 没有 `txbyteclk` → 主机命令 FIFO 永不排空、`PHY_LOCK=0`。
- **修复**：在 `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` 中给两路 LDO 加常开标志：
  ```dts
  vdda0v9_image: LDO_REG1 {
      regulator-name = "vdda0v9_image";
      /* ztl: MIPI DSI D-PHY 模拟 0.9V 供电，mainline 无消费者，必须常开 */
      regulator-always-on;
      regulator-boot-on;
      ...
  };
  vcca1v8_image: LDO_REG9 {
      regulator-name = "vcca1v8_image";
      /* ztl: MIPI DSI D-PHY 模拟 1.8V 供电，mainline 无消费者，必须常开 */
      regulator-always-on;
      regulator-boot-on;
      ...
  };
  ```
  （备份：`rk3568-evb1-v10.dts.bak-ztl-reg`）
- **验证**：重编 dtb/内核烧板后，`ztl-poll[dphy-wait-lock]`、`gen-hdr-wait-cmd-empty`、`failed to write command FIFO`、`sending dcs data ... -110` **全部消失**，`phy_set_mode/phy_configure/phy_power_on` 均返回 0；根因确认。随后 DRM 侧 `card0-DSI-1`：`status=connected`、`enabled=enabled`、`modes=800x1280`，`dmesg` 见 `fb0: rockchipdrmfb frame buffer device`，背光已亮。
- **用户态显示通路实测（2026-12-27 14:20 镜像 #13）**：开 `CONFIG_FB_DEVICE=y` + `CONFIG_DEVTMPFS=y` + `CONFIG_DEVTMPFS_MOUNT=y` 重编、重打 `boot.img`/`resource.img` 烧板后，`cat /proc/fb` 输出 `0 rockchipdrmfb`，`/dev/fb0`（29,0）、`/dev/zero`（1,5）、`/dev/dri/card0`（226,0）、`/sys/class/graphics/fb0/` 全部自动出现；`dd if=/dev/urandom of=/dev/fb0 bs=4096 count=1000` 后屏幕出现全屏彩色噪点，**VOP2→DSI→ILI9881C 显示数据通路端到端确认正常**（随后 `dd if=/dev/zero of=/dev/fb0 bs=4096 count=1000` 全屏变黑是**正常现象**：像素被写成全 0 即 RGB(0,0,0)，不是故障；再写 `/dev/urandom` 会重新出现噪点）。

### 后面调 HDMI / M.2 / CSI 同样先做这一步

1. **看供电有没有消费者**：在 DTS 里找到该外设的 `*-supply`，确认对应 regulator/power-domain 有驱动实际请求（consumer 已 probe），否则就加 `regulator-always-on; regulator-boot-on;`（regulator）或确保 power-domain 已 `status = "okay"` 且被消费者引用。
2. **看驱动有没有编进内核**：`.config` 里 `CONFIG_*` 是 `=y`/`=m` 且对应设备树节点 `status = "okay"`；驱动没编入时，DTS 里挂的 supply 没人消费，电会被关。
3. **看 regulator 实际状态**：本内核 `CONFIG_DEBUG_FS` 未开（`mount -t debugfs` 会报 `unknown filesystem type 'debugfs'`，`clk_summary`/`regulator_summary` 不可用），直接用 sysfs：
   ```sh
   for d in /sys/class/regulator/regulator.*; do \
     echo "$(cat $d/name) state=$(cat $d/state) uV=$(cat $d/microvolts)"; \
   done
   ```
   重点确认目标外设的模拟/IO 供电 `state=enabled`、电压正确。
4. **再看寄存器/时钟/PHY**：确认供电确实开了，再继续排查时序、PLL、lane rate、驱动流程，避免在错误方向上浪费大量时间。

---

## 0. 结论速览

1. **DSI 不依赖 PCIe**。VOP2/DSI0/D-PHY 的时钟、复位、PHY、电源域全部来自 CRU / PMUCRU / PD_VO / GRF，
   DTS 与驱动里没有任何 PCIe 节点、PHY 或 Kconfig 依赖（详见 §2）。
2. **旧 `.config` 里一个显示配置都没有**（`grep -cE '^CONFIG_(DRM|PWM|BACKLIGHT)' .config` = 0，那是上一版没带屏的构建结果）：
   也就是当时 DRM/VOP2/DSI/D-PHY/PWM/backlight **压根没编进内核**，不会有 `/dev/dri`、`/dev/fb0`，dmesg 也无 drm/dsi 日志。
   U-Boot 能点屏（自带显示驱动）≠ 内核能点屏。**现在 `rk3568_minimal_defconfig` 已补 11 项显示配置（§3.1），`./build.sh k738` 重新生成 `.config` 后才生效。**
3. 主线 7.3.8 **已自带** RK3568 的 DSI host 与 D-PHY 驱动，这两层**不需要移植**：
   `dw-mipi-dsi-rockchip.c`（`rockchip,rk3568-mipi-dsi`）+ `phy-rockchip-inno-dsidphy.c`（`rockchip,rk3568-dsi-dphy`）。
4. 真正的缺口是 **panel 驱动**：
   - 5.10 实板屏用 Rockchip 私有 `compatible = "simple-panel-dsi"` + DT 内联 `panel-init-sequence`；
   - 7.3.8 主线 `panel-simple.c` 没有这个扩展（grep `simple-panel-dsi|panel-init-sequence` 无命中）；
   - 7.3.8 evb1 自带的 `raydium,rm67200` panel 是 1080×1920 固定时序、复位脚/供电/背光 PWM 均与实板不符。
5. **屏参数已定**：实板为 **1280×800**（5.10 实板 dts 里按竖屏写 `800×1280 @67MHz`：
   hfp12 / hsync24 / hbp24 / vfp7 / vsync2 / vbp9，4 lane）。U-Boot 现场的 `720×1280@75MHz` 是
   U-Boot 自己那份 panel 参数，与内核 5.10 实板不同源，**内核以 5.10 实板 dts 为准**（§5、§8.4）。
6. **屏 IC 已锁定：Ilitek ILI9881C 系**（依据见 §3.3）。7.3.8 现成的 `panel-ilitek-ili9881c.c`
   里 11 块 panel 初始化表/时序**没有一块**与实板相同 → 路线 A 的落法：**原 `panel-ilitek-ili9881c.c` 保留不动**，
   由用户在同目录自建独立文件 `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`
   （独立 Kconfig `DRM_PANEL_ZTL_ILI9881C`，§8.4）。
7. 三条 panel 驱动路线（A 自建独立文件、参考现成驱动 / B 自写仿写 / C 完全自写）已用
   `kernel-7.3.8/panel_route.conf` 切换，当前 **A**；B/C 各自独立目录在 `ztl-panel/B|C/`，
   由用户自己写代码（详见 §8）。
8. **设备树不分路线**：A / B / C 共用**同一份 DTS、同一个 `compatible = "ztl,ili9881c-800x1280"`**
   和同一套 DT 属性（`reset-gpios` / `power-supply` / `backlight`）；切路线只改编译开关，不改 DTS
   （§8.1、§8.4.2）。路线互斥：切到 B/C 时必须关掉 `CONFIG_DRM_PANEL_ZTL_ILI9881C`
   （B/C 的 Makefile 有互斥守卫，不关会直接报错）。
9. **协议层单独成文**：D-PHY / DSI / CSI-2 的协议细节、本屏速率计算、DCS 命令、ILI9881C 页命令、
   5.10 DT 序列到线上 DSI 包的映射、CSI-2 与 DSI 对照，见同目录 **`dsi的协议层.md`**。

---

## 1. 整体框架

### 1.1 软件栈 ↔ 硬件节点（从上到下）

```
用户态：libdrm / fb console（DRM_FBDEV_EMULATION）
   │
   ▼
DRM 核心 + rockchip_drm_drv.c（match "rockchip,display-subsystem"）
   │  component 框架聚合 VOP / DSI / panel / bridge
   ▼
VOP2 CRTC/plane：rockchip_drm_vop2.c（vop@fe040000）
   ├─ VP0 → HDMI（evb1 dts: vp0_out_hdmi ↔ hdmi_in_vp0，:745-748）
   └─ VP1 → DSI0（evb1 dts: vp1_out_dsi0 ↔ dsi0_in_vp1，:752-755）★屏幕走这条
        ▼
DSI0 host：dw-mipi-dsi-rockchip.c + bridge/synopsys/dw-mipi-dsi.c
   （dsi@fe060000，compatible "rockchip,rk3568-mipi-dsi", "snps,dw-mipi-dsi"）
        ▼  phys = <&dsi_dphy0>
D-PHY：phy-rockchip-inno-dsidphy.c
   （mipi-dphy@fe850000，compatible "rockchip,rk3568-dsi-dphy"）
        ▼  DSI 面板（4 lane D-PHY 链路）
Panel：drivers/gpu/drm/panel/panel-*.c（drm_panel）
   └─ 背光：pwm-backlight（pwm-rockchip + PWM 子系统）
```

![RK3568 显示子系统框架与实板缺口（DSI 不依赖 PCIe）](dsi-framework.png)

> 图 1：显示栈各层与实板缺口，底部灰框为不参与的 PCIe 子系统。源文件 `doc/屏幕驱动移植/dsi-framework.png`。

![RK3568 MIPI DSI 显示驱动程序框图](dsi-flow.svg)

> 图 2：程序框图（源文件 `doc/屏幕驱动移植/dsi-flow.svg`）：内核启动 → DTS 匹配 → panel 驱动判断 → 各子驱动 probe/component
> →（全部就绪？否则 `-EPROBE_DEFER` 重试）→ bind/drm_dev_register → panel 复位与初始化序列 → DSI/D-PHY 使能 → VOP2 VP1
> 输出 → 背光 PWM5 使能 → 屏点亮。黄色节点为 panel 相关缺口：7.3.8 当前无实板 panel 驱动，走第一个判断的「否」分支
> （无 `/dev/dri`、屏不亮）。图中未出现 PCIe，与 §2 结论一致。

### 1.2 各层代码与 DTS 索引（均已在 7.3.8 树中核实）

| 层 | 驱动文件 / 行 | DTS 节点（rk356x-base.dtsi 行号） | 配置符号 | 当前 7.3.8 状态 |
|---|---|---|---|---|
| 显示总控 | `drivers/gpu/drm/rockchip/rockchip_drm_drv.c:499` match `"rockchip,display-subsystem"` | `display_subsystem`（:131，`ports = <&vop_out>`） | `DRM_ROCKCHIP`（Kconfig:2） | **未开** |
| VOP2 | `rockchip_drm_vop2.c` + `rockchip_vop2_reg.c` | `vop: vop@fe040000`（:746） | `ROCKCHIP_VOP2` | **未开** |
| VOP IOMMU | `drivers/iommu/rockchip-iommu.c`（Kconfig:228） | `vop_mmu: iommu@fe043e00`（:782） | `ROCKCHIP_IOMMU`（可选） | 未开 |
| DSI host | `dw-mipi-dsi-rockchip.c:1740` match `rockchip,rk3568-mipi-dsi`（chip_data :1686，fe060000/fe070000，4 lane，GRF lane 配置）；通用核 `drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c` | `dsi0: dsi@fe060000`（:793） | `ROCKCHIP_DW_MIPI_DSI`（会 select `DRM_DW_MIPI_DSI`、`GENERIC_PHY`、`GENERIC_PHY_MIPI_DPHY`） | **未开** |
| D-PHY | `drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c:856` match `rockchip,rk3568-dsi-dphy`（`max_2_5ghz_video_phy_plat_data`） | `dsi_dphy0: mipi-dphy@fe850000`（:1850） | `PHY_ROCKCHIP_INNO_DSIDPHY`（drivers/phy/rockchip/Kconfig:60） | **未开** |
| Panel | `drivers/gpu/drm/panel/panel-*.c` | `&dsi0 { panel@0 {...} }`（evb1 dts:197-220） | `DRM_PANEL_*`（实板需自备/移植，§3.3） | **无实板驱动** |
| 背光 | `drivers/video/backlight/pwm_bl.c`、`drivers/pwm/pwm-rockchip.c` | `backlight`（evb1 dts:25-32）、`pwm@fe6e0000`（:1672） | `PWM`、`PWM_ROCKCHIP`、`BACKLIGHT_PWM`（depends PWM）、`BACKLIGHT_CLASS_DEVICE` | **未开** |
| fbdev 模拟 | `drivers/gpu/drm/clients/` | — | `DRM_FBDEV_EMULATION`（clients/Kconfig:31） | **未开** |

各节点关键属性（`rk356x-base.dtsi`）：

- `vop@fe040000`：`power-domains = <&power RK3568_PD_VO>`、`rockchip,grf = <&grf>`、`iommus = <&vop_mmu>`、
  clocks `aclk/hclk/dclk_vp0/dclk_vp1/dclk_vp2`（来自 `&cru`）。
- `dsi@fe060000`：`clocks = <&cru PCLK_DSITX_0>`（name `pclk`）、`phys = <&dsi_dphy0>`（name `dphy`）、
  `resets = <&cru SRST_P_DSITX_0>`、`power-domains = RK3568_PD_VO`、`rockchip,grf`。
  驱动 probe（:1402-1425）：`devm_phy_optional_get(dev,"dphy")` + `pclk = devm_clk_get("pclk")` +
  `pllref_clk = devm_clk_get("ref")`（有外置 dphy 时 `ref` 可省）。
- `mipi-dphy@fe850000`：`clocks = <&pmucru CLK_MIPIDSIPHY0_REF>, <&cru PCLK_MIPIDSIPHY0>`；
  `resets = <&cru SRST_P_MIPIDSIPHY0>`；`power-domains = RK3568_PD_VO`。

evb1 dts（`rk3568-evb1-v10.dts`）已把显示链打通到"可上电"：`&dsi0`（:197）`status="okay"` + `clock-master`，
`&dsi0_in`→`vp1`（:222-226）、`&dsi0_out`→`panel_in_dsi`（:228-232）、`&dsi_dphy0`（:234）`okay`、
`&vop`（:733）与 `&vop_mmu`（:740）`okay`、`&pwm4`（:635）`okay`。**缺的是配置开关 + 实板 panel/背光参数**。

### 1.3 支撑子系统（7.3.8 已编，无需动）

- `COMMON_CLK_ROCKCHIP=y`（`clk-rk3568.c` + PMUCRU，提供 `PCLK_DSITX_0`、`CLK_MIPIDSIPHY0_REF` 等）
- `ROCKCHIP_PM_DOMAINS=y`（`RK3568_PD_VO`）、`ROCKCHIP_GRF=y`、`MFD_SYSCON=y`
- `PINCTRL_ROCKCHIP=y`
- `I2C_RK3X=y` + `MFD_RK8XX_I2C=y` + `REGULATOR_RK808=y`（上一轮 eMMC 移植已开；`io-domain` 的 1.8V 电源域选择依赖它）

DSI 的引脚复用/上下拉与 IO 域在 `rk3568-pinctrl.dtsi` 与 `&pmu_io_domains` 原样可用，无需改动（若实板新屏引脚不同再核对）。

---

## 2. 为什么"DSI 不依赖 PCIe"

| 视角 | 证据 |
|---|---|
| DTS | `vop`、`vop_mmu`、`dsi0`、`dsi_dphy0`、`display_subsystem` 的 `clocks/resets/phys/power-domains` 只指向 `&cru`、`&pmucru`、`&dsi_dphy0`、`&power RK3568_PD_VO`；显示节点里无 `pcie` 字样 |
| 驱动 | DSI 用 `dw-mipi-dsi-rockchip.c` + `phy-rockchip-inno-dsidphy.c`；PCIe 用 `pcie-*.c` + `phy-rockchip-pcie.c` / `phy-rockchip-snps-pcie3.c` / `phy-rockchip-naneng-combphy.c`，是不同 IP、不同寄存器、不同驱动 |
| Kconfig | `DRM_ROCKCHIP` 仅 depends on `DRM`、`ARCH_ROCKCHIP`、`OF`（`ROCKCHIP_IOMMU` 可选）；`ROCKCHIP_DW_MIPI_DSI` 仅 select `DRM_DW_MIPI_DSI`/`GENERIC_PHY`；`PHY_ROCKCHIP_INNO_DSIDPHY` 仅 depends on `ARCH_ROCKCHIP`+`OF`。全链无 `PCIE` 符号 |
| 现场旁证 | U-Boot 日志里 `MMC0: HS200` 后直接 `VOP update mode to: 720x1280p0, type: MIPI0 for VP1`、`dsi@fe060000: detailed mode ...`，未经过 PCIe 初始化 |
| 容易误会的点 | `GENERIC_PHY` 是通用 PHY 框架而非 PCIe PHY；`PD_VO` 是显示电源域，和 PCIe 控制器电源域无关；RK3568 的 `combphy`（Naneng）只服务 USB3/SATA/PCIe，不接 DSI |

**结论：不需要开任何 `CONFIG_PCI*`、PCIe PHY 或 PCIe 控制器驱动。**

---

## 3. 当前 7.3.8 缺口与待改点（供参考，用户自行修改）

### 3.1 内核配置（旧 `.config` 显示项为 0；defconfig 已补 11 项）

`arch/arm64/configs/rk3568_minimal_defconfig` 现有 **32 行** = 原 21 行（串口/eMMC/PMIC）+ 10 项显示基础栈 + 1 项路线 A panel 驱动。
**以下均已实际写入**（符号均在 7.3.8 Kconfig 核对过依赖）：

```make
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
CONFIG_DRM_PANEL_ZTL_ILI9881C=y
```

- `DRM_ROCKCHIP` 自动 select `DRM_PANEL`、`DRM_KMS_HELPER`、`DRM_GEM_DMA_HELPER`；`ROCKCHIP_DW_MIPI_DSI=y`
  时自动 select `DRM_DW_MIPI_DSI`、`GENERIC_PHY`、`GENERIC_PHY_MIPI_DPHY`；`DRM_DW_MIPI_DSI` 再
  select `DRM_MIPI_DSI`，满足 `DRM_PANEL_ZTL_ILI9881C` 的 `depends on DRM_MIPI_DSI && BACKLIGHT_CLASS_DEVICE`。
- `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 是**路线 A 自建驱动**（`drivers/gpu/drm/panel/panel-ztl-ili9881c.c`）的开关；
  本次已在 `drivers/gpu/drm/panel/Kconfig` 新增该符号、并在 `panel/Makefile` 末行挂好
  `obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o`。
- 原 `CONFIG_DRM_PANEL_ILITEK_ILI9881C` **不再启用**（原文件 `panel-ilitek-ili9881c.c` 保留、不参与编译，只作参考）；
  evb1 占位屏的 `CONFIG_DRM_PANEL_RAYDIUM_RM67200` 也未开（实板不是它）。
- 可选未开：`CONFIG_ROCKCHIP_IOMMU=y`。
- 修改方式：`./build.sh kernel-config-7.3`（menuconfig→savedefconfig 回写）或手改 defconfig 后 `./build.sh k738`。
  （注：树里旧 `.config` 仍是未带显示项的旧配置，`./build.sh k738` 用 defconfig 重新生成后才生效。）

### 3.2 evb1 占位 DTS ↔ 5.10 实板（`ztl-YM568-linux.dts`）差异

| 项 | 7.3.8 evb1 占位 | 5.10 实板 ztl-YM568 | 感知 |
|---|---|---|---|
| panel compatible | `"wanchanglong,w552793baa", "raydium,rm67200"`（dts:205） | `"simple-panel-dsi"`（dts:95） | 统一用 `"ztl,ili9881c-800x1280"`（A 在自建 `panel-ztl-ili9881c.c`、B/C 在各自目录里匹配同一串；一份 DTS 通用，§8.4） |
| 分辨率/时序 | 1080×1920@132MHz（驱动 `w552793baa_info` :453 写死） | 800×1280@67MHz（dts:318-335：hfp12 hsync24 hbp24 vfp7 vsync2 vbp9） | **已确认取 800×1280（即 1280×800 横屏）**；U-Boot 现场 720×1280@75MHz 属 U-Boot 侧参数（§5） |
| panel 复位 | `reset-gpios = <&gpio3 RK_PB5 GPIO_ACTIVE_LOW>`（dts:208） | `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>`（dts:359） | 必须按实板改 |
| panel 供电 | `iovcc/vdd = vcc3v3_lcd0_n`；`vsp/vsn = vcc5v0_sys` | `power-supply = <&vcc3v3_lcd0_n>` | 实板无 vsp/vsn |
| lcd0 供电使能 | `vcc3v3_lcd0_n` 由 GPIO0_PC7 使能（dts:140-154 + pinctrl:582） | 5.10 `evb.dtsi:311` 为 `regulator-boot-on`，**无 GPIO 使能** | 以实板原理图为准 |
| 背光 PWM | `pwm4`（dts:31，`&pwm4` okay :635） | `pwm5`（evb.dtsi:66），`enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>`（ztl dts:701-703） | 两条都要改 |
| 背光调光表 | `brightness-levels = <20 220>` + `num-interpolated-steps = <200>` | 继承 `evb.dtsi:64-106` 大表 | 可沿用任一，看屏亮度曲线 |
| `&dsi0` / `&dsi_dphy0` / VP1 路由 | okay（`dsi0_in_vp1`、`route` 端点） | okay（`dsi0_in_vp1`、`route_dsi0 connect=<&vp1_out_dsi0>`） | **一致，保留** |

5.10 实板 dsi0 还带 `reset-delay-ms = <100>`、`enable-delay-ms = <60>`、`prepare/ unprepare/ disable/ init-delay-ms` 等时序（dts:93-112），
主线 panel 驱动里要对应成 panel 的 `prepare/unprepare/reset` 延时或驱动内固定延时。

### 3.3 Panel 驱动三条路线（由 `panel_route.conf` 切换，详见 §8）

三条路线都要做一遍；**默认 A**；三条路线**共用同一份 DTS 与同一个 compatible**。
A 的代码由用户在 `drivers/gpu/drm/panel/` 下自建独立文件（原驱动不动），B/C 在独立目录各自写：

- **A. 主驱动路线（默认，正常做项目的通用路径；当前在调这条）**
  以 `drivers/gpu/drm/panel/` 现成 DSI panel 驱动为参考，**保留原 `panel-ilitek-ili9881c.c` 不动**，
  由用户在同目录自建独立文件 `panel-ztl-ili9881c.c`（新符号 `CONFIG_DRM_PANEL_ZTL_ILI9881C`）。
  **实板屏 IC 判定（2026-12-26，据参考内核 `kernel-zhengdianyuanzi`）：Ilitek ILI9881C 系**
  - `ztl-YM568-linux.dts:114-314` 的 `dsi0_panel.panel-init-sequence` 以 `39 05 04 FF 98 81 03 / 04 / 01 / 00`
    四次切页，page3→page4→page1→page0、每页寄存器 `0x01..0xD3` 的写法，正是 ILI9881C 私有页寄存器协议
    （7.3.8 `panel-ilitek-ili9881c.c:2217 ili9881c_switch_page()` 同发 `{0xff,0x98,0x81,page}`）。
  - 参考 dts:97-100 注释 `// id = [98 81 0D]; id-reg = <0x04>;` 也符该系列读 ID 形式。
  - 7.3.8 现成 `panel-ilitek-ili9881c.c` 有 11 块 panel 初始化表；脚本按 `(page,cmd,data)` 与实板序列逐条比对：
    最高 `k101_im2byl02` 命中 98/181，其次 ≤79/182 → **没有一块可直接复用**；三块 800×1280 panel
    （k101_im2byl02 / am8001280g / bsd1218-a101kl68）的时序也都不是实板的 67MHz（hfp12/hs24/hbp24、vfp7/vs2/vbp9）。
  - 因此路线 A 的具体落法 = 自建 `panel-ztl-ili9881c.c`（独立文件，自带 mode + 初始化表 + probe/prepare，
    可参考原驱动写法但原文件私有符号不能直接用）+ `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（已写入 defconfig）
    + `compatible = "ztl,ili9881c-800x1280"`。
    初始化表已从 5.10 dts 逐条转成主线格式，放在 `doc/屏幕驱动移植/ztl-ili9881c-init.inc`
    （4 次切页 + 187 条命令，191 行），代码骨架与 DTS 写法见 §8.4。
- **B. 自写 panel 驱动**（仿写，作为 C 的基础，目的是自学 Linux 驱动编写）
  代码放 `kernel-7.3.8/ztl-panel/B/`（`PANEL_ROUTE=B` 时由顶层 Makefile 自动编入）。
  `compatible` 同样必须是 `"ztl,ili9881c-800x1280"`，并读取同一套 DT 属性
  （`reset-gpios` / `power-supply` / `backlight`）。可参考 `panel-raydium-rm67200.c` /
  `panel-ilitek-ili9881c.c` 的 `drm_panel` + `mipi_dsi_driver` 写法，或把 5.10
  `ztl-YM568-linux.dts:114-314` 的 `panel-init-sequence`（`39/05/15/78` = `data_type + delay + len + payload`）
  转成 `mipi_dsi_dcs_write_buffer()` / `mipi_dsi_dcs_write_seq_multi()` 形式。
- **C. 完全自写 panel 驱动**（从零自己写）
  代码放 `kernel-7.3.8/ztl-panel/C/`（`PANEL_ROUTE=C` 时自动编入），与 `B/` 完全独立，
  适合不看模板从头组织 probe/时序/背光；compatible 与 DT 属性要求同 B。

> 路线互斥：切到 B/C 前把 `defconfig`/`.config` 里的 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 关掉，
> 否则 `ztl-panel/B|C/Makefile` 会直接 `$(error)` 拦截（避免 A 与 B/C 抢同一个 compatible）。
> **DTS 在三条路线之间完全共用，不用改。**

> 历史分析（供路线 A 若选 5.10 BSP 现成实现时参考）：5.10 BSP 在
> `drivers/gpu/drm/panel/panel-simple.c:4733`（`of_get_property(np, "panel-init-sequence", ...)`）
> 与 `:5027`（`.compatible = "simple-panel-dsi"`）实现了 DT 内联初始化序列 + timing 解析；
> 7.3.8 主线 `panel-simple.c` 没有这个扩展，直接整文件替换不可行。
> 另外 7.3.8 主线 `panel-simple.c` 自带若干 `panel_desc_dsi`（如 `auo,b080uan01`、`boe,tv080wum-nl0`），
> 但不含 `simple-panel-dsi`。

### 3.4 背光节点（实板参考）

```dts
backlight: backlight {
	compatible = "pwm-backlight";
	pwms = <&pwm5 0 25000 0>;
	enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>;
	/* brightness-levels / default-brightness-level 按屏规格 */
	power-supply = <&vcc3v3_sys>;
};
&pwm5 { status = "okay"; };
```
注意 7.3.8 evb1 用的是 `pwm4` 且没有 `enable-gpios`——与 5.10 实板（pwm5 + GPIO4_PC5）不同。

---

## 4. 编译 / 验证（用户改完后）

```bash
cd ~/ztl
./build.sh k738              # 重编 Image + dtb + resource.img + boot.img
./build.sh updateimg-linux   # 重打 update.img（dtb 在 resource 分区里，必须重打才生效）
# 烧 output/linux-7.3.8/update.img
```
串口期望（部分）：`rockchip-drm display-subsystem: bound fe040000.vop`、`dsi@fe060000` probe、`mipi-dphy@fe850000` probe、
panel probe、`fb0: ...` / `/dev/dri/card0`。
自查：`dmesg | grep -iE 'drm|dsi|panel|vop|dphy'`、`ls /dev/dri /dev/fb*`。

---

## 5. 待确认 / 仍需实板验证

1. ~~屏分辨率/时序~~ **已确认（2026-12-26 用户确认）**：实板 **1280×800**，内核按 5.10 实板 dts 的竖屏参数用
   `800×1280 @67MHz`（hfp12 / hsync24 / hbp24、vfp7 / vsync2 / vbp9，4 lane）。
   - 旁证：参考内核 5.10 dts 里 `&dsi0` 是唯一 `status="okay"` 的屏，`&route_dsi0` 接 VP1，初始化序列完整；
     `dsi1`(720×1280 的 a568) 与 `edp` 均 `disabled`。
   - 之前 U-Boot 日志的 `720×1280@75MHz`（H:0720 0760 0770 0810 / V:1280 1290 1326 1341）是 **U-Boot 自己那份
     panel 参数**（与内核 5.10 不同源），**不影响内核**；若以后想让 U-Boot logo 也按 1280×800 出，那是另改
     U-Boot 侧屏参（本仓 `~/backup/ztl` 的 u-boot），不在本次内核范围。
2. 屏 IC：判为 **ILI9881C 系**（依据 §3.3）。上板后建议顺手核对一次：FPC 丝印 / 规格书，或读 ID（page 0x04，期望 `98 81 0D`）。
   若实测是 ILI9882T 等近亲，7.3.8 也有 `panel-ilitek-ili9882t.c`，同一套页协议思路，改挂即可。
3. `power-supply` 选哪个（路线 A 自建驱动若沿用原 `ili9881c` 的 probe 写法，`power` 为
   `devm_regulator_get` **必取**；也可自己写成 optional）：
   建议 `vcc5v0_sys`（7.3.8 `rk3568-evb1-v10.dts:96`，always-on 5V、无 GPIO，对应原理图 J20-25/26 供 5V）。
   **不要**用 evb1 的 `vcc3v3_lcd0_n`（:140，靠 GPIO0_PC7 使能，与本板原理图冲突，见 §7.2）。
   `iovcc-supply` 可选（本板不用）；`reset-gpios` 用 GPIO2_PC1（G23）。
4. 引脚冲突（原理图 ATOMPI-CA1 §7.2 vs 5.10 dts）：背光使能 GPIO4_PC5、LCD 3.3V 开关 GPIO0_PC7 两处对不上。
   方案：先不写 `enable-gpios`、不建/不用 `vcc3v3_lcd0_n`；若实板确有控制线（飞线/改版），实测后再补。
5. **第一次带 DRM 启动后的日志（已收集，2026-12-27）**：补上 D-PHY 模拟供电（见文首“调试前提”）后，
   `rockchip-drm display-subsystem: bound fe040000.vop / fe060000.dsi`、`[drm] Initialized rockchip 1.0.0`、
   `fb0: rockchipdrmfb frame buffer device` 正常；`card0-DSI-1` 为 `status=connected`、`enabled=enabled`、
   `modes=800x1280`，背光已亮，无 DSI/panel 报错。
   **旧配置**（12:28 前镜像）下 `.config` 里 `# CONFIG_FB_DEVICE is not set`、`# CONFIG_DEVTMPFS is not set`：只注册内核内部 fb_info，
   没有 `/proc/fb`、`/sys/class/graphics/fb0`、`/dev/fb*`（手工 `mknod` 也打不开，fb 主设备 29 没注册）、`/dev/zero`、`/dev/dri/card0`。
   **已修复并实测（2026-12-27 14:20 镜像 #13）**：`rk3568_minimal_defconfig`/`.config` 加 `CONFIG_FB_DEVICE=y`、`CONFIG_DEVTMPFS=y`、`CONFIG_DEVTMPFS_MOUNT=y`
   重编并重新打包 `boot.img`/`resource.img` 后，`cat /proc/fb` → `0 rockchipdrmfb`，`/dev/fb0`、`/dev/dri/card0`、`/sys/class/graphics/fb0/` 自动出现；
   `dd if=/dev/urandom of=/dev/fb0 bs=4096 count=1000` 后屏幕显示全屏彩色噪点（预期行为，证明显示数据通路打通）。
   注意：只重编 `Image` 不重新打包烧写 `boot.img` 的话，板上仍是旧内核。
   另：`renderD128` 是 GPU 渲染节点，需 `CONFIG_DRM_PANFROST=y`（及 SCMI 时钟）才出现，与显示通路无关，当前 `.config` 未开。
6. ~~probe 里 DT 读数核对~~ **已实测（2026-12-26 22:54，`ZTL_PANEL_DEBUG=1` 停在 `for(;;)`，boot 0.195s）**，输出见 `panel-ztl-ili9881c.c` 的 `= ili9881c probe dump begin/end`：
   - `fe060000.dsi.0` 已绑定、`ili9881c-dsi` 驱动匹配成功，`dsi->name=ili9881c-800x1280 channel=0 lanes=4 format=0(RGB888) attached=0`，`mode_flags=0x803 [VIDEO VIDEO_BURST LPM]`（无 `NO_EOT_PACKET`，即会发 EOT）。
   - `/dsi@fe060000/panel@0` 只有 6 个属性，与 §8.4 的 DTS 完全一致：`compatible="ztl,ili9881c-800x1280"`、`reg=0`、`backlight` phandle `0x5c`、`power-supply` phandle `0x22`、`reset-gpios=<0x55 0x11 0x1>`（第 2 cell = 17 = GPIO2_PC1，第 3 cell = 1 = ACTIVE_LOW）、`name="panel"`。没有 iovcc/vsp/vsn。
   - desc：`init_length=191`（4 次 SWITCH_PAGE 在 0/128/141/190，其余 187 条 COMMAND）、`default_address_mode=0x00`、`mode=67000 kHz / 860×1298 / refresh=60 Hz`、`mode.flags=0x0`（未置 NHSYNC/NVSYNC）。
   - `dsi->hs_rate=0 / lp_rate=0` 属正常：rockchip DSI host 不用这两个字段，`dw-mipi-dsi-rockchip.c` 自己按 `mode->clock * (bpp/lanes) * 10/8` 算 lane 速率（67MHz×24bpp/4lane×10/8 ≈ 502 Mbps，与 §5 速率推导一致）。
   - 两个只影响观感的打印 helper 小瑕疵（功能无影响）：① `reg` 的 4 字节 `00 00 00 00` 被 `ztl_prop_is_string()` 误判为字符串（4 个空串）；建议该函数要求至少 1 个可打印字符。② `u32[N]:` 用 `dev_info` 起头 + `pr_cont` 续打会被拆成两行且后一行无设备前缀；建议先在 `char buf[]` 里 `scnprintf` 好再 `dev_info` 一次。
   - probe 停在 `for(;;)` 时还没 `drm_panel_add()`/`mipi_dsi_attach()`，故无 `/dev/dri/card0`、屏不亮，属预期。

---

## 6. 相关文件索引

| 文件 | 说明 |
|---|---|
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk356x-base.dtsi` | SoC 显示节点：`display_subsystem:131`、`vop:746`、`vop_mmu:782`、`dsi0:793`、`dsi1:821`、`dsi_dphy0:1850`、`dsi_dphy1:1862`、`pwm4:1672` |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 占位显示配置：`backlight:25`、`vcc3v3_lcd0_n:140`、`&dsi0:197`、`panel@0:203`、`&dsi_dphy0:234`、`&pwm4:635`、`&vop:733`、`&vop_mmu:740`、vop 端点:745-755 |
| `kernel-7.3.8/drivers/gpu/drm/rockchip/rockchip_drm_drv.c` | Rockchip DRM 主驱动（:499 match） |
| `kernel-7.3.8/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c` | VOP2 CRTC/plane |
| `kernel-7.3.8/drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c` | DSI host glue（:1686 chip_data、:1740 match、:1402 probe） |
| `kernel-7.3.8/drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c` | DW MIPI DSI 通用桥 |
| `kernel-7.3.8/drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c` | D-PHY 驱动（:856 match rk3568-dsi-dphy） |
| `kernel-7.3.8/drivers/gpu/drm/panel/panel-raydium-rm67200.c` | evb1 占位屏驱动（:453 1080×1920 mode），非实板；B/C 可作参考模板 |
| `kernel-7.3.8/drivers/gpu/drm/panel/panel-ilitek-ili9881c.c` | 7.3.8 现成 ILI9881C 驱动（11 块 panel）——**只读参考，原文件保留不动、不参与编译**：`:2217` switch_page、`:2224` send_cmd_data、`:2231` prepare、`:2294` unprepare、`:2546` probe、`:2707` of_match |
| `kernel-7.3.8/drivers/gpu/drm/panel/panel-ztl-ili9881c.c` | **路线 A 自建驱动文件（用户新建，尚未创建）**：独立 Kconfig `DRM_PANEL_ZTL_ILI9881C`，骨架见 §8.4.1 |
| `kernel-7.3.8/drivers/gpu/drm/panel/Kconfig`、`panel/Makefile` | 已登记 `config DRM_PANEL_ZTL_ILI9881C`（depends on OF/DRM_MIPI_DSI/BACKLIGHT_CLASS_DEVICE）与末行 `obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o` |
| `kernel-7.3.8/doc/屏幕驱动移植/ztl-ili9881c-init.inc` | 实板初始化表已转成主线格式：4 条 `SWITCH_PAGE_INSTR(3/4/1/0)` + 187 条 `COMMAND_INSTR`（191 行），粘进自建文件里的 init 表（宏可在自建文件里同名自定义） |
| `kernel-7.3.8/doc/屏幕驱动移植/dsi的协议层.md` | MIPI 协议层详解（D-PHY / DSI / CSI-2 对照，结合本屏 4-lane 800×1280@67MHz RGB888 与 7.3.8 代码）：速率计算、短/长包与 ECC/CRC、DSI 数据类型、视频/命令模式、DCS、ILI9881C 页命令、5.10 DT 行→线上包映射、CSI-2 协议与 RK3568 CSI 落点 |
| `kernel-7.3.8/drivers/gpu/drm/panel/panel-simple.c` | 主线 panel-simple（**无** simple-panel-dsi / panel-init-sequence） |
| `kernel-7.3.8/drivers/video/backlight/pwm_bl.c`、`drivers/pwm/pwm-rockchip.c` | 背光与 PWM |
| `kernel-7.3.8/arch/arm64/configs/rk3568_minimal_defconfig` | 32 行：原 21 行 + 10 项显示基础 + `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（路线 A 自建驱动开关；详见 §3.1） |
| `kernel-zhengdianyuanzi/arch/arm64/boot/dts/rockchip/ztl-YM568-linux.dts` | 5.10 实板参考：dsi0 panel 89-347（init seq 114-314、timing 316-347）、`&dsi0_panel` 357-362、`&backlight` 696-706；backlight1/dsi1 另有一段 |
| `kernel-zhengdianyuanzi/drivers/gpu/drm/panel/panel-simple.c:4733,5027` | 5.10 BSP 私有 `simple-panel-dsi` / `panel-init-sequence` 实现 |
| `kernel-7.3.8/doc/emmc的驱动移植/readme.md` | 本机已完成的 eMMC 移植记录（工程背景） |
| `kernel-7.3.8/panel_route.conf` | 路线开关：`PANEL_ROUTE=A/B/C`（默认 A） |
| `kernel-7.3.8/ztl-panel/{A,B,C}/` | 路线目录分层：A 仅说明（A 的代码在 `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`）；B/C 各带 Makefile（含路线互斥守卫），目录内 `*.c` 自动编入（§8） |
| `kernel-7.3.8/Makefile` | 顶层新增 `ZTL panel route selector` 解析块 + B/C 的 `drivers-y` 追加（§8.2） |
| `kernel-7.3.8/arch/arm64/configs/rk3568_minimal_defconfig` | 已追加 11 项：10 项显示基础配置（DRM/VOP2/DSI/D-PHY/PWM/背光/FBDEV）+ `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` |

---

## 7. DSI 引脚对应关系（原理图 ATOMPI-CA1_V1.1.1 第 13 / 21 页）

> 来源：`~/ztl/原理图/ATOMPI-CA1_V1.1.1.pdf`（ALIENTEK ATK_RK3568，23 页）：
> 第 13 页 `RK3568_R(MIPI_DSI_TX0/LVDS_TX0)` 与 `RK3568_S(MIPI_DSI_TX1)`、第 21 页 `MIPI DSI`（连接器 J20）、
> 第 8 页 PMUIO2（GPIO0_C4）、第 10 页 VCCIO4/VCCIO7（GPIO2_C1、GPIO4_C5）。
> **注意**：该原理图是 ALIENTEK ATOMPI-CA1，与 ztl-YM568 实板是否完全同版未确认；表中标 ⚠ 的项与 5.10 dts 冲突，以实板为准。

### 7.1 DSI0 差分线（RK3568_R ↔ J20，4 lane，差分阻抗 100Ω±10%）

| SoC 引脚（RK3568_R） | BGA 球号 | 原理图网络 | J20 引脚 | 说明 |
|---|---|---|---|---|
| MIPI_DSI_TX0_D0P/LVDS_TX0_D0P | AH17 | `MIPI_DSI_TX0_D0P/LVDS_TX0_D0P` | 11 | lane0 正 |
| MIPI_DSI_TX0_D0N/LVDS_TX0_D0N | AG17 | `MIPI_DSI_TX0_D0N/LVDS_TX0_D0N` | 10 | lane0 负 |
| MIPI_DSI_TX0_D1P/LVDS_TX0_D1P | AH16 | `MIPI_DSI_TX0_D1P/LVDS_TX0_D1P` | 17 | lane1 正 |
| MIPI_DSI_TX0_D1N/LVDS_TX0_D1N | AG16 | `MIPI_DSI_TX0_D1N/LVDS_TX0_D1N` | 16 | lane1 负 |
| MIPI_DSI_TX0_D2P/LVDS_TX0_D2P | AH14 | `MIPI_DSI_TX0_D2P/LVDS_TX0_D2P` | 8 | lane2 正 |
| MIPI_DSI_TX0_D2N/LVDS_TX0_D2N | AG14 | `MIPI_DSI_TX0_D2N/LVDS_TX0_D2N` | 7 | lane2 负 |
| MIPI_DSI_TX0_D3P/LVDS_TX0_D3P | AH13 | `MIPI_DSI_TX0_D3P/LVDS_TX0_D3P` | 5 | lane3 正 |
| MIPI_DSI_TX0_D3N/LVDS_TX0_D3N | AG13 | `MIPI_DSI_TX0_D3N/LVDS_TX0_D3N` | 4 | lane3 负 |
| MIPI_DSI_TX0_CLKP/LVDS_TX0_CLKP | AH15 | `MIPI_DSI_TX0_CLKP/LVDS_TX0_CLKP` | 14 | 时钟正 |
| MIPI_DSI_TX0_CLKN/LVDS_TX0_CLKN | AG15 | `MIPI_DSI_TX0_CLKN/LVDS_TX0_CLKN` | 13 | 时钟负 |

- 这 10 个球是 **MIPI DSI TX0 / LVDS TX0 复用引脚**（同一组物理球，原理图块名即 `MIPI_DSI_TX0/LVDS_TX0`）；本板走 DSI，不走 LVDS。
- 它们是 SoC 专用 MIPI 高速引脚，**不经 pinctrl 复用**；7.3.8 无需给 `dsi0` 配 pinctrl 组（`dsi0` 只管 `phys=<&dsi_dphy0>`）。
- J20 的 GND 脚（1、3、6、9、12、15、18）把每对差分夹在中间做屏蔽：1-复位-3-（D3N/D3P）-6-（D2N/D2P）-9-（D0N/D0P）-12-（CLKN/CLKP）-15-（D1N/D1P）-18-控制脚。

### 7.2 控制 / 电源 / 同连接器信号（J20 为 26 pin）

| 功能 | J20 引脚 | 原理图网络 | SoC 引脚 / BGA 球号 | 复用 / 电气 | 7.3.8 / 5.10 对应与差异 |
|---|---|---|---|---|---|
| DSI 复位 | 2 | `MIPI_DSI_RESET` | GPIO2_C1 / G23 | GPIO，低有效 | 5.10 `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>` ✓；7.3.8 evb1 占位 GPIO3_PB5 需改 |
| 背光 PWM | 20 | `LCD1_BL_PWM5` | GPIO0_C4 / AD21 | func1 = PWM5（7.3.8 `pwm5_pins = <0 RK_PC4 1>`） | 5.10 `pwms = <&pwm5 0 25000 0>` ✓；7.3.8 evb1 用 pwm4 ✗（GPIO0_C3 在本图是 `WORKING_LEDEN_H`） |
| 背光使能 | —（无此脚） | — | — | 本图未引出；5.10 的 GPIO4_PC5 在本图（AD8）= `SPI3_MISO_M1` ⚠ | 5.10 `enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>` 在本图不成立，勿照抄 |
| 屏供电 | 25、26 | `VCC5V0_SYS` | —（5V 电源） | 25/26 并联并入连接器，C297 100nF 去耦；J20 只有 5V 一档 | 5.10 `power-supply = <&vcc3v3_lcd0_n>` 在本图不存在；7.3.8 evb1 的 `vcc3v3_lcd0_n`（GPIO0_PC7 / AH25 在本图是 `HDMI_TX_CEC_M1`）⚠ 勿照抄；若需 power-supply 用 `vcc5v0_sys`（evb1 dts:96 已有） |
| 屏 ID | 19 | `SARADC_VIN2_LCD_ID` | SARADC_VIN2（ADC 通道 2） | 模拟分压识别屏型号 | 主线 panel 不用；多屏适配可选 |
| 触摸 I2C SCL | 23 | `I2C5_SCL_TP` | 触摸侧（具体 SoC 脚未在本表核对） | I2C5 | 触摸驱动单独配，不属 DSI |
| 触摸 I2C SDA | 22 | `I2C5_SDA_TP` | 同上 | I2C5 | 同上 |
| 触摸复位 | 21 | `TP_RST_L` | 同上 | GPIO，低有效 | 同上 |
| 触摸中断 | 24 | `TP_INT_L` | 同上 | GPIO 中断 | 同上 |
| 地 | 1、3、6、9、12、15、18 + 外壳固定脚 | `GND` | — | 差分屏蔽地 + 电源地 | — |

### 7.3 DSI0 D-PHY 模拟电源（第 13 页）

| SoC 电源脚（RK3568_R） | BGA 球号 | 网络名 | 来源 / 滤波 | 去耦 |
|---|---|---|---|---|
| MIPI_DSI_TX0/LVDS_TX0_AVDD_0V9 | W16 | `MIPI_AVDD_0V9` | `VDDA0V9_IMAGE` → FB5（120Ω-100MHz，L0603） | C146 100nF + C147 100nF（X5R 10V C0201） |
| MIPI_DSI_TX0/LVDS_TX0_AVDD_1V8 | Y17 | `MIPI_AVDD_1V8` | `VCCA1V8_IMAGE` → FB6（120Ω-100MHz，L0603） | C148 1uF + C149 1uF（X5R 10V C0402） |

- 这两路是 SoC 内部电源经磁珠滤波后供给 D-PHY 的，**不是外部 LDO**；7.3.8 的 `inno-dsidphy` 与 `dw-mipi-dsi-rockchip` 都不读取 regulator（grep `supply|regulator` 无命中）→ DTS 不需要给 `dsi_dphy0` / `dsi0` 配 `*-supply`。
- **但上游 PMIC 给它们供电的 RK809 LDO1 `vdda0v9_image` / LDO9 `vcca1v8_image` 必须保持开启**：mainline 没有消费者会去 enable 它们，须在 DTS 加 `regulator-always-on; regulator-boot-on;`，否则 PLL 不起振、DSI 命令发不出去（详见文首“调试前提”，2026-12-27 实测根因）。
- DSI1（第 13 页右上 `RK3568_S(MIPI_DSI_TX1)`）：全部引脚打红叉（NC/悬空），AVDD 直接接地 → 本板只用 DSI0；7.3.8 dts 保持 `dsi1` 关闭，不配 dsi1 panel。

### 7.4 落到 7.3.8 DTS 的写法提示（结合 §7.1–7.3）

> 这份 DTS 是 A/B/C 三条路线共用的唯一一份（不随 `PANEL_ROUTE` 变化）；
> `panel@0` 的 compatible 固定 `"ztl,ili9881c-800x1280"`，属性名固定为 `reset-gpios` / `power-supply` / `backlight`。

- 复位：panel 节点 `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>;`（与 5.10 一致），不要沿用 evb1 占位的 GPIO3_PB5。
- 背光：`&pwm5 { status = "okay"; };`（`pwm5` 节点在 `rk356x-base.dtsi:1683` 已自带 `pinctrl-0 = <&pwm5_pins>` → GPIO0_C4），`backlight { pwms = <&pwm5 0 25000 0>; }`；不要用 evb1 的 pwm4。
- 屏供电：如需 `power-supply`，用 5V 的 `vcc5v0_sys`；不要建 evb1 的 `vcc3v3_lcd0_n` + GPIO0_PC7 那套。
- 背光使能：原理图无此线，先不要写 `enable-gpios`；若实板另有飞线，实测后再补。
- 差分线无 pinctrl 配置；`dsi0` 保持 `status="okay"` + `dsi0_in_vp1` + panel 端点，D-PHY 由 `dsi0` 的 `phys` 自动带起。

### 7.5 核对结论（一句话）

**本图 DSI 屏只依赖 J20 这 26 个脚：5 对差分（10 pin）+ 1 根复位（GPIO2_C1 / G23）+ 1 根 PWM5（GPIO0_C4 / AD21）+ 5V 与 GND；无 PCIe、无 LCD 3.3V 开关、无背光使能脚。**
5.10 dts 的 `enable-gpios = GPIO4_PC5` 与 `power-supply = vcc3v3_lcd0_n (GPIO0_PC7)` 在本原理图对不上，是上板前必须先确认的两处硬差异。

---

## 8. 路线开关与目录分层（panel_route.conf / ztl-panel）

### 8.1 一句话规则

- 改 `kernel-7.3.8/panel_route.conf` 里的 `PANEL_ROUTE=A|B|C`，重新编译即可切换路线；**默认 A**。
- **设备树不分路线**：A / B / C 共用同一份 DTS（`rk3568-evb1-v10.dts` 里同一个 `panel@0` 节点、
  同一个 `compatible = "ztl,ili9881c-800x1280"`、同一套 `reset-gpios` / `power-supply` / `backlight`）。
  切换路线**只改编译开关，不改 DTS，也不复制 DTS**。
- 路线 A：原 `drivers/gpu/drm/panel/panel-ilitek-ili9881c.c` **保留不动**；用户在**同目录自建**
  `panel-ztl-ili9881c.c`，由 `CONFIG_DRM_PANEL_ZTL_ILI9881C` 编入（`panel/Kconfig` + `panel/Makefile` 已登记）。
- 路线 B/C：用户代码放 `ztl-panel/B|C/`；顶层 Makefile 在 `PANEL_ROUTE=B/C` 时追加 `drivers-y += ztl-panel/<路线>/`。
- **路线互斥**：切到 B/C 前必须关掉 `CONFIG_DRM_PANEL_ZTL_ILI9881C`；B/C 的 `Makefile` 里带
  `ifdef CONFIG_DRM_PANEL_ZTL_ILI9881C → $(error ...)` 守卫，不关会直接报错拦住。
- 路由解析与编译目录选择全部收在顶层 `kernel-7.3.8/Makefile`（搜索 `ZTL panel route`）。

```
kernel-7.3.8/
├── panel_route.conf           # ★ PANEL_ROUTE=A/B/C（只认这 3 个值，非法值 make 直接报错）
├── Makefile                   # 解析 conf；B/C 时 drivers-y += ztl-panel/<路线>/
├── ztl-panel/
│   ├── README.md              # 使用说明
│   ├── A/README.md            # 路线A：说明目录（代码在 drivers/gpu/drm/panel/panel-ztl-ili9881c.c）
│   ├── B/{README.md,Makefile} # 路线B：用户自写（仿写，学驱动；Makefile 含互斥守卫）
│   └── C/{README.md,Makefile} # 路线C：用户完全自写（Makefile 含互斥守卫）
└── drivers/gpu/drm/panel/
    ├── panel-ilitek-ili9881c.c    # 7.3.8 原生驱动：保留不动、不参与编译（只读参考）
    ├── panel-ztl-ili9881c.c       # 路线A：用户自建独立文件（新）
    ├── Kconfig                    # 已加 config DRM_PANEL_ZTL_ILI9881C
    └── Makefile                   # 已加 obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o
```

| 路线 | 编译行为 | 代码位置 | 开关 |
|---|---|---|---|
| A（默认） | 顶层不追加目录；`CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 编入自建驱动 | `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`（用户新建） | defconfig 的 `CONFIG_DRM_PANEL_ZTL_ILI9881C` |
| B | `drivers-y += ztl-panel/B/`，`ztl-panel/B/*.c` 全编进内核（built-in） | `ztl-panel/B/` | `panel_route.conf` 的 `PANEL_ROUTE=B` + 关掉 A 的 CONFIG |
| C | `drivers-y += ztl-panel/C/`，`ztl-panel/C/*.c` 全编进内核（built-in） | `ztl-panel/C/` | `panel_route.conf` 的 `PANEL_ROUTE=C` + 关掉 A 的 CONFIG |

- 三条路线的驱动**都必须匹配同一个 compatible** `"ztl,ili9881c-800x1280"`，并按同一批 DT 属性名取值
  （`reset-gpios`、`power-supply`、`backlight`）——这是"一份 DTS 通吃三条路线"的前提。

B/C 目录自带 `Makefile`（无需改；含互斥守卫）：

```make
ifdef CONFIG_DRM_PANEL_ZTL_ILI9881C
$(error PANEL_ROUTE=$(ZTL_PANEL_ROUTE) conflicts with CONFIG_DRM_PANEL_ZTL_ILI9881C=y (route A driver). Disable CONFIG_DRM_PANEL_ZTL_ILI9881C in defconfig/.config first.)
endif

ccflags-y += -I$(src)
ztl_panel_srcs := $(wildcard $(src)/*.c)
ifneq ($(strip $(ztl_panel_srcs)),)
obj-y += $(patsubst $(src)/%.c,%.o,$(ztl_panel_srcs))
endif
```

- `scripts/Makefile.build:33-38` 先 `-include $(objtree)/include/config/auto.conf` 再 `include $(kbuild-file)`，
  所以 B/C 的 `Makefile` 里 `ifdef CONFIG_DRM_PANEL_ZTL_ILI9881C` 能直接看到 `.config` 的开关。
- `src := $(srcroot)/$(obj)` 是 `scripts/Makefile.build:6` 定义的，所以通配写法在 7.3.8 Kbuild 中可用。
- 根 `Kbuild` 有 `obj-y += $(ARCH_DRIVERS)`；顶层 `Makefile` 把 `drivers-y` 导出成 `ARCH_DRIVERS`，
  因此 `drivers-y += ztl-panel/B/` 会被根 Kbuild 接住并递归编译出 `ztl-panel/B/built-in.a` 链进 vmlinux。

### 8.2 顶层 Makefile 实际改动（共两处）

1. 头部（`abs_output := $(CURDIR)` 之后）解析配置：
   ```make
   ZTL_PANEL_ROUTE_CONF := $(abs_srctree)/panel_route.conf
   ZTL_PANEL_ROUTE := $(shell sed -n 's/^...PANEL_ROUTE...=...\([^[:space:]]*\).*/\1/p' \
       $(ZTL_PANEL_ROUTE_CONF) 2>/dev/null | tr -d '\r' | head -n 1)
   # 空/缺文件 → A；非 A/B/C → $(error ...)；export ZTL_PANEL_ROUTE；$(info [ztl-panel] ...)
   ```
2. `ifeq ($(KBUILD_EXTMOD),)` 的 `drivers-y :=` 块内追加：
   ```make
   ifneq ($(filter B C,$(ZTL_PANEL_ROUTE)),)
   drivers-y += ztl-panel/$(ZTL_PANEL_ROUTE)/
   endif
   ```
   路线 A 不追加目录（自建驱动走 Kconfig，不受这里控制）。

> 已用 GNU make 离线验证：路由解析（A/B/C、注释、缺文件、非法值）与 B/C Makefile 的互斥守卫
> （`CONFIG=y` 时报错、无/注释时不报错）均符合预期；尚未在 WSL 实编——用户跑 `./build.sh k738` 时
> 看第一行 `[ztl-panel] PANEL_ROUTE=...` 即可。

### 8.3 路线 A 已做的准备 & 待做

- `rk3568_minimal_defconfig` 末尾已追加（A/B/C 共用显示基础栈 10 项 + 路线 A 自建驱动开关 1 项）：
  ```make
  CONFIG_DRM=y
  CONFIG_DRM_ROCKCHIP=y
  CONFIG_ROCKCHIP_VOP2=y
  CONFIG_ROCKCHIP_DW_MIPI_DSI=y
  CONFIG_DRM_FBDEV_EMULATION=y
  CONFIG_PHY_ROCKCHIP_INNO_DSIDPHY=y
  CONFIG_PWM=y
  CONFIG_PWM_ROCKCHIP=y
  CONFIG_BACKLIGHT_CLASS_DEVICE=y
  CONFIG_BACKLIGHT_PWM=y
  CONFIG_DRM_PANEL_ZTL_ILI9881C=y
  ```
- `drivers/gpu/drm/panel/Kconfig` 已新增 `config DRM_PANEL_ZTL_ILI9881C`
  （`depends on OF` / `DRM_MIPI_DSI` / `BACKLIGHT_CLASS_DEVICE`）。
- `drivers/gpu/drm/panel/Makefile` 已追加 `obj-$(CONFIG_DRM_PANEL_ZTL_ILI9881C) += panel-ztl-ili9881c.o`。
- 原 `panel-ilitek-ili9881c.c` **一字未改**（只作只读参考）；`CONFIG_DRM_PANEL_ILITEK_ILI9881C` 不再启用。
- 屏参数与 IC 已确认（§0.5/§0.6、§3.3）；初始化表已转好（`ztl-ili9881c-init.inc`）。
- **仍待做（属于路线 A，代码/DTS 由用户改）**：见 §8.4 清单。

### 8.4 路线 A 落地清单（ILI9881C / 800×1280；自建独立文件 + 三条路线共用 DTS）

| # | 文件 | 改什么 | 状态 |
|---|---|---|---|
| 1 | `arch/arm64/configs/rk3568_minimal_defconfig` | 路线 A 开关换成 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（去掉 ILITEK 项） | ✅ 已改 |
| 2 | `drivers/gpu/drm/panel/{Kconfig,Makefile}` | 登记新符号 `DRM_PANEL_ZTL_ILI9881C` 与 `panel-ztl-ili9881c.o` | ✅ 已改 |
| 3 | `drivers/gpu/drm/panel/panel-ztl-ili9881c.c` | **用户新建独立文件**（原 `panel-ilitek-ili9881c.c` 保留不动）；写 mode / init 表 / probe / prepare（§8.4.1） | 用户新建 |
| 4 | `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | **三条路线共用这一份 DTS**：`panel@0` 用 compatible `"ztl,ili9881c-800x1280"` + power-supply + reset-gpios；背光换 pwm5；开 `&pwm5`（§8.4.2） | ✅ 已改（AI，A/B/C 通用） |
| 5 | 构建 | `./build.sh k738` → `./build.sh updateimg-linux`（§8.4.3） | 用户跑 |

#### 8.4.1 新建 `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`

**独立性约定**：这是全新文件，**不能 `#include` 原 `panel-ilitek-ili9881c.c`**，也拿不到原文件里的
私有类型/宏/函数（`struct ili9881c_instr`、`struct ili9881c_desc`、`ili9881c_switch_page()`、
`ili9881c_send_cmd_data()` 等都在原 `.c` 里且多为 static）。可以照着原文件写一套自己的，
例如沿用同名宏 `ILI9881C_SWITCH_PAGE_INSTR` / `ILI9881C_COMMAND_INSTR`（自己定义即可，
不会与原驱动冲突，因为原驱动不编译、且各 `.o` 符号互不相干）。

原文件只读参考位置（7.3.8 `panel-ilitek-ili9881c.c`）：

| 要参考的东西 | 原文件位置 |
|---|---|
| 页切换 `{0xff, 0x98, 0x81, page}` | `ili9881c_switch_page()` :2217 |
| 单条命令 `{cmd, data}` 发送 | `ili9881c_send_cmd_data()` :2224（`mipi_dsi_dcs_write_buffer_multi`） |
| prepare 流程（上电/延时/复位/发 init/切回 page0/TE on/exit sleep/display on） | :2231 |
| unprepare 流程（display off / sleep in / 关电 / 复位） | :2294 |
| probe（`devm_drm_panel_alloc`、取 `power`/可选 `iovcc`/`reset`、`drm_panel_of_backlight`、`drm_panel_add`、`mipi_dsi_attach`） | :2546 |
| `of_match` + `mipi_dsi_driver` + `module_mipi_dsi_driver` | :2707 起 |
| 11 块现成 panel 的 mode / desc 写法 | :2370 前后 |

需要自己写的 4 段核心内容：

1）时序（对应 5.10 `display-timings` 800×1280@67MHz，竖屏参数）：

```c
static const struct drm_display_mode ztl_800x1280_default_mode = {
	.clock		= 67000,
	.hdisplay	= 800,
	.hsync_start	= 800 + 12,		/* hfront-porch = <12> */
	.hsync_end	= 800 + 12 + 24,	/* hsync-len    = <24> */
	.htotal		= 800 + 12 + 24 + 24,	/* hback-porch  = <24>，htotal 860 */
	.vdisplay	= 1280,
	.vsync_start	= 1280 + 7,		/* vfront-porch = <7> */
	.vsync_end	= 1280 + 7 + 2,		/* vsync-len    = <2> */
	.vtotal		= 1280 + 7 + 2 + 9,	/* vback-porch  = <9>，vtotal 1298 */
	.width_mm	= 94,			/* 7" 16:10 估；有规格书按规格书，只影响 DPI 上报 */
	.height_mm	= 151,
};
/* 校验：67e6 / (860*1298) = 60.0Hz */
```

2）初始化表（把 `doc/屏幕驱动移植/ztl-ili9881c-init.inc` 的 191 行原样粘进自己的大括号；
先在自己文件里定义好 `ILI9881C_SWITCH_PAGE_INSTR` / `ILI9881C_COMMAND_INSTR` 与指令结构体）：

```c
static const struct ili9881c_instr ztl_800x1280_init[] = {
	ILI9881C_SWITCH_PAGE_INSTR(3),
	ILI9881C_COMMAND_INSTR(0x01, 0x00),
	…（共 4 条 SWITCH_PAGE + 187 条 COMMAND_INSTR，全量见 inc 文件）…
	ILI9881C_SWITCH_PAGE_INSTR(0),
};
```

3）panel 描述（字段名按你自定的结构体来；内容对应）：

```c
static const struct ili9881c_desc ztl_800x1280_desc = {
	.init		= ztl_800x1280_init,
	.init_length	= ARRAY_SIZE(ztl_800x1280_init),
	.mode		= &ztl_800x1280_default_mode,
	.mode_flags	= MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_LPM,
	.lanes		= 4,
};
```

4）`of_match` + 驱动注册（compatible 必须与 B/C 共用）：

```c
static const struct of_device_id ztl_ili9881c_of_match[] = {
	{ .compatible = "ztl,ili9881c-800x1280", .data = &ztl_800x1280_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, ztl_ili9881c_of_match);
/* probe 里同样设置：dsi->mode_flags / dsi->format = MIPI_DSI_FMT_RGB888 / dsi->lanes = 4，
   最后 mipi_dsi_attach(dsi)；用 module_mipi_dsi_driver(ztl_ili9881c_dsi_driver); 注册 */
```

`probe` / `prepare` / `unprepare` 的最小要点（可直接照原驱动 :2231-2306、:2546-2602 的思路写）：

- `probe`：分配 panel（`devm_drm_panel_alloc()` 或 `drm_panel_init()`）；`devm_regulator_get("power")`
  （若沿用原写法为必取，DTS 要给 `power-supply`）；`devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)`；
  `drm_panel_of_backlight(&ctx->panel)`；`drm_panel_add()`；填 `dsi->mode_flags/format/lanes`；
  `mipi_dsi_attach()`。
- `prepare`：使能 `power` → `msleep(5)` → 复位脚拉高 `msleep(20)` → 拉低 `msleep(20)` → 逐条发 init 表
  （`SWITCH_PAGE` 发 `{0xff,0x98,0x81,page}`，`COMMAND` 发 `{cmd,data}`）→ 切回 page0 →
  `TE on` → `exit_sleep_mode` → `msleep(120)` → `display_on`。
- `unprepare`：`display_off` → `enter_sleep_mode` → 关 `power` → 复位脚拉高。
- 可选：`get_modes` 里 `drm_mode_probed_add(connector, drm_mode_duplicate(dev, &mode))`（若自己管 connector）；
  用 `devm_drm_panel_alloc` 时参考原驱动即可。

5.10 DT ↔ 主线驱动逐项对应（都已核对 7.3.8 源码）：

| 5.10 实板 DT（ztl dts） | 值 | 主线自建驱动里的落点 |
|---|---|---|
| `compatible = "simple-panel-dsi"`（:95） | — | `"ztl,ili9881c-800x1280"`（A/B/C 三驱动共用的匹配串） |
| `dsi,lanes`（:113） | 4 | `desc.lanes = 4` → `dsi->lanes` |
| `dsi,format`（:112） | RGB888 | `dsi->format = MIPI_DSI_FMT_RGB888`，无需配 |
| `dsi,flags`（:110-111） | `VIDEO \| VIDEO_BURST \| LPM \| EOT_PACKET` | `desc.mode_flags` 同上；主线用 `MIPI_DSI_MODE_NO_EOT_PACKET` 表示"关闭 EOT"，本板**不要**加它 |
| `reset-gpios`（:359） | `gpio2 RK_PC1 ACTIVE_LOW` | probe `devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)`；prepare 拉高 `reset-delay-ms`(100ms) → 拉低 `init-delay-ms`(80ms)（2026-12-27 已对齐，见 §8.4.4） |
| `power-supply`（:361） | `vcc3v3_lcd0_n` | probe 取 `devm_regulator_get("power")`；本板 DTS 已按参考给 `vcc3v3_lcd0_n`（2026-12-27 对齐） |
| `panel-init-sequence`（:114-314） | 194 条（4 切页 + 190 命令） | `ztl_800x1280_init`：剔除末尾 page0 的 11/29/35 共 3 条 → 191 行 |
| `panel-exit-sequence`（:311-314） | `28 00 01 28` + `28 00 01 10` | unprepare 里 `display_off` + `enter_sleep_mode` 已覆盖 |
| `display-timings`（:318-335） | 800×1280@67MHz | `ztl_800x1280_default_mode` |
| `reset-delay-ms=100` / `init-delay-ms=80` / `enable-delay-ms=60` / 每条后 5ms 延时 | — | 已按参考在驱动中读取 DT 这 6 个延时属性并使用（默认 100/80/60/60/60/60）；逐条 5ms 未加 |
| `backlight = <&backlight>`（:101） | — | `drm_panel_of_backlight()`，缺了屏亮但无背光 |

注意 / 坑：

- **延时**：原序列 190 条命令每条后带 5ms（`05` 字段），5.10 `panel_simple_xfer_dsi_cmd_seq()` 会逐条 msleep；
  原驱动 `ili9881c_prepare()` 只是连续发。若出现白屏/花屏/偶发不亮，优先在发 init 表的循环里加
  `msleep(5)`、或把复位保持 20ms 加大。
- **数据帧类型**：5.10 用 `05`（DCS short write），主线统一 `mipi_dsi_dcs_write_buffer()`（DCS long write，即 39）；
  ILI9881C 两种等效，原驱动 11 块 panel 和实板序列都这么发，照发即可。
- **方向**：这是竖屏 800×1280 参数（和 5.10 一致）；要横屏 1280×800 显示靠用户态旋转（weston/fbcon），驱动不做旋转。
- **evb1 旧属性**：`iovcc-supply`/`vdd-supply`/`vsn-supply`/`vsp-supply` 是 rm67200 用的，
  自建驱动只认你写的属性名（建议沿用 `power` + 可选 `iovcc`）；DTS 里删掉 vdd/vsn/vsp 这几项；
  `iovcc` 本板不用（不设即可）。
- **构建前置**：`panel-ztl-ili9881c.c` 建好前跑 `./build.sh k738` 会报找不到目标
  `drivers/gpu/drm/panel/panel-ztl-ili9881c.o`（因为 defconfig 已开 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`），
  文件名必须是 `panel-ztl-ili9881c.c`（`panel/Makefile` 末行写死），建好即恢复。

#### 8.4.2 通用 DTS（A / B / C 三条路线共用，不区分路线）

> **不论 `PANEL_ROUTE` 选 A、B 还是 C，DTS 都是同一份**：
> 同一个 `panel@0` 节点、同一个 `compatible = "ztl,ili9881c-800x1280"`、同一套属性。
> 不要为不同路线建不同 DTS、不要改 compatible、不要删/加 panel 节点。切路线只改编译开关（§8.1）。

```dts
&dsi0 {
	#address-cells = <1>;
	#size-cells = <0>;
	status = "okay";

	panel@0 {
		compatible = "ztl,ili9881c-800x1280";
		reg = <0>;
		backlight = <&backlight>;
		power-supply = <&vcc3v3_lcd0_n>;	/* 2026-12-27 按 5.10 参考对齐（3.3V LCD 供电） */
		reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>;	/* GPIO2_C1 / G23，5.10 dts:359 一致 */
		reset-delay-ms = <100>;
		enable-delay-ms = <60>;
		prepare-delay-ms = <60>;
		unprepare-delay-ms = <60>;
		disable-delay-ms = <60>;
		init-delay-ms = <80>;

		port {
			panel_in_dsi: endpoint {
				remote-endpoint = <&dsi0_out_panel>;
			};
		};
	};
};
```

背光：`backlight` 节点（dts:25-32）把 `pwms` 从 `pwm4` 改 `pwm5`，按参考加 `enable-gpios`，并打开 `&pwm5`
（`pwm5` 在 `rk356x-base.dtsi:1683` 自带 `pinctrl-0 = <&pwm5_pins>` = GPIO0_C4）：

```dts
&backlight {
	pwms = <&pwm5 0 25000 0>;
	enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>;	/* 与 5.10 参考一致 */
};

&pwm5 {
	status = "okay";	/* 原来这里是 &pwm4，已整体换成 &pwm5；pwm4 保持默认 disabled */
};
```

> **已写入** `rk3568-evb1-v10.dts`（改前备份 `rk3568-evb1-v10.dts.bak-ztl` / `rk3568-evb1-v10.dts.bak-ztl-reg`）：
> ① `backlight` 的 `pwms` → `<&pwm5 0 25000 0>`，并加 `enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>`；
> ② `&dsi0/panel@0`：compatible → `"ztl,ili9881c-800x1280"`，`power-supply` 按 5.10 参考改为 `<&vcc3v3_lcd0_n>`，
>    加 `reset-delay-ms=100` / `enable-delay-ms=60` / `prepare-delay-ms=60` / `unprepare-delay-ms=60` /
>    `disable-delay-ms=60` / `init-delay-ms=80`；`reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>`（backlight/port 不动）；
> ③ `&pwm4 { status = "okay"; }` → `&pwm5 { status = "okay"; }`；
> ④ `&dsi0` 删除 `clock-master`（参考无此属性，7.3.8 驱动也不解析）。
> 其余（`&dsi0_in`/`&dsi0_out`、`&dsi_dphy0`、`&vop`/`&vop_mmu`、`&vp1` 端点）保持原样。

- `brightness-levels` / `num-interpolated-steps` / `default-brightness-level` 沿用 evb1 即可。
- 2026-12-27 之前的“`vcc3v3_lcd0_n`/GPIO4_PC5 勿照抄”是早期按原理图推断的结论；**按用户要求现统一改为与 5.10 参考内核一致**，
  若上板后屏不亮，优先回退 `power-supply`（回 `vcc5v0_sys`）与 `enable-gpios` 两项验证板级差异（见 §8.4.4）。
- `&dsi_dphy0` / `&vop` / `&vop_mmu` / `dsi0_in_vp1` / 端点保持 evb1 原样（§1.2 已核对）。
- 共用 DTS 对三个驱动的约束：① 都用 `"ztl,ili9881c-800x1280"` 匹配；② 都读 `reset-gpios` /
  `power-supply` / `backlight` 这三个属性名（B/C 也要照此读，否则换路线时 DTS 不通）；
  ③ 同一时刻只允许一个驱动编进内核（A 靠 Kconfig，B/C 靠 `panel_route.conf` + 互斥守卫）。

#### 8.4.3 编译 / 验证 / 故障对照

```bash
cd ~/ztl
# 路线 A：defconfig 保持 CONFIG_DRM_PANEL_ZTL_ILI9881C=y 且 panel-ztl-ili9881c.c 已建好
./build.sh k738              # 首行应打印 [ztl-panel] PANEL_ROUTE=A (...)
./build.sh updateimg-linux   # 重打 update.img（dtb 在 resource 分区，必须重打）
# 烧 output/linux-7.3.8/update.img
# 切 B/C：改 panel_route.conf，并关掉 CONFIG_DRM_PANEL_ZTL_ILI9881C；DTS 不动
```

期望串口/dmesg：`rockchip-drm display-subsystem: bound fe040000.vop`、`dsi@fe060000` 与 `mipi-dphy@fe850000` probe、
panel 匹配到自建驱动（`ztl,ili9881c-800x1280`）、`fb0` / `/dev/dri/card0` 出现、`/sys/class/backlight/backlight` 存在。

| 现象 | 先查 |
|---|---|
| 编译报 `No rule to make target 'drivers/gpu/drm/panel/panel-ztl-ili9881c.o'` | 路线 A 的 `.c` 还没建或文件名不对（必须是 `panel-ztl-ili9881c.c`），或切 B/C 时忘了关 `CONFIG_DRM_PANEL_ZTL_ILI9881C` |
| 编译报 `PANEL_ROUTE=B conflicts with CONFIG_DRM_PANEL_ZTL_ILI9881C=y` | 切到 B/C 但路线 A 的 CONFIG 没关：defconfig/.config 里去掉 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` |
| 日志 `Couldn't get our power regulator` | `panel@0` 缺 `power-supply`（或 regulator 名不对 / 驱动里写了必取） |
| 日志 `Couldn't get our reset GPIO` | `reset-gpios` 写错 / gpio2 PC1 被别的节点占用 |
| 无 `/dev/dri`、dmesg 完全没有 drm 行 | defconfig 没生效（树里旧 `.config`、`k738` 未重编）；看编译首行 `[ztl-panel]` |
| 屏黑但背光已亮 | 初始化表或 DSI 链路：核对 `dsi0`/`dphy` 日志、lane=4、mode_flags |
| 背光不亮 | `pwm5` 没 okay / `&backlight` 的 `pwms` 仍指 pwm4 / `panel@0` 缺 `backlight` 属性 |
| 花屏、撕裂、偏移 | 先核 §8.4.1 时序数值；再试去掉 `MIPI_DSI_MODE_VIDEO_BURST` 或加逐条 `msleep(5)` |
| 初始化偶发失败 | 加逐条 `msleep(5)` / 加大复位延时 |

#### 8.4.4 2026-12-27 参数对齐 5.10 参考内核（电源/模式/延时/背光）

按用户要求“与参考内核 `kernel-zhengdianyuanzi` 保持一致”，对当前 7.3.8 路线 A 做了以下对齐（均已写入）：

| 项目 | 修改前 | 修改后（= 5.10 参考） | 文件 |
|---|---|---|---|
| 面板供电 | `power-supply = <&vcc5v0_sys>`（5V） | `power-supply = <&vcc3v3_lcd0_n>`（3.3V，GPIO0_PC7 使能） | `rk3568-evb1-v10.dts` |
| 视频模式标志 | `VIDEO \| VIDEO_BURST \| LPM` | 加 `MIPI_DSI_MODE_NO_EOT_PACKET`（7.3.8 是 5.10 `MIPI_DSI_MODE_EOT_PACKET` 的同值 BIT(9) 更名，语义一致） | `panel-ztl-ili9881c.c` `ztl_800x1280_desc` |
| 尾部命令顺序 | `0x35` → `0x11` → sleep120 → `0x29` | `0x11` → sleep120 → `0x29` → sleep120 → `0x35` | `panel-ztl-ili9881c.c` `ili9881c_prepare()` |
| 复位/使能延时 | 写死 5/5 + 20/20ms，无 DT 解析 | 驱动解析 `reset-delay-ms`(100)/`enable-delay-ms`(60)/`prepare-delay-ms`(60)/`unprepare-delay-ms`(60)/`disable-delay-ms`(60)/`init-delay-ms`(80)（DT 未配时用该默认值）；新增 `enable/disable` 回调 | `panel-ztl-ili9881c.c` |
| 背光使能 | 无 | `enable-gpios = <&gpio4 RK_PC5 GPIO_ACTIVE_HIGH>` | `rk3568-evb1-v10.dts` `backlight` |
| `clock-master` | `&dsi0` 带 `clock-master;` | 删除（参考无、驱动不解析） | `rk3568-evb1-v10.dts` |

说明与验证点：

- 早期按原理图推断的“J20 为 5V 供电、GPIO4_PC5 为 `SPI3_MISO_M1`、`vcc3v3_lcd0_n` 由 GPIO0_PC7 使能但本板未用”
  与参考 DTS 冲突；本次按用户要求统一采用参考值。**重编烧板后若屏不亮**，优先回退 `power-supply` 与 `enable-gpios`
  两项（其余纯驱动参数不影响供电），再对比 dmesg/背光。
- 参考的 `dsi0` 带 `hclk/HCLK_VO`、`video_phy0` 带 `pclk_host/video-phy` 兼容串、lane rate 按 `10/9`（≈446M）
  属于平台/驱动结构差异，7.3.8 驱动不解析或不使用，本次未改（当前 `502.5M` 已能点亮）。
- 面板 init 表 191 条仍与参考逐条一致；本次仅补尾部 3 条顺序与延时。

#### 8.4.5 2026-12-27 收尾：纯色写入、fbcon 光标 / blank、左边缘彩线根因（同步极性）

实板验证结论：烧入含本节修改的固件后，整屏纯红显示正常、无软件光标、左边缘彩线消失；`cat /tmp/full > /dev/fb0` 后回读 md5 与写入完全一致（纯红 XRGB8888 `00 00 FF 00`，4096000 字节，md5 `ad6d70fa422328f9049ae5d460ee9bb9`）。

1. **纯色测试方法**（board 无 python，用 busybox sh）：
   ```sh
   echo 0 > /sys/class/graphics/fb0/blank          # 先解除消隐
   printf '\000\000\377\000' > /tmp/px              # XRGB8888 小端：B=00 G=00 R=FF X=00
   i=0; while [ $i -lt 1024 ]; do cat /tmp/px; i=$((i+1)); done > /tmp/red4k   # 4096B
   i=0; while [ $i -lt 1000 ]; do cat /tmp/red4k; i=$((i+1)); done > /tmp/full # 4096000B = 800*1280*4
   cat /tmp/full > /dev/fb0                        # 注意 /dev/fb0 的 size 为 4096000
   dd if=/dev/fb0 of=/tmp/fbback bs=4096 count=1000 2>/dev/null
   md5sum /tmp/full /tmp/fbback                    # 两者应相同
   ```
   - 不能直接 `dd if=/tmp/red of=/dev/fb0`（4B 源读到 EOF 只写 4B，输出 `1+0 records`），需先拼满整屏文件。
   - `/sys/class/graphics/fb0/blank` 若为 `4`（FB_BLANK_POWERDOWN，console blank 定时器触发）时写 fb0 也不显示，必须 `echo 0`；可在 bootargs 加 `consoleblank=0` 或启动脚本固定置 0。

2. **fbcon 光标造成“鼠标状小矩形”/ md5 不一致**：
   - `/proc/consoles` 可能只有 `ttyS2`，但 `/sys/class/vtconsole/vtcon1/name` 为 `(M) frame buffer device` 且 `bind=1`，fbcon 仍挂在 `fb0` 上会向显存绘制 25×80 文本及闪烁软件光标，所以纯色画面上出现黑色/反色小矩形，且读回 md5 ≠ 写入 md5。
   - 解绑：`echo 0 > /sys/class/vtconsole/vtcon1/bind`，内核打印 `Console: switching to colour dummy device 80x25`，光标/文本消失，读回 md5 与写入一致。解绑后若屏幕黑，执行 `echo 1 > /sys/class/graphics/fb0/blank; echo 0 > /sys/class/graphics/fb0/blank; cat /tmp/full > /dev/fb0` 让 DRM 重新提交并重写。

3. **左边缘彩线根因：DRM display mode 缺少同步极性 flags**
   - 参考 5.10 DTS 的 `display-timings` 写有 `hsync-active = <0>; vsync-active = <0>;`；参考内核 `simple-panel-dsi` 走 `of_get_drm_display_mode()`，会自动生成带 `DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC` 的 mode。
   - 我们的 `ztl_800x1280_default_mode` 只填了时序数值，**漏了 `.flags`**；`dw-mipi-dsi.c` 的 `dw_mipi_dsi_dpi_config()` 依据 `mode->flags` 设置 `DSI_DPI_CFG_POL` 的 `HSYNC_ACTIVE_LOW / VSYNC_ACTIVE_LOW`。flags 缺失 → DSI 侧按 active-high 处理同步，列边界错位，表现为纯色时左边缘一条竖线（且不随 fbcon 解绑消失）。
   - 修复（`panel-ztl-ili9881c.c` `ztl_800x1280_default_mode`）：
     ```c
     .flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
     ```
   - 重编 Image 并重打包 `boot.img` / `resource.img` 烧板后验证彩线消失。若仍有边缘异常，再继续调 HBP/HSW 或面板 init 表。

---

## 9. 附：触摸（Goodix GT928，I2C5）启用记录（2026-12-27，已实板验证）

触摸与 LCD 同属 ZTL 模组，走 **I2C5（100kHz）+ GPIO3**，与屏幕共用 `vcc3v3_lcd0_n`（GPIO0_PC7 使能）。

### 9.1 原状态（触摸未开启）

- `/dev/input/` 不存在，`/proc/bus/input/devices` 为空，`dmesg` 无 goodix/touch 日志。
- `/sys/bus/i2c/devices/` 只有 `1-0014`：旧 DTS 在 `&i2c1` 挂了个 `goodix,gt1151`（gpio0 PB5/PB6），与参考板不符。
- 7.3.8 `.config` 里 `CONFIG_INPUT_TOUCHSCREEN`、`CONFIG_TOUCHSCREEN_GOODIX`、`CONFIG_INPUT_EVDEV` 全部未开；7.3.8 只有主线 `goodix.c`，没有参考内核的厂商 `gt9xx` 驱动。

### 9.2 方案选择：直接用主线 `goodix.c`（不移植厂商 gt9xx）

核对后确认主线 `drivers/input/touchscreen/goodix.c` 可直接驱动本触控芯片：

- 芯片实际回读 **ID 928**，主线 `goodix.c` 已支持（`"928"` 映射到 `gt911_chip_data`，与 GT911/GT1151 同一套读写与配置流程）；`compatible` 用 `"goodix,gt911"` 即可，也可写成 `"goodix,gt928"`。
- 主线驱动支持 `irq-gpios` / `reset-gpios`、`AVDD28-supply` / `VDDIO-supply`，以及 `touchscreen-size-x/y` 等属性。
- 不需要移植厂商 `gt9xx` 的 3000 行旧代码与 `CONFIG_TOUCHSCREEN_GT9XX`。

### 9.3 实际修改

1. **内核配置**（`arch/arm64/configs/rk3568_minimal_defconfig` 与 `.config` 同步）：

   ```
   CONFIG_INPUT_EVDEV=y
   CONFIG_INPUT_TOUCHSCREEN=y
   CONFIG_TOUCHSCREEN_GOODIX=y
   ```

   `drivers/input/touchscreen/Makefile` 已有 `obj-$(CONFIG_TOUCHSCREEN_GOODIX) += goodix_ts.o`，无需改 Kconfig/Makefile。

2. **DTS**（`arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`）：
   - 删除 `&i2c1` 下旧的 `touchscreen0: goodix@14` 及 pinctrl `touchscreen { touch_int/touch_rst }`；`&i2c1` 仅保留 `status = "okay";`。
   - 新增 `&i2c5` 节点（100kHz）与 pinctrl `goodix_gpio { gtxx_gpio }`（GPIO3 PA7/PB0 均为 GPIO，pull-none）：

   ```dts
   &i2c5 {
   	status = "okay";
   	clock-frequency = <100000>;

   	gt911@14 {
   		compatible = "goodix,gt911";
   		reg = <0x14>;
   		pinctrl-names = "default";
   		pinctrl-0 = <&gtxx_gpio>;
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
   ```

   - 触摸与屏幕共用 `vcc3v3_lcd0_n`；该 regulator 已补 `regulator-boot-on; regulator-always-on;`，保证开机即拉高 GPIO0_PC7，触摸 probe 时电源已就绪（厂商 `gt9xx` 的 `gtp_power_switch()` 实际为空，不控制 regulator）。
   - `irq-gpios` / `reset-gpios` 均用 `GPIO_ACTIVE_HIGH`：主线复位流程在 `addr == 0x14` 时拉高 INT 选地址，再拉高 RST。

### 9.4 编译与烧板

- 改了 `Image`（驱动/配置）和 `resource.img`（DTS），必须**重编 Image 并重打 `boot.img`、`resource.img`** 后整包烧录；只换 Image 不会生效。
- 参考内核的 `goodix,cfg-group0`（186 字节）**不要**直接当 firmware bin 用：其校验字节不符合主线 `goodix_check_cfg_8` 的 8 位补码校验，会被拒绝。主线缺 `goodix_928_cfg.bin` 时会打一条 `Direct firmware load ... failed with error -2`，随后从芯片内部读配置，可忽略。

### 9.5 实板验证结果

```sh
ls /sys/bus/i2c/devices/     # 出现 5-0014、i2c-5
ls /dev/input/               # event0
cat /proc/bus/input/devices  # Name="Goodix Capacitive TouchScreen"
dmesg | grep -iE 'goodix|input'
```

实际日志：

```
Goodix-TS 5-0014: ID 928, version: 6010
Goodix-TS 5-0014: Direct firmware load for goodix_928_cfg.bin failed with error -2
input: Goodix Capacitive TouchScreen as /devices/platform/fe5e0000.i2c/i2c-5/5-0014/input/input0
```

`/proc/bus/input/devices`：

```
I: Bus=0018 Vendor=0416 Product=03a0 Version=6010
N: Name="Goodix Capacitive TouchScreen"
P: Phys=input/ts
S: Sysfs=/devices/platform/fe5e0000.i2c/i2c-5/5-0014/input/input0
H: Handlers=kbd event0
B: PROP=2
B: EV=b
B: KEY=400 0 0 0 2000000000000001 f800000000000000
B: ABS=265800000000003
```

`hexdump -C /dev/input/event0` 解析（64 位 `input_event` 24 字节/条）：

- `03 00 39 00` = EV_ABS / `ABS_MT_TRACKING_ID`，按下为 0/1/2，抬起为 `ff ff ff ff`（-1）；
- `03 00 35 00` = `ABS_MT_POSITION_X`（800 范围内）、`03 00 36 00` = `ABS_MT_POSITION_Y`（1280 范围内）；
- `03 00 30/32 00` = `ABS_MT_TOUCH_MAJOR/WIDTH_MAJOR`；
- `01 00 4a 01` = EV_KEY / `BTN_TOUCH`（1 按下 / 0 抬起）；
- `03 00 00/01 00` = `ABS_X/ABS_Y`，与 MT 坐标一致；`00 00 00 00` = `SYN_REPORT`。
- 实测按下、移动、抬起三组事件完整，坐标在 800×1280 内，tslib / Qt / Android 类应用可直接使用。

### 9.6 方向调整（如实际触摸方向与屏不一致）

在 `gt911@14` 中按需增加，改完重编 DTB/resource.img 重烧：

- 左右反：`touchscreen-inverted-x;`
- 上下反：`touchscreen-inverted-y;`
- X/Y 互换（横竖屏方向不同）：`touchscreen-swapped-x-y;`

### 9.7 排障对照

| 现象 | 原因 / 处理 |
|---|---|
| 无 `/dev/input/event0` | 配置未生效（确认 `INPUT_EVDEV` / `INPUT_TOUCHSCREEN` / `TOUCHSCREEN_GOODIX` 均 `=y` 并重编）或 DTS 未重新打包 `resource.img` |
| 无 `5-0014` | 检查 `i2c5` 状态、GPIO3 PA7/PB0 是否被其他节点占用、`vcc3v3_lcd0_n` 是否 `enabled` |
| probe 报 regulator/GPIO 获取失败 | `AVDD28-supply` / `VDDIO-supply` / `irq-gpios` / `reset-gpios` 缺失或属性名写错（主线用 `irq-gpios`、`reset-gpios`，不是厂商的 `goodix_irq_gpio`） |
| 有 `5-0014` 无 `event0` | 看 `dmesg` 中 `Goodix-TS 5-0014:` 的报错，常见为 I2C 读配置失败（供电/时序/地址） |
| 坐标方向相反 | 按 §9.6 加对应 `touchscreen-*` 属性 |

---

## 10. 附：路线 B 自写 panel 驱动实现与实板验证（2026-12-27）

路线 A（`drivers/gpu/drm/panel/panel-ztl-ili9881c.c`）验证通过后，按 `panel_route.conf` 切到路线 B，功能行为与 A 完全一致，仅去掉 A 中未被使用的多面板描述符、调试打印等代码。

### 10.1 配置切换（已改好）

- `panel_route.conf`：`PANEL_ROUTE=B`（顶层 Makefile 打印 `[ztl-panel] PANEL_ROUTE=B`，并按 `drivers-y += ztl-panel/B/` 把该目录所有 `.c` 编入 `Image`）。
- `arch/arm64/configs/rk3568_minimal_defconfig` 与 `.config`：`# CONFIG_DRM_PANEL_ZTL_ILI9881C is not set`（关闭路线 A 驱动；`ztl-panel/B/Makefile` 会检查互斥，开着会直接编译报错）。
- 方案配置备份：`arch/arm64/configs/屏幕配置方案/{A,B,C}/rk3568_minimal_defconfig`；回退 A 时拷回 `A` 版并恢复 `.config` 中 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`、`PANEL_ROUTE=A`。
- `CONFIG_DRM_PANEL`、`CONFIG_DRM_MIPI_DSI`、`CONFIG_DRM_KMS_HELPER` 仍由 `DRM_ROCKCHIP` 等 select 为 `y`；DTS 与 A 共用，不需改动。

### 10.2 驱动实现（`ztl-panel/B/panel-ztl-b.c`，518 行）

| 项 | 实现 |
|---|---|
| compatible / driver name | `"ztl,ili9881c-800x1280"` / `"panel-ztl-b-dsi"` |
| 初始化表 | 191 条，由 A 的 `ztl_800x1280_init[]` 自动抽取并逐条比对一致；切页 `ZTL_B_SWITCH_PAGE(page)`（4 字节 `FF 98 81 page`），命令 `ZTL_B_CMD(cmd,data)`（2 字节），尾条 `SWITCH_PAGE(0)` |
| mode | `clock=67000`，800x1280，HFP/HBP/HBL=12/24/24，VFP/VPW/VBP=7/2/9，94x151mm，`.flags = DRM_MODE_FLAG_NHSYNC \| DRM_MODE_FLAG_NVSYNC` |
| DSI | `lanes=4`，`MIPI_DSI_FMT_RGB888`，`MIPI_DSI_MODE_VIDEO \| VIDEO_BURST \| LPM \| NO_EOT_PACKET` |
| prepare | `regulator_enable(power)` -> sleep 60ms -> 拉低 reset（逻辑 1，DT 为 `GPIO_ACTIVE_LOW`）sleep 100ms -> 释放 sleep 80ms -> 发 191 条 init 表（每条检查错误）-> 切 page0 -> `0x11` sleep 120ms -> `0x29` sleep 120ms -> `0x35`（`MIPI_DSI_DCS_TEAR_MODE_VBLANK`） |
| unprepare | `0x28` -> `0x10` -> `regulator_disable` -> 拉低 reset -> sleep 60ms |
| enable/disable | 分别 sleep `enable-delay-ms`/`disable-delay-ms` |
| get_modes | `drm_mode_duplicate` + name + `DRIVER \| PREFERRED` + `drm_mode_probed_add`；设置 `display_info.width_mm/height_mm/subpixel_order` |
| probe | `devm_drm_panel_alloc` -> `mipi_dsi_set_drvdata` -> `devm_regulator_get("power")` -> `devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)` -> 读 6 个延时（默认 100/60/60/60/60/80）-> `prepare_prev_first = true` -> `drm_panel_of_backlight`（错误原样返回以支持 `-EPROBE_DEFER`）-> `drm_panel_add` -> 设置 `mode_flags/format/lanes` -> `mipi_dsi_attach` |
| remove | 7.3.8 签名为 `void`：`mipi_dsi_detach` + `drm_panel_remove` |

### 10.3 编译与烧板

```sh
cd ~/ztl && ./build.sh k738        # 顶部应打印 [ztl-panel] PANEL_ROUTE=B，日志含 ztl-panel/B/panel-ztl-b.o
./build.sh linux-updateimg
# 整包烧录 boot.img / resource.img（DTS 未变，但整包烧更稳）
```

### 10.4 实板验证结果（内核 `#16 SMP PREEMPT Sun Dec 27 16:36:50 CST 2026`）

```sh
uname -a
# Linux rk3568-buildroot 7.3.8 #16 SMP PREEMPT Sun Dec 27 16:36:50 CST 2026 aarch64 GNU/Linux
ls /sys/bus/mipi-dsi/drivers/
# panel-ztl-b-dsi
ls -l /sys/bus/mipi-dsi/devices/
# lrwxrwxrwx ... fe060000.dsi.0 -> ../../../devices/platform/fe060000.dsi/fe060000.dsi.0
cat /sys/class/drm/card0-DSI-1/status
# connected
```

- `dmesg` 中 VOP2/DSI/inno D-PHY 绑定与 `fb0: rockchipdrmfb` 注册与路线 A 一致，`ztl-poll`/`-110` 等报错均无。
- 解绑 fbcon（`echo 0 > /sys/class/vtconsole/vtcon1/bind`）、解除消隐（`echo 0 > /sys/class/graphics/fb0/blank`）后写入 4096000 字节纯红（md5 `ad6d70fa422328f9049ae5d460ee9bb9`）：**整屏纯红、无鼠标光标、左边缘彩线消失，回读 md5 与写入一致**。
- 结论：路线 B 自写驱动实板点亮通过，功能与路线 A 等价；`ztl-panel/B/` 可作为路线 C 的起点。

---

## 11. 路线 C 验证通过、切回路线 A 与内核开机 logo（2026-12-27）

### 11.1 路线 C 结果与配置回退到 A

- 路线 C（`ztl-panel/C/panel-ztl-c.c`，373 行，驱动名 `panel-ztl-c-dsi`，扁平 390 字节 DSI 初始化流）已实板验证通过（用户反馈“c方案也过了”）。
- 按用户要求切回路线 A，并恢复配置：
  - `panel_route.conf`：`PANEL_ROUTE=A`（顶层 Makefile 不再追加 `ztl-panel/B|C/`，只走 `CONFIG_DRM_PANEL_ZTL_ILI9881C` 对应的 `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`）。
  - `arch/arm64/configs/rk3568_minimal_defconfig` 与 `.config`：恢复 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`。
  - `arch/arm64/configs/屏幕配置方案/A/rk3568_minimal_defconfig`：同步追加本次新增的 logo 配置（见 §11.3），与当前 defconfig 完全一致。
  - DTS、`compatible = "ztl,ili9881c-800x1280"`、触摸节点均不改；`ztl-panel/B/`、`ztl-panel/C/` 目录保留但不参与编译。

### 11.2 开机 logo 机制核对：logo.bmp 与 logo_kernel.bmp

| 文件 | 设计由谁显示 | 加载方式 | 当前主线 7.3.8 状态 |
|---|---|---|---|
| `logo.bmp` | **U-Boot 阶段** | `board_late_init()` → `rockchip_show_logo()`（`CONFIG_DRM_ROCKCHIP`）；`rockchip_display.c` 从 resource.img 按 DTS 属性 `logo,uboot` 指定的名字加载并显示 | **不显示**：① 主线 DTS 的 `display_subsystem` 节点没有 `logo,uboot`/`logo,kernel` 属性，`ulogo_name` 为空；② 更关键的是 U-Boot 的 `rockchip_panel` 驱动只匹配 `simple-panel`/`simple-panel-dsi`/`simple-panel-spi`，不认 `ztl,ili9881c-800x1280`，也没有本屏的初始化序列，U-Boot 阶段点不亮这块 DSI 屏 |
| `logo_kernel.bmp` | **内核阶段**（Rockchip BSP 方案） | resource.img 里已带该文件（`.rk-kernel.conf` 已配置 `scripts/mkimg` 打包）；U-Boot 在 `rockchip_display_fixup()` 中把它读入并生成 `rockchip,drm-logo` reserved-memory 传给内核；BSP 内核用 `drivers/gpu/drm/rockchip/rockchip_drm_logo.c` 解析显示 | **不显示**：主线 7.3.8 没有 `rockchip_drm_logo.c` 这套 BSP logo 驱动（`kernel-5.10` 才有），所以只把文件打进 resource.img 并不会显示 |
| 主线 `CONFIG_LOGO` | **内核阶段**（主线通用方案） | 编译进内核的 PPM 图（`drivers/video/logo/logo_linux_clut224.ppm`），fbcon 接管 fb0 时调用 `fb_show_logo()` 绘制（`drivers/video/fbdev/core/fbcon.c` + `fb_logo.c`） | 原 `.config` 为 `# CONFIG_LOGO is not set`，所以内核阶段也没有任何 logo |

结论：`logo.bmp` 确实是 U-Boot 阶段用的，但当前 U-Boot 既没配 `logo,uboot` 也驱动不了这块自定义 panel，所以 U-Boot 阶段实际无图；`logo_kernel.bmp` 是 BSP 内核专属机制，主线 7.3.8 不支持。主线内核要出开机 logo，正确做法是启用 `CONFIG_LOGO` 并用自定义 PPM 替换默认企鹅。

### 11.3 本次修改：启用主线内核开机 logo

1. 配置（defconfig + `.config` + `屏幕配置方案/A` 备份均已同步）：
   ```text
   CONFIG_FRAMEBUFFER_CONSOLE=y
   CONFIG_LOGO=y
   CONFIG_LOGO_LINUX_CLUT224=y
   ```
2. logo 图片转换（`logo_kernel.bmp` → `drivers/video/logo/logo_linux_clut224.ppm`）：
   - 原 `logo_kernel.bmp` 为 1280×800、24bpp、纯灰度（256 个灰度级）；`pnmtologo` 只接受 **ASCII PNM（P1/P2/P3）**，P6 二进制会被拒绝（`pnmtologo.c`：“Binary PNM is not supported”），且 CLUT224 最多 224 色。
   - 用脚本 `doc/屏幕驱动移植/logo_bmp_to_ppm.py` 把 256 级灰度均匀映射为 224 级（保留 0 黑 / 255 白），输出 P3 PPM。
   - **必须先旋转到 800×1280**：本屏 panel mode 为 `hdisplay=800, vdisplay=1280`（见 `ztl_800x1280_default_mode`），且 DTS/启动参数没有任何 rotation，所以 fb0 实际是 **800×1280 竖屏**，`info->var.xres=800, yres=1280`；而 `logo_kernel.bmp` 是 1280×800 横图。直接转成 1280×800 会被 `fb_logo.c` 的 `fb_do_show_logo()` 开头这段**静默丢弃**：
     ```c
     if (image->width > info->var.xres || image->height > info->var.yres)
         return;
     ```
     （1280 > 800，直接 return，不打印任何日志，所以看起来“完全没显示”。）
   - 实测确定：面板对 fb 内容的显示映射等价于**把 fb 图 P 顺时针旋转 90°**（`V = rot_cw(P) = fliplr(P^T)`；`transpose` 只对了一半，所以上板后看着“像原图”其实已经镜像了）。整机装入外壳后屏幕为 1280×800 横屏（排线/主板在底部），需要把内容摆正。
   - **最终采用 `upright` + `fbflip=flipud`**：把 `logo_kernel.bmp` 侧躺内容顺时针转 90° 得到可读横条（738×160），居中放到 1280×800 黑底横屏的 (271,320) 得到可见画面 V；再按面板映射反解 fb 内容 `P = rot_ccw(V)` 写成 800×1280 的 PPM。实板反馈：只用 `upright`（即 `P = V^T`）时，屏幕显示成**左右镜像**（字正但反着、POWER 在右侧、中文在左侧、位置仍在中间高度），所以在 P 上再做一次**上下翻转（`flipud`）** 即可把镜像翻回来：
     ```sh
     python3 doc/屏幕驱动移植/logo_bmp_to_ppm.py logo_kernel.bmp \
         drivers/video/logo/logo_linux_clut224.ppm 224 upright preview.png flipud
     # 输出:
     # upright strip: 738x160 pasted at (271,320) on 1280x800
     # preview saved: preview.png (screen-visible 1280x800)
     # wrote .../logo_linux_clut224.ppm: 800x1280, 224 colors, rotate=upright, fbflip=flipud
     ```
     `preview.png` 即摆正后的屏幕可见效果（黑底 + 居中横向 “POWER 安徽帕维尔智能技术有限公司”）。已校验：`rot_cw(P) == preview.png` 全部 1,024,000 像素逐点一致（bad=0）。
   - **垂直微调（`y_shift`）**：公式为 `y0 = (800 - 字体高160) / 2 = 320`，即横条占可见画面 y=320~479、中心正好 400。实板反馈“方向对了但字体偏下”，用第 7 个参数 `y_shift`（负值=上移）补偿面板可视区相对 fb 的纵向偏心。当前实板取 **`-60`**（横条上移到 y=260~419）：
     ```sh
     python3 doc/屏幕驱动移植/logo_bmp_to_ppm.py logo_kernel.bmp \
         drivers/video/logo/logo_linux_clut224.ppm 224 upright preview.png flipud -60
     # 输出: upright strip: 738x160 pasted at (271,260) on 1280x800
     ```
     如仍偏下/偏上，调整最后一个参数重新生成即可（每次改完只需重建内核并烧板）。
   - 原图备份为 `drivers/video/logo/logo_linux_clut224.ppm.bak-ztl-orig`。
3. 显示时机与效果：内核启动、DRM/fbcon 接管 fb0 时，屏幕可见 1280×800 黑底上居中显示横向摆正的 “POWER 安徽帕维尔智能技术有限公司”（738×160 条）；随后控制台文字只占用底部区域。注意：
   - `fbcon=logo-pos:center` 可让 logo 居中（当前全屏图不需要加）。
   - bootargs 若加 `quiet`（`console_loglevel <= 4`），`fbcon.c` 会主动隐藏 logo；当前 DTS bootargs 没有 `quiet`，不要加。
   - 若要从 U-Boot 第一屏开始就显示 `logo.bmp`，还需改 U-Boot（给 panel 注册兼容名并补 U-Boot 格式的 `panel-init-sequence`、供电/复位时序，DTS 加 `logo,uboot`/`logo,kernel`）；本次未改 U-Boot。

### 11.4 编译、烧板与验证

```sh
cd ~/ztl && ./build.sh k738        # 开头应打印 [ztl-panel] PANEL_ROUTE=A
# 编译日志应出现 panel-ztl-ili9881c.o 与 drivers/video/logo/logo_linux_clut224.o
./build.sh linux-updateimg
# 整包烧录
```

板上验证：

```sh
ls /sys/bus/mipi-dsi/drivers/        # 应看到 ili9881c-dsi（路线 A 驱动 .name）
cat /sys/class/drm/card0-DSI-1/status # connected
# 开机过程中应看到整屏 logo；之后按原纯红流程验证：
# echo 0 > /sys/class/vtconsole/vtcon1/bind; echo 0 > /sys/class/graphics/fb0/blank
# 写入 4096000 字节纯红（md5 ad6d70fa422328f9049ae5d460ee9bb9），回读 md5 一致、无光标、无彩线
```

---

## 12. 附：HDMI 引脚核对（2026-12-27，HDMI 移植准备）

> 依据原理图 `ATOMPI-CA1_V1.1.1.pdf`：
> **第 13 页**（`13_ATK_RK3568_VO Interface_1.SchDoc`，RK3568_Q HDMI2.0 TX 模拟部分）、
> **第 17 页**（`17_ATK_RK3568_AUDIO_HDMI.SchDoc`，HDMI 连接器与 DDC/CEC/HPD/5V）、
> **第 8 / 10 页**（GPIO 复用表：CEC 与 DDC）。当前主线 `.config` 中 HDMI 驱动未编（`# CONFIG_ROCKCHIP_DW_HDMI is not set`）。

### 12.1 SoC ↔ 连接器信号（TMDS，100Ω±10% 差分）

| SoC 球号 | SoC 引脚名 | 网络 / 串阻 | 连接器 P1 脚（TYPE A） | 备注 |
|---|---|---|---|---|
| AG22 | HDMI_TX_D2P | R74 2.2R 5% → `HDMI_TX2P_PORT` | 1 D2P | 差分对，100Ω±10% |
| AH22 | HDMI_TX_D2N | R75 2.2R 5% → `HDMI_TX2N_PORT` | 3 D2N | |
| AG21 | HDMI_TX_D1P | R76 2.2R 5% → `HDMI_TX1P_PORT` | 4 D1P | |
| AH21 | HDMI_TX_D1N | R77 2.2R 5% → `HDMI_TX1N_PORT` | 6 D1N | |
| AG20 | HDMI_TX_D0P | R78 2.2R 5% → `HDMI_TX0P_PORT` | 7 D0P | |
| AH20 | HDMI_TX_D0N | R79 2.2R 5% → `HDMI_TX0N_PORT` | 9 D0N | |
| AH19 | HDMI_TX_CLKP | R80 2.2R 5% → `HDMI_TXCLKP_PORT` | 10 CLKP | |
| AG19 | HDMI_TX_CLKN | R81 2.2R 5% → `HDMI_TXCLKN_PORT` | 12 CLKN | |

- 连接器屏蔽地：脚 2/5/8/11 分别为 G_D2/G_D1/G_D0/G_CLK（均接 GND），外壳 G1~G4 接 GND；脚 17 G_DDC 接 GND；脚 14 Utility **NC**（原理图打叉）。
- **无 AC 耦合电容**，TMDS 直出 + 2.2R 串阻。

### 12.2 连接器引脚全表（P1 TYPE A）

| 脚 | 网络 | 来源 / 接法 |
|---|---|---|
| 1 | `HDMI_TX2P_PORT` | 来自 SoC D2P（经 R74） |
| 2 | G_D2 | GND |
| 3 | `HDMI_TX2N_PORT` | SoC D2N（R75） |
| 4 | `HDMI_TX1P_PORT` | SoC D1P（R76） |
| 5 | G_D1 | GND |
| 6 | `HDMI_TX1N_PORT` | SoC D1N（R77） |
| 7 | `HDMI_TX0P_PORT` | SoC D0P（R78） |
| 8 | G_D0 | GND |
| 9 | `HDMI_TX0N_PORT` | SoC D0N（R79） |
| 10 | `HDMI_TXCLKP_PORT` | SoC CLKP（R80） |
| 11 | G_CLK | GND |
| 12 | `HDMI_TXCLKN_PORT` | SoC CLKN（R81） |
| 13 | `HDMI_TX_CEC_PORT` | 经 MOS2 电平转换接 `HDMITX_CEC_M1` |
| 14 | Utility | NC |
| 15 | `HDMI_TXDDC_SCL_PORT` | 经 MOS3 电平转换接 `HDMITX_SCL` |
| 16 | `HDMI_TXDDC_SDA_PORT` | 经 MOS4 电平转换接 `HDMITX_SDA` |
| 17 | G_DDC | GND |
| 18 | +5V（网络名 +5V） | `VCC5V0_SYS` → **D6 1N5819WS** → 脚 18；C298 10uF + C299 100nF 到 GND |
| 19 | HPD | 经 **R202 1K** 串阻 → `HDMI_TX_HPDIN`；R203 100K 下拉到 GND；C150 100nF 到 GND |
| G1~G4 | 外壳地 | GND |

ESD：TMDS 四对线由 **U18 / U19（AZ1143-04F）** 保护；HPD / DDC / +5V 等有 **VD1~VD4（ESD5341N-2/TR）**（VD1 在 HPD 上）。

### 12.3 控制 / 电源引脚

| 功能 | SoC 引脚 / 球号 | 网络与电路 |
|---|---|---|
| HPD 输入 | **AB18**（专用 HPDIN，非 GPIO） | `HDMI_TX_HPDIN`：连接器 19 → R202 1K → 节点，节点 R203 100K↓、C150 100nF↓ 到 GND（注意：**不能用 `hpd-gpios` 替代**，是专用引脚） |
| REXT | **AA18** | `HDMI_TX_REXT` → **R82 1.62K 1%** 到 GND（内部 PHY 基准，不可改） |
| DDC SCL | **GPIO4_C7**（func1 `HDMITX_SCL`） | `HDMITX_SCL`：R200 10K 上拉到 VCC3V3_SYS；经 MOS3（2SK3018）电平转换到 `HDMI_TXDDC_SCL_PORT`，连接器侧 R201 1.8K 经 D3（1N5819WS）上拉到 VCC5V0_SYS |
| DDC SDA | **GPIO4_D0**（func1 `HDMITX_SDA`） | `HDMITX_SDA`：R204 10K 上拉到 VCC3V3_SYS；经 MOS4（2SK3018）电平转换到 `HDMI_TXDDC_SDA_PORT`，连接器侧 R205 1.8K 经 D3 上拉到 VCC5V0_SYS |
| CEC | **GPIO0_C7**（func1 `HDMITX_CEC_M1`，球 A7） | `HDMITX_CEC_M1`：R199 27K 上拉到 VCC3V3_SYS；经 MOS2（2SK3018）电平转换到 `HDMI_TX_CEC_PORT` |
| AVDD 0.9V | **V17、V18** | `HDMI_TX_AVDD_0V9` 由 `VDDA0V9_IMAGE` 经 **FB7 120R-100M** 供电；去耦 C151 100nF、C152 100nF、C153 4.7uF |
| AVDD 1.8V | **W18** | `HDMI_TX_AVDD_1V8` 由 `VCCA1V8_IMAGE` 经 **FB8 120R-100M** 供电；去耦 C154 4.7uF |

### 12.4 与主线 DTS 的对应关系 / 需要注意的点

1. **供电已满足**：`VDDA0V9_IMAGE` 与 `VCCA1V8_IMAGE` 就是 DSI 阶段已加 `regulator-always-on; regulator-boot-on;` 的 RK809 LDO1/LDO9；主线 `dw_hdmi-rockchip.c` probe 里用 `devm_regulator_get_enable("avdd-0v9"/"avdd-1v8")` 请求这两路，当前 DTS `&hdmi` 已写：
   ```dts
   &hdmi {
       avdd-0v9-supply = <&vdda0v9_image>;
       avdd-1v8-supply = <&vcca1v8_image>;
       status = "okay";
   };
   ```
2. **CEC pinctrl 要改 M1（已改）**：主线 `rk356x-base.dtsi` 里 `hdmi` 节点默认 `pinctrl-0 = <&hdmitx_scl &hdmitx_sda &hdmitxm0_cec>`，其中 M0 是 **GPIO4_D1**；实板接的是 **HDMITX_CEC_M1 = GPIO0_C7**，需在板级 `&hdmi` 覆盖：
   ```dts
   pinctrl-0 = <&hdmitx_scl &hdmitx_sda &hdmitxm1_cec>;
   ```
   `hdmitx_scl`（GPIO4_C7）/`hdmitx_sda`（GPIO4_D0）与实板一致。
   ⚠ **与 `vcc3v3_lcd0_n` 的引脚冲突**：`vcc3v3_lcd0_n` 原先照抄 evb1，用 `GPIO0_PC7` 作 enable-gpio，而本板 GPIO0_PC7 物理上就是 `HDMI_TX_CEC_M1`（球 AH25），并不是 LCD 3.3V 使能（见 §7.2/§7.5：本板 LCD 3.3V 固定供电、无开关脚）。不处理的话两个设备会抢同一个 pin 的 pinctrl。已按 5.10 参考（其 `vcc3v3_lcd0_n` 只有 `regulator-boot-on`，无 gpio/pinctrl）删掉 `vcc3v3_lcd0_n` 的 `gpio/enable-active-high/pinctrl-*` 与 `vcc3v3_lcd0_n_en` 分组，保留 `regulator-boot-on; regulator-always-on;`（触摸/屏仍以它为 3.3V supply），把 GPIO0_PC7 干净地让给 CEC M1。
3. **无需外部 PHY**：`rk356x-base.dtsi` 的 `hdmi@fe0a0000` 无 `phys/phy-names`，驱动里 `devm_phy_optional_get(dev,"hdmi")` 为可选，rk3568 用内部 PHY（`rk3568_chip_data`，`rockchip,grf` 写 `RK3568_GRF_VO_CON1` 的 SDAIN/SCLIN 位）。**只需 `CONFIG_ROCKCHIP_DW_HDMI=y`**；`CONFIG_PHY_ROCKCHIP_INNO_HDMI` 当前未开也不需要（它只给旧 SoC 的独立 inno HDMI PHY 用，除非另建 phy 节点）。
4. **显示器端口连接**：`&hdmi` → `hdmi_in`（端口 0）→ `vp0_out_hdmi`；`&hdmi_out`（端口 1）→ `hdmi-con` 的 `hdmi_con_in`。现有 DSI 走 **vp1**（`vp1_out_dsi0` ↔ `dsi0_in_vp1`），**HDMI 走 vp0，不冲突**。
5. **音频**：`&hdmi_sound { status = "okay"; }`、`&i2s0_8ch { status = "okay"; }` 在 DTS 里都已开（与 5.10 参考一致），但当前内核 `.config` 没有开 `CONFIG_SOUND/SND_SOC_*`，声卡不会注册；HDMI 显示不依赖音频，后续要出声再补（需 `CONFIG_SND_SOC_ROCKCHIP_I2S_TDM` + `CONFIG_DRM_DW_HDMI_I2S_AUDIO`/`SND_SOC_HDMI_CODEC` 等）。
6. **配置**（已改，见 §12.5）：各 defconfig 与 `.config` 打开 `CONFIG_ROCKCHIP_DW_HDMI=y`；烧录后看 `dmesg | grep -i hdmi`、`/sys/class/drm/card0-HDMI-A-1/status`。

### 12.5 已实施改动（2026-12-27 20:10，参考工程 5.10 对照后）

> 参考工程：`kernel-5.10/arch/arm64/boot/dts/rockchip/ztl-YM568-linux.dts` → `rk3568-evb8-lp4-v10.dtsi` → `rk3568-evb1-ddr4-v10.dtsi` → `rk3568-evb.dtsi`；HDMI 全局节点在 `rk3568.dtsi`。

**DTS（`rk3568-evb1-v10.dts`，三路线共用；改前备份 `rk3568-evb1-v10.dts.bak-ztl-hdmi`）**

| 项 | 参考 5.10 写法 | 7.3.8 本次做法 |
|---|---|---|
| `&hdmi` 使能/供电 | `status="okay"`（供电由 evb1 原节点，5.10 在 `rk3568-evb1-ddr4-v10.dtsi`） | 原已写 `avdd-0v9-supply=<&vdda0v9_image>`、`avdd-1v8-supply=<&vcca1v8_image>`、`status="okay"`，保留 |
| CEC pinctrl | 只吃 `rk3568.dtsi` 默认 `scl+sda+m0`（参考板 `vcc3v3_lcd0_n` 无 GPIO，GPIO0_C7 没人用，所以没暴露问题） | 板级覆盖 `pinctrl-0 = <&hdmitx_scl &hdmitx_sda &hdmitxm1_cec>`（按原理图 M1） |
| `vcc3v3_lcd0_n` | `regulator-fixed` + `regulator-boot-on`，**无** gpio/pinctrl | 删除 `gpio`/`enable-active-high`/`pinctrl-*` 和 `vcc3v3_lcd0_n_en` 分组；保留 always-on/boot-on，避免和 CEC M1 抢 GPIO0_C7 |
| `&hdmi_in`/`&hdmi_out`/`&vp0` 端点 | 5.10 BSP 用 `hdmi_in_vp0`/`hdmi_in_vp1` 子节点 status + `route_hdmi { connect=<&vp0_out_hdmi> }` | 主线无 route 节点，原已写 `&hdmi_in`/`&hdmi_out`/`&vp0` 的 `vp0_out_hdmi` endpoint（HDMI→vp0、DSI→vp1 不冲突），保持 |
| `&hdmi_sound` / `&i2s0_8ch` | 都 `status="okay"`；`hdmi_sound` 用 `i2s0_8ch` + `<&hdmi>`，name `rockchip,hdmi`，mclk-fs 128 | DTS 原已都 `okay`（name/mclk-fs 差异仅影响音频，暂不动）；内核未开 SOUND，暂不注册声卡 |
| `rockchip,phy-table` | 5.10 `&hdmi` 带 5 档 PHY 表（92812500/165000000/185625000/297000000/594000000 + 终结项） | **未抄**：7.3.8 主线 `dw_hdmi-rockchip.c` 不解析该属性（grep `phy_table`/`phy-table` 无命中），属 BSP 私有调优；先用主线默认 PHY 配置点亮 |
| `route_hdmi` | BSP 显示路由节点 `status=okay` | 主线没有该节点，不用写 |

**配置（同步 A/B/C 三个方案）**

- `arch/arm64/configs/rk3568_minimal_defconfig`：加 `CONFIG_ROCKCHIP_DW_HDMI=y`（位于 `CONFIG_ROCKCHIP_DW_MIPI_DSI=y` 之后；`DRM_DW_HDMI` 及其 select 由 Kconfig 自动带出，无需手写）。
- `.config`：`# CONFIG_ROCKCHIP_DW_HDMI is not set` → `CONFIG_ROCKCHIP_DW_HDMI=y`（编译时 syncconfig 会自动补 `CONFIG_DRM_DW_HDMI=y` 等）。
- `arch/arm64/configs/屏幕配置方案/A/rk3568_minimal_defconfig`：与当前 defconfig 一致。
- `.../屏幕配置方案/B|C/rk3568_minimal_defconfig`：加 `CONFIG_ROCKCHIP_DW_HDMI=y`，并补齐之前漏同步的 `CONFIG_FRAMEBUFFER_CONSOLE=y`/`CONFIG_LOGO=y`/`CONFIG_LOGO_LINUX_CLUT224=y`；B/C 与当前唯一差异仍是 `# CONFIG_DRM_PANEL_ZTL_ILI9881C is not set`（B/C 路线自有 panel 驱动）。

**编译/验证**

```bash
./build.sh k738            # 日志应出现 dw_hdmi-rockchip.o；dtb 重新生成
./build.sh linux-updateimg # 重打包 boot/resource，整包烧录
# 板端
dmesg | grep -i hdmi
ls /sys/class/drm/                       # 应有 card0-HDMI-A-1
cat /sys/class/drm/card0-HDMI-A-1/status # 接显示器应 connected
cat /sys/class/drm/card0-HDMI-A-1/modes
```

- 注意 1：接上 HDMI 显示器后，DRM fbdev 的**主 fb 可能切到 HDMI**（分辨率变 1080p 等），DSI 屏的 fbcon 开机 logo/控制台可能搬到 HDMI 上或不再匹配 800×1280 的 PPM，属预期现象；先确认 `card0-HDMI-A-1` 状态与画面，再决定日志/logo 归属。
- 注意 2：如果 `avdd-0v9/1v8` 请求失败或 probe 报 regulator 错误，检查 `vdda0v9_image`/`vcca1v8_image` 是否仍为 `regulator-always-on`（RK809 LDO1/LDO9）。

### 12.6 首次烧板结果与 CMA 问题（2026-12-27 20:36）

**已通过的**：
- `dmesg`：`dwhdmi-rockchip fe0a0000.hdmi: Detected HDMI TX controller v2.11a with HDCP (DWC HDMI 2.0 TX PHY)`、`registered DesignWare HDMI I2C bus driver`、`rockchip-drm display-subsystem: bound fe0a0000.hdmi`。顶部 `Fixed dependency cycle(s)` 是 DRM 组件图去环的正常日志。
- `/sys/class/drm/card0-HDMI-A-1/status` = `connected`，`modes`：1920x1080/1080i、1280x1024、1280x960、1280x720、1024x768 → HPD（AB18）、DDC（GPIO4_C7/D0）、EDID 全通。

**新问题：双屏 fbdev 分配失败，两个连接器都 `disabled`，没有 `/sys/class/graphics/fb0`**：
```
[drm:rockchip_gem_create_object] *ERROR* failed to allocate 9830400 byte dma buffer
rockchip-drm display-subsystem: [drm] *ERROR* fbdev: Failed to setup emulation (ret=-12)
/sys/class/drm/card0-DSI-1:    connected disabled On
/sys/class/drm/card0-HDMI-A-1: connected disabled On
```
- 9830400 = **1920 × 1280 × 4**：DRM fbdev 单主 fb 取两个 connector 优先模式的最大宽/高（HDMI 宽 1920、DSI 高 1280），比单 DSI 时的 800×1280×4=4,096,000 大了一倍多，超过单次高阶梯连续页分配上限。
- **根因**：7.3.8 `.config` 里 `# CONFIG_CMA is not set`（参考 5.10 有 `CONFIG_CMA=y` + `CONFIG_DMA_CMA=y` + `CONFIG_CMA_SIZE_MBYTES=16`）。没有 CMA 时 `rockchip_drm_gem.c` 的 `dma_alloc_attrs()` 走页分配器，拿不到 9.83MB 物理连续块 → `-ENOMEM`；fbdev 初始化失败 → 无 fb0、VOP 没被 fbdev client 点亮 → 两屏都 disabled（连带 DSI 也没画面）。
- **修复**：`.config` 与 `rk3568_minimal_defconfig`（含 `屏幕配置方案/A|B|C` 同步）打开：
  ```
  CONFIG_CMA=y
  CONFIG_DMA_CMA=y
  CONFIG_CMA_SIZE_MBYTES=64
  ```
  取 64MB（比 5.10 参考的 16MB 大，给 1080p+1280 双屏 fbdev 9.83MB 及后续应用留余量；内存紧张可降到 32/16，但至少 >16MB 才稳）。`.config` 里同时补了 `CONFIG_CMA_AREAS=8`、`CONFIG_CMA_SIZE_SEL_MBYTES=y`、`CONFIG_CMA_ALIGNMENT=8`（编译 syncconfig 会自动补全/纠偏）。
- **验证**：重编 Image + 重打包 boot/烧板后看：`dmesg | grep -iE 'cma|fbdev|dma buffer'`（应出现 `cma: Reserved 64 MiB at ...`，无 failed to allocate）、`cat /proc/fb`（`0 rockchipdrmfb`）、`/sys/class/graphics/fb0` 存在、两个 connector 的 `enabled` 变 `enabled`，再看 HDMI 显示器画面和 DSI 屏状态。

### 12.7 双屏后 DSI 只显示 1120 行（2026-12-27 21:00~21:50，定位中）

**现象**：HDMI 接入 + `echo 0 > /sys/class/graphics/fb0/blank` 后：
- HDMI（vp0，1920×1080）整屏正常（`head -c 9830400 /dev/zero | tr '\0' '\377' > /dev/fb0` 后全白）；
- DSI（vp1，800×1280）只画 fb 的第 0~1119 行，第 1120~1279 行恒黑（色带测试：白 0-959 / 红 960-1039 / 绿 1040-1119 可见，蓝 1120+ 不可见；464 行 7/8 的高度，字节偏移 1120×7680 = 8,601,600 = 2100 页）。

**已排除**：
- 与 vp0 同时工作无关：`echo off > /sys/class/drm/card0-HDMI-A-1/status` 断开 HDMI 后（fb 仍 1920×1280）DSI 仍截断；
- 单 DSI（拔 HDMI 开机，fb 800×1280，stride 3200）整屏全白 → 只在 fb 变宽/stride=7680 时出现；
- 影子缓冲内容正确：`dd if=/dev/fb0 bs=7680 skip=1000..1279` 读回全 `ff`；md 读走 shadow（fb_sys_read），不能代表 GEM。

**代码核对（均正常，未发现 bug）**：
- `drm_fbdev_dma.c` 走 async shadow 分支（`fb->funcs->dirty` 非空）：`/dev/fb0` 读写在 `vzalloc` 的 shadow；写入经 defio 包装 `drm_fb_helper_damage_range(offset,len)` → `drm_fb_helper_memory_range_to_clip` → damage work → `drm_fbdev_dma_damage_blit_real` 按 clip 逐行 memcpy 进 GEM（pitch=7680 正确）；
- `vop2_plane_atomic_update`：`YRGB_VIR = DIV_ROUND_UP(pitch,4) = 1920`（16bit 字段，不溢出）、`ACT_INFO = (1280-1)<<16 | (800-1)`、`DSP_INFO/DSP_ST` 正确；`drm.debug=0x1e` 日志也显示 `vp1 update Smart1-win0[800x1280->800x1280@0x0] addr[0x7b900000]`；
- `dw-mipi-dsi.c` 的 `VACTIVE=mode->vdisplay=1280`、`VID_PKT_SIZE=800`，与 fb 宽无关；`rk3568 vp1 max_output=2048×1536`、`CONFIG_ROCKCHIP_IOMMU is not set`（所以 plane 地址 0x7b900000 就是物理地址）。

**待区分**：A) shadow→GEM 的拷贝没把 1120 行之后写进去（GEM 里是旧/零值）；B) GEM 是对的但 vp1/DSI 只扫到 1120 行。

**临时诊断（本次编译）**：
1. `.config` + `rk3568_minimal_defconfig` + `屏幕配置方案/A|B|C` 打开 `CONFIG_DEBUG_FS=y`（可获得 `/sys/kernel/debug/dri/0/vop2/summary|regs|active_regs`）；
2. `drivers/gpu/drm/drm_fbdev_dma.c` 的 `drm_fbdev_dma_damage_blit()` 里插入临时 `pr_info("ZTLBLIT clip=... GEM[1119]/[1120]/[1279] SHD[1120]/[1279]")`（仅前 12 次、且 fb≥1920×1280 时打印）；原文件备份 `drm_fbdev_dma.c.bak-ztl-dbg`。

**抓法**：
```sh
mount -t debugfs none /sys/kernel/debug
echo 0 > /sys/class/graphics/fb0/blank
head -c 9830400 /dev/zero | tr '\0' '\377' > /dev/fb0
dmesg | grep ZTLBLIT                      # GEM 尾行是 ff 还是 0
cat /sys/kernel/debug/dri/0/vop2/summary
cat /sys/kernel/debug/dri/0/vop2/regs | sed -n '/^Smart1:/,/^$/p'
cat /sys/kernel/debug/dri/0/vop2/regs | sed -n '/^VP1:/,/^$/p'
```



### 12.8 根因定位与修复：多屏时 fbdev 的 var 取各屏最小值导致 shadow→GEM 回写被裁剪（2026-12-27 22:00）

**寄存器证据（/sys/kernel/debug/dri/0/vop2/summary 与 ctive_regs，均正常）**：
- Video Port1：Display mode 800x1280p60，V: 1280 1287 1289 1298；REG VP1_DSP_VACT_ST_END=0x000b050b（vact 11..1290 = 1280 行）、VP1_DSP_VTOTAL_VS_END=0x05120002（vtot 1298）、VP1_DSP_HACT_ST_END=0x00300350、VP1_DSP_HTOTAL_HS_END=0x035c0018。
- Smart1-win0：YRGB_MST=0x7b900000、YRGB_VIR=0x780(=7680/4)、ACT_INFO=DSP_INFO=0x04ff031f（800x1280）、CTRL=1、DSP_ST=0。
- Smart0-win0 同址  x7b900000、VIR 0x780、 x0437077f(1920x1080)。
- 结论：vop2 平面/时序、DSI 时序全部正确，问题不在扫描侧，而是 **GEM 里 1080 行之后本来就没被写入**。

**真正原因（drivers/gpu/drm/drm_fb_helper.c）**：
1. __drm_fb_helper_find_sizes() 对每个 modeset 取 b_width = min(hdisplay+x)、b_height = min(vdisplay+y)。双屏 1920x1080（HDMI）+ 800x1280（DSI）时：surface_width/height = max = 1920x1280（决定真正分配的 fb/GEM），但 b_width/fb_height = min = 800x1080。
2. drm_fb_helper_fill_var() 把 info->var.xres = fb_width = 800、info->var.yres = fb_height = 1080（irtual_size 仍是 1920,1280，因为那是 xres_virtual/yres_virtual）。
3. shadow fbdev 的回写路径 drm_fb_helper_memory_range_to_clip() 用 info->var.xres/var.yres 裁 damage 矩形：
   - 全屏写（9830400 字节）→ clip 被裁成 (0,0)-(800,1080)，只把左上 800×1080 拷进 GEM；
   - 只写 1120~1199 行 → y1 被夹到 1080、y2=1080，clip 高度 0，drm_fbdev_dma_helper_fb_dirty 直接返回，**根本不 blit**；
   - 这同时解释了：DSI 白到 1080/1119 后全黑、单行写 1120+ 无反应、echo off HDMI 后仍截断（fb 仍是 1920 宽，var 仍 1080 高）；拔 HDMI 开机只有 DSI → var=800x1280 不裁剪 → 整屏全白。
   - 另外 b_do_show_logo() 的 image->height(1280) > var.yres(1080) 会把 800×1280 的 PPM logo 丢弃（接 HDMI 后 DSI 上应看不到开机 logo）。

**修复**：__drm_fb_helper_find_sizes() 中 b_width/fb_height 由 min_t 改为 max_t（与 surface 尺寸一致，var 覆盖整个 fb）；单屏/克隆/平铺屏行为不变，多屏不同分辨率时 var 不再小于实际扫描区域。改后：
- ar.xres/yres = 1920x1280，damage 裁剪不再截断，DSI 底部 1080..1279 可正常写入显示；
- 开机 logo（800×1280）不再超 ar.yres，可恢复显示；logo 在 HDMI 上只显示上半 1080 行、DSI 上完整（按 fb 左上角 800×1280 区域）；
- 遗留：drm_fbdev_dma.c 的临时 ZTLBLIT 打印、DEBUG_FS 可在收尾时清理（备份 drm_fbdev_dma.c.bak-ztl-dbg、k3568-evb1-v10.dts.bak-ztl-hdmi）。
### 12.9 回归：改 max_t 后单屏也无显示 —— 哨兵值 (u32)-1 与 max_t 冲突（2026-12-27 22:20）

**现象**：把 `__drm_fb_helper_find_sizes()` 的 `min_t` 改成 `max_t` 后，DSI 直接黑屏，**即使不插 HDMI** 也没有显示；`dmesg` 会出现 `Cannot find any crtc or sizes`，`/proc/fb` 为空。

**原因**：该函数原先用哨兵初始化：

```c
sizes->fb_width = (u32)-1;
sizes->fb_height = (u32)-1;
...
if (crtc_count == 0 || sizes->fb_width == -1 || sizes->fb_height == -1)
        return -EAGAIN;
```

- 用 `min_t` 时 `min(hdisplay, 0xFFFFFFFF) = hdisplay`，哨兵会被正常覆盖；
- 改成 `max_t` 后 `max(hdisplay, 0xFFFFFFFF) = 0xFFFFFFFF`，哨兵永远覆盖不掉 → 函数返回 `-EAGAIN` → `drm_fbdev_*_driver_fbdev_probe` 失败 → **fbdev 根本没注册**（所以单屏也黑，与分辨率/裁剪无关）。

**修正**：

```c
memset(sizes, 0, sizeof(*sizes));   /* fb_width/fb_height 改为 0 起算，与 surface_* 一致 */
...
if (crtc_count == 0 || !sizes->fb_width || !sizes->fb_height)
        return -EAGAIN;
```

改后：单屏 DSI 时 `fb_width/fb_height = 800x1280`（与改前完全一致）；双屏时 `1920x1280`，即 §12.8 的目标状态。

**验证要点**：
- 不插 HDMI：`/proc/fb` 有 `0 rockchipdrmfb`，`virtual_size = 800,1280`，整屏白、logo 正常；
- 插 HDMI：`virtual_size = 1920,1280`，`var.xres/yres = 1920x1280`（`fbset` 可见），DSI 整屏白且能显示到 1279 行，HDMI 整屏白。
### 12.10 收尾：HDMI 双屏最终验证通过的完整排查链（2026-12-27 22:25）

**最终状态（实板已验证）**：插不插 HDMI 开机都正常；双屏时 HDMI（vp0，1920×1080）与 DSI（vp1，800×1280）同显，`head -c 9830400 /dev/zero | tr '\0' '\377' > /dev/fb0` 后两块屏**整屏纯白**（DSI 能扫到第 1279 行）。

#### 问题与结论一览（按发生顺序）

| # | 现象 | 关键证据 | 结论 / 修复 |
|---|---|---|---|
| 1 | HDMI 驱动不 probe | `dmesg` 无 `fe0a0000.hdmi` | 配置没开 `CONFIG_ROCKCHIP_DW_HDMI=y`（DTS 的 `&hdmi` 本就 okay） |
| 2 | 驱动 probe 后接显示器 `connected` 有 `modes`，但两屏全黑、`/proc/fb` 空 | `failed to allocate 9830400 byte dma buffer`、`fbdev: Failed to setup emulation (ret=-12)`，`9830400 = 1920×1280×4` | 双屏合并 fb 要 9.4MB 连续 DMA，没开 CMA。开 `CONFIG_CMA=y`+`CONFIG_DMA_CMA=y`+`CONFIG_CMA_SIZE_MBYTES=64` |
| 3 | CMA 后连接器 `enabled/On`，但两屏仍黑 | `cat /sys/class/graphics/fb0/blank` = **4**（`FB_BLANK_POWERDOWN`） | `drm_fb_helper_blank(POWERDOWN)` 会一次关掉所有 CRTC；`echo 0 > /sys/class/graphics/fb0/blank` 解除（收尾时做成开机自动） |
| 4 | 解除 blank 后 HDMI 正常，DSI 只有上面一部分亮、下方黑 | 色带测试：白/红/绿可见，蓝(1120+)/黄不可见；断开 HDMI（`echo off > card0-HDMI-A-1/status`）仍截断；不插 HDMI 开机（fb 800×1280）整屏白 | 与 vp0 无关，只与 fb 被 HDMI 撑成 1920×1280（stride 7680）有关 |
| 5 | 怀疑扫描侧 / 显存没写进去 | debugfs `vop2/summary` + `active_regs`：VP1 `Display mode 800x1280p60`、`VACT_ST_END=0x000b050b`（11..1290=1280 行）、Smart1 `YRGB_MST=0x7b900000`、`YRGB_VIR=0x780`、`ACT_INFO=DSP_INFO=0x04ff031f` | **vp1/DSI 扫描与 stride 全对**，问题在 fbdev 写入侧 |
| 6 | 真正根因 | 读 `drm_fb_helper.c`：`__drm_fb_helper_find_sizes()` 中 `surface_width/height = max(...)`（分配 1920×1280），但 `fb_width/fb_height = min(...)` = **800×1080** → `fill_var()` 把 `var.xres/yres=800×1080`（`virtual_size` 仍 1920,1280）；`memory_range_to_clip()` 用 `var.xres/yres` 裁 damage 矩形 | shadow→GEM 只回写左上 800×1080；写 1080 行以下 clip 高度为 0 直接不 blit；`fb_do_show_logo()` 也因 `1280>var.yres` 丢 logo |
| 7 | 改 `min_t→max_t` 后**单屏也黑** | `dmesg`：`Cannot find any crtc or sizes`；`/proc/fb` 为空 | 原代码 `sizes->fb_width/height = (u32)-1` 作哨兵，`max_t(u32, x, 0xFFFFFFFF)` 恒为 0xFFFFFFFF，`== -1` 判空永远成立 → 返回 `-EAGAIN`，fbdev 根本没注册。改为 0 起算 + `!sizes->fb_width || !sizes->fb_height` 判空 |
| 8 | 最终 | 单屏 800×1280、双屏 1920×1280；两屏填白均整屏纯白 | ✅ 通过 |

#### 最终代码改动（`drivers/gpu/drm/drm_fb_helper.c`）

```c
/* __drm_fb_helper_find_sizes() */
memset(sizes, 0, sizeof(*sizes));   /* 原来还有 fb_width/fb_height = (u32)-1 两行哨兵，必须删掉 */
...
if (lasth)
        sizes->fb_width  = max_t(u32, desired_mode->hdisplay + x, sizes->fb_width);
if (lastv)
        sizes->fb_height = max_t(u32, desired_mode->vdisplay + y, sizes->fb_height);
...
if (crtc_count == 0 || !sizes->fb_width || !sizes->fb_height)
        return -EAGAIN;
```

要点：`fb_width/fb_height` 是 fbdev `var.xres/var.yres` 的来源（`drm_fb_helper_fill_var()`），被 `drm_fb_helper_memory_range_to_clip()`/`fb_do_show_logo()` 当作可见范围使用；多屏不同分辨率时它必须是整个 fb 的包围盒（与 `surface_width/height` 一致），不能取各屏交集。

#### 复现/验证命令

```sh
# 0) 双屏且 fbdev 未 unblank 时先解除
echo 0 > /sys/class/graphics/fb0/blank
cat /sys/class/graphics/fb0/virtual_size      # 双屏 1920,1280；单屏 800,1280

# 1) 整屏填白（必须 head -c 精确字节数；dd 走管道会因短读少写）
head -c 9830400 /dev/zero | tr '\0' '\377' > /dev/fb0

# 2) 诊断（DEBUG_FS=y 时可用）
mount -t debugfs none /sys/kernel/debug
cat /sys/kernel/debug/dri/0/vop2/summary
cat /sys/kernel/debug/dri/0/vop2/active_regs
```

#### 经验（对后续网络/PCIe 也适用）
- fbdev 的 `/dev/fb0` 在 DRM 下是 **shadow 缓冲**，`dd` 读回只能证明 shadow 对，不能证明显存对；要看 GEM 得靠内核打印或 debugfs。
- 多屏合并 fb 时，`surface`（分配）用 max，`var`（可见范围）历史上用 min——**这是主线已知设计，但对"每块屏显示 fb 不同角落"不成立**，本项目已改为 max。升级内核时要留意此补丁是否被冲掉。
- 正因 `var` 现在等于整个合并 fb，**fbcon/logo 以 fb 左上角为原点**：DSI 显示 fb 的 (0,0)-(800,1280)，HDMI 显示 (0,0)-(1920,1080)。

#### 遗留（不做也不影响当前功能）
- 删除 `drivers/gpu/drm/drm_fbdev_dma.c` 的 `ZTLBLIT` 临时打印（备份 `drm_fbdev_dma.c.bak-ztl-dbg`）、按需关 `CONFIG_DEBUG_FS`；
- 开机自动 `echo 0 > /sys/class/graphics/fb0/blank`（或查明 HDMI 热插拔后 fbdev 再掉电的时序）；
- logo/控制台归属与 HDMI 音频（`i2s0_8ch` + `hdmi_sound`）后补。

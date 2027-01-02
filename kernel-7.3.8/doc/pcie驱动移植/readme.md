# kernel-7.3.8 PCIe 驱动移植记录

> **最终状态（2027-01-02 19:50，实板验证）**：两路 PCIe 均已调通 ——
> - `pcie3x2@fe280000`（J12 M.2 M-key）：NVMe `10ec:5765`，`PCIe Gen.3 x2 link up`（Gen3 x2 15.752 Gb/s）。
> - `pcie2x1@fe260000`（J19 M.2 E-key）：RTL8852BE WiFi `10ec:b852`，`PCIe Gen.1 x1 link up`（rtw89_8852be 工作，iw scan 正常）。
> - **pcie2x1 能工作的关键是 PERST# 当 GPIO reset 用**：`reset-gpios = <&gpio1 RK_PB2 GPIO_ACTIVE_HIGH>` + pinctrl `pcie20_wifi_perst_gpio`（`RK_FUNC_GPIO`），CLKREQ#/PEWAKE# 走 func4（`pcie20_wifi_clkreq_wake`），`combphy2` okay、`sata2` disabled、`vcc3v3_wifi` 用 GPIO3_A2 常开 + 200ms 启动延时。
> - 此前「`pcie20m2_pins` 全 func4 + 无 reset-gpios」会导致 pcie2x1 任何 DBI 访问都 RCU stall；改用上述 vendor 配置后消失。PCIe/combphy 驱动均为干净主线代码，无任何调试补丁。
> - 详细记录见 `doc/wifi蓝牙驱动移植/readme.md` 顶部「最终方案：RTL8852BE」章节。
>
> 以下 §0~§6 为 2027-01-01 的移植过程记录（引脚/原理图核对仍有效，「未编译/未上板」等状态描述已过时）。


> 目标：让**主线 Linux 7.3.8** 在 RK3568（实板 ztl-YM568，当前用 `rk3568-evb1-v10` 占位 DTS）上支持板载两路 PCIe：
> - **PCIe 3.0 x2（M.2 M-key，J12）** → `pcie3x2@fe280000` + `pcie30phy`
> - **PCIe 2.0 x1（M.2 E-key，J19，WiFi 模块）** → `pcie2x1@fe260000` + `combphy2`
>
> 状态（2027-01-01 13:30）：**已按 §3/§4/§5 落地 `rk3568_minimal_defconfig` 与板级 `rk3568-evb1-v10.dts`（含 4 处引脚冲突清理）；PCIe 节点/regulator/pinctrl 已按参考内核 `kernel-zhengdianyuanzi` 对齐（§4/§6）；尚未编译、未上板。**
> 引脚明细表：`~/ztl/原理图/引脚表/pcie的配置引脚.xlsx`（6 个 sheet：PCIe控制器总览 / 控制与GPIO引脚 / 高速差分与时钟 / 电源与使能 / DTS与驱动配置 / 来源与注意）。

---

## 0. 当前状态

| 项 | 当前值 | 本轮是否改动 |
|---|---|---|
| 内核树 | `kernel-7.3.8/`（主线 vanilla 7.3.8） | — |
| defconfig | `arch/arm64/configs/rk3568_minimal_defconfig`（由 61 行改为 67 行，末尾追加 5 个 PCIe 配置） | **已改**（见 §3） |
| `.config` | 仍是旧的 `# CONFIG_PCI is not set` 等；**编译前必须重新生成**（`./build.sh kernel-config-7.3` 或删掉 `.config` 再配） | 未改（生成物） |
| 板级 DTS | `rk3568-evb1-v10.dts`：**已与参考内核 `kernel-zhengdianyuanzi` 对齐**——`&combphy0/1/2` okay + `&pcie30phy { status=okay }` + `&pcie3x2 { reset-gpios=GPIO2_PD6; vpcie3v3-supply=vcc3v3_pcie(GPIO0_D4) }`，`&pcie2x1` disabled；已删 `vcc3v3_pi6c`/`vcc3v3_wifi` 与全部 pcie pinctrl 组（见 §4/§5） | **已改**（见 §4/§5） |
| 驱动源码 | `pcie-dw-rockchip.c`、`phy-rockchip-snps-pcie3.c`、`phy-rockchip-naneng-combphy.c` 均已在内核树内且支持 RK3568 | **未改**，只需开 Kconfig |
| 编译 / 上板 | 未编译、未烧录、未实测 | 未做 |
| 引脚表 | `~/ztl/原理图/引脚表/pcie的配置引脚.xlsx`（6 sheet） | **已生成** |

---

## 1. 硬件核对结论（原理图 `ATOMPI-CA1_V1.1.1.pdf`）

对照页：第 1 页 DCIN（U5）、第 8 页 OSC_PLL_PMUIO（GPIO0 复用表 + U4 电平转换）、第 11 页 USB_PCIE_SATA PHY（SoC 球号）、第 14 页 VO_Interface_2（GPIO3）、第 18 页 `ATK_RK3568_PCIE`（J12 + PI6C557）、第 19 页 `ATK_RK3568_PCIE_WIFI`（J19 + WiFi 侧带）。

### 1.1 两路控制器 / 连接器总览

| 项 | J12（M.2 M-key，PCIe3.0 x2） | J19（M.2 E-key，PCIe2.0 x1，WiFi） |
|---|---|---|
| 控制器（dtsi） | `pcie3x2: pcie@fe280000`（`rk3568.dtsi:206-256`） | `pcie2x1: pcie@fe260000`（`rk356x-base.dtsi:1008-1050`） |
| PHY（dtsi） | `pcie30phy: phy@fe8c0000`（`rk3568.dtsi:138-150`） | `combphy2: phy@fe840000`（`rk356x-base.dtsi:1821-1837`） |
| compatible | `rockchip,rk3568-pcie` / `rockchip,rk3568-pcie3-phy` | `rockchip,rk3568-pcie` / `rockchip,rk3568-naneng-combphy`（`PHY_TYPE_PCIE`） |
| lane / 速率 | `num-lanes=<2>`，`max-link-speed=<3>`（Gen3 x2，聚合） | `num-lanes=<1>`，`max-link-speed=<2>` |
| 中断（GIC_SPI） | 165 sys / 164 pmc / 163 msg / 162 legacy / 161 err | 75 / 74 / 73 / 72 / 71 |
| domain / bus-range | `linux,pci-domain=<2>`，`0x20-0x2f` | `linux,pci-domain=<0>`，`0x0-0xf` |
| 侧带控制脚 | CLKREQ#=GPIO0_A6、PERST#=GPIO0_C6、PEWAKE#=GPIO0_C5（**M0** 组） | CLKREQ0#=GPIO1_B0、PERST0#=GPIO1_B2、PEWAKE0#=GPIO1_B1（**M2** 组） |
| pinctrl 组（dtsi 已带，`/omit-if-no-ref/`） | `pcie30x2m0_pins`（`rk3568-pinctrl.dtsi:1561`） | `pcie20m2_pins`（`rk3568-pinctrl.dtsi:1499`） |
| 100MHz 参考时钟 | 板载 U20 PI6C557-03BLE（25M 晶振）→ CLK0 到 J12、CLK1 到 SoC `PCIE30_REFCLKP/N_IN` | SoC 直出 `PCIE20_REFCLKP/N`（球 V24/V25）→ J19 pin47/49，无板载 buffer |
| 3.3V 供电 | `VCC3V3_PCIE`（U5 SCT2250FPA，EN=`PCIE_PWREN_H`）→ `VCC3V3_M2` → J12 | `VCC3V3_PCIE` → U32 MT9700HT5 限流开关（EN=`WIFI_PWREN_H`）→ `VCC3V3_WIFI` → J19 |

### 1.2 侧带 / 使能 GPIO（详见 xlsx「控制与GPIO引脚」）

| 信号 | SoC GPIO（球号） | 复用 | 板载路径 | 连接器脚 |
|---|---|---|---|---|
| `PCIE30X2_CLKREQn_M0` | GPIO0_A6（AE24） | func2 | R227 22R | J12-52 CLKREQ# |
| `PCIE30X2_PERSTn_M0` | GPIO0_C6（AD20） | func3 | R228 22R | J12-50 PERST# |
| `PCIE30X2_WAKEn_M0` | GPIO0_C5（AC21） | func3 | R229 22R | J12-54 PEWake# |
| `PCIE30X2_BUTTONRSTn` | GPIO0_B0（AD23） | func3 | 未接 | — |
| `PCIE20_CLKREQn_M2` | GPIO1_B0（球号待查） | func4 | R107 22R | J19-53 CLKREQ0# |
| `PCIE20_PERSTn_M2` | GPIO1_B2（球号待查） | func4 | R288 22R | J19-52 PERST0# |
| `PCIE20_WAKEn_M2` | GPIO1_B1（球号待查） | func4 | R108 22R | J19-55 PEWAKE0# |
| `W_DISABLE2` | GPIO0_C1（AF23） | GPIO | R109 22R，R110 10K 上拉到 VCC3V3_WIFI | J19-54 W_DISABLE2# |
| `W_DISABLE1` | GPIO0_C0（AD22） | GPIO | R173 22R，R174 10K 上拉 | J19-56 W_DISABLE1# |
| `WIFI_REG_ON` | GPIO3_D5（AA5） | GPIO | R295 22R | J19-23 SDIO_RESET# |
| `WIFI_WAKE_HOST` | GPIO3_D4（AA1） | GPIO/中断 | R296 22R | J19-21 SDIO_WAKE# |
| `UART_WAKE_HOST` | GPIO0_B0 / UART 侧（AF25 网络标签） | uart_wake_host | U31 RS0104 电平转换 | J19-20 UART_WAKE#_3P3 |
| `PCIE_PWREN` | GPIO0_D5（AD25） | GPIO | U4 RS0104 → `PCIE_PWREN_H`（U5 EN） | — |
| `PCIE_CLKPWREN` | GPIO0_D6（AC24） | GPIO | U4 RS0104 → `PCIE_CLKPWREN_H`（U21 EN） | — |
| `USB_PWREN` / `USB_OTG_PWREN` | GPIO0_D3（AE26）/ GPIO0_D4（AB23） | GPIO | U4 RS0104 → `USB_PWREN_H` / `USB_OTG_PWREN_H` | — |
| `WIFI_PWREN` | GPIO3_A2（AE5） | GPIO | U32 MT9700HT5 EN（`WIFI_PWREN_H`），R301 3.4K 设限流 ≈2A | J19-2/4/72/74 VCC_3P3 |

J19 未接（原理图打 ×）：pin6/8（LED）、16/18、38~50（vendor/COEX）、59~75（含 66/68/70 的 PERST1#/CLKREQ1#/PEWAKE1#）——**E-key 第二路 PCIe 未用**。

### 1.3 高速差分与参考时钟（详见 xlsx「高速差分与时钟」）

- **J12 TX lane0**：`PCIE30_TX0P/N`（AA28/AA27）→ C321/C320 220nF → J12-49/47（PETp0/PETn0）；**RX lane0**：J12-43/41 → `PCIE30_RX0P/N`（AC28/AC27），直连无 AC 电容。
- **J12 TX lane1**：`PCIE30_TX1P/N`（AB28/AB27）→ C318/C316 220nF → J12-37/35；**RX lane1**：J12-31/29 → `PCIE30_RX1P/N`（AD28/AD27）。
- **J12 REFCLK**：U20 `CLK0/CLK0#`（15/14 脚）→ R223/R224 33R → 并 R226/R227 49.9R 到地 → 网络 `PCIE30_REFCLKP/N_CON` → R231/R233 0R → J12-55/53。
- **SoC REFCLK 输入**：U20 `CLK1/CLK1#`（11/10 脚）→ R232/R235 33R → 并 R236/R237 49.9R 到地 → `PCIE30_REFCLKP/N_IN` → SoC 球 Y25/AA25。
- **U20 PI6C557-03BLE 配置**：X1/CLK（4 脚）= 25MHz 晶振 Y1 + C317/C319 6pF；X2（5 脚）经 R225 22R 反馈到晶振输出；IREF（9 脚）R234 470R 到地（数据手册：50Ω 走线取 475Ω，IREF≈2.32mA）；`S1=0`（R239 10K 下拉）、`S0=1`（R238 10K 上拉）→ **100MHz**（手册表 1：S1S0=01 为 100MHz）；`SS1=SS0=0`（R240/R241 下拉）→ **No Spread**（板上标注的 Spread 表 00 也是 No Spread）。
- **OE（6 脚，内部上拉）**：`PI6C_OE` 接 Q7（S8050 NPN）集电极 + R242 10K 上拉到 `VCC3V3_PI6C`；Q7 基极 ← R243 10K ← `PCIECLKIC_OE_H`，并有 R245 51K 基-射下拉。基极悬空时 Q7 截止 → `PI6C_OE`=高（输出使能）；`PCIECLKIC_OE_H` 拉高 → Q7 导通 → OE 拉低（关输出）。⚠ 但 `PCIECLKIC_OE_H` **全图只出现这一处**，找不到来源（见 §6 待确认 1）。
- **SoC 侧 RESREF**：`PCIE30_RESREF`（球 U19）+ 板上校准电阻。
- **J19（PCIe2.0 x1）**：`PCIE20_TXP/N`（W27/W28）→ C200/C201 220nF → J19-35/37；`PCIE20_RXP/N`（Y27/Y28）→ J19-40/42；`PCIE20_REFCLKP/N`（V24/V25）直连 J19-47/49。**注意 `PCIE20_*` 与 SATA2、QSGMII_M1 共球**（第 11 页），所以 `&pcie2x1` 和 `&sata2`（dtsi:241，其 port0 用 `&combphy2 PHY_TYPE_SATA`）**不能同时启用**。

### 1.4 供电、电平转换与 IO 域（详见 xlsx「电源与使能」）

- **U5 SCT2250FPA**（第 1 页）：12V DCIN → `VCC3V3_PCIE`，EN=`PCIE_PWREN_H` ← GPIO0_D5 经 U4 电平转换。`VCC3V3_PCIE` → R218/R219/R220 三颗 0R 并联 → `VCC3V3_M2` → J12（2/4/12/14/16/18/70/72/74 脚），去耦 C308 10uF + C309/C310 100nF。
- **U4 RS0104YTQF14**（第 8 页）：VCCA=VCC_1V8、VCCB=3.3V，输入侧（A）`USB_PWREN`(GPIO0_D3)/`USB_OTG_PWREN`(GPIO0_D4)/`PCIE_PWREN`(GPIO0_D5)/`PCIE_CLKPWREN`(GPIO0_D6) → 输出侧（B）`*_H`。
- **U21 RT9193-33GB**（第 18 页）：VIN=`VCC5V0_SYS` → `VCC3V3_PI6C`，EN=`PCIE_CLKPWREN_H`（R244 10K 下拉 + C327 100nF，默认关）。供 U20 的 VDDX/VDDA。
- **U32 MT9700HT5**（第 19 页）：`VCC3V3_PCIE` → `VCC3V3_WIFI`，EN=`WIFI_PWREN_H`（GPIO3_A2），去耦 C369 22uF + C368 100nF。
- **IO 域**：GPIO0_A6/C5/C6/D5/D6 属 PMUIO1/PMUIO2，3.3V，当前 DTS 已配 `pmuio1/pmuio2-supply = <&vcc3v3_pmu>`，与图一致；GPIO1_B0~B2 属 VCCIO2 域，当前 `vccio2-supply = <&vcc_1v8>`。
- **W_DISABLE1/2** 各有 10K 上拉到 `VCC3V3_WIFI`：默认高 = 禁用 WiFi，要启用需把 GPIO0_C0/C1 拉低。

---

## 2. 7.3.8 现状与缺口

### 2.1 dtsi 里的节点（**都没启用**）

| 节点 | 位置 | 关键属性 | 状态 |
|---|---|---|---|
| `pcie3x2` | `rk3568.dtsi:206-256` | `compatible="rockchip,rk3568-pcie"`，6 路时钟（aclk_mst/slv/dbi、pclk、aux、pipe），`resets=<&cru SRST_PCIE30X2_POWERUP>` `reset-names="pipe"`，`phys=<&pcie30phy>` `phy-names="pcie-phy"`，`power-domains=<&power RK3568_PD_PIPE>`，`msi-map=<0x2000 &its 0x2000 0x1000>`，子节点 `pcie3x2_intc` | disabled |
| `pcie3x1` | `rk3568.dtsi:151-204` | 同上，bus 0x10-0x1f、domain 1、lane0（1+1 拆分时用） | disabled，**本板不用** |
| `pcie30phy` | `rk3568.dtsi:138-150` | `compatible="rockchip,rk3568-pcie3-phy"`，`clocks=<&pmucru CLK_PCIE30PHY_REF_M/N>, <&cru PCLK_PCIE30PHY>`，`resets=<&cru SRST_PCIE30PHY>`，`rockchip,phy-grf=<&pcie30_phy_grf>`（`syscon@fdcb8000`，`rk3568.dtsi:133`） | disabled |
| `pcie2x1` | `rk356x-base.dtsi:1008-1050` | 同 compatible，`phys=<&combphy2 PHY_TYPE_PCIE>`，`resets=<&cru SRST_PCIE20_POWERUP>`，`max-link-speed=<2>`，子节点 `pcie_intc` | disabled |
| `combphy2` | `rk356x-base.dtsi:1821-1837` | `compatible="rockchip,rk3568-naneng-combphy"`，`assigned-clock-rates=<100000000>`，`resets=<&cru SRST_PIPEPHY2>`，`rockchip,pipe-grf=<&pipegrf>`，`rockchip,pipe-phy-grf=<&pipe_phy_grf2>`（`rk356x-base.dtsi:390`） | disabled |

### 2.2 驱动匹配（全部已在树内，**不用改代码**）

| 驱动 | of_match | RK3568 匹配情况 |
|---|---|---|
| `drivers/pci/controller/dwc/pcie-dw-rockchip.c` | `rockchip,rk3568-pcie` → `rockchip_pcie_rc_of_data_rk3568`（`.mode = DW_PCIE_RC_TYPE`） | ✅ 两路都用它（rc 模式） |
| `drivers/phy/rockchip/phy-rockchip-snps-pcie3.c` | `rockchip,rk3568-pcie3-phy` → `rk3568_ops` | ✅ `pcie30phy` |
| `drivers/phy/rockchip/phy-rockchip-naneng-combphy.c` | `rockchip,rk3568-naneng-combphy` | ✅ `combphy2`（`PHY_TYPE_PCIE`） |
| `drivers/pci/controller/pcie-rockchip-host.c` / `pcie-rockchip.c` | 仅 `rockchip,rk3399-pcie` | ❌ **不适用**，别误开 `PCIE_ROCKCHIP_HOST` |

`pcie-dw-rockchip.c` probe 里会取：`vpcie3v3` regulator（`devm_regulator_get_enable_optional`，`-ENODEV` 可忽略，但**本板必须提供**，否则 U5 不会上电）、`reset-gpios`（`devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)`，可选；初始化时先写 0、LTSSM 使能后写 1，所以 DT 要写 `GPIO_ACTIVE_HIGH`）、`pcie-phy`、`supports-clkreq`（布尔，可选）。

`phy-rockchip-snps-pcie3.c`（RK3568）：读取 `data-lanes` 判 bifurcation（**不写 = 聚合 x2**，正好对应 J12 走 lane0+lane1）、`rockchip,rx-common-refclk-mode`（不写=1）、复位 `SRST_PCIE30PHY`、轮询 `SRAM_INIT_DONE`；失败会打印 `lock failed ... check input refclk and power supply`。**注意 3 处差异**：
- 主线 7.3.8 的 pcie3 PHY 驱动**没有** 5.10 厂商版里的 `phy_fw` 下载代码；
- 厂商 5.10 用 `rockchip,pcie30-phymode`，主线用 `data-lanes`，DT 别照抄厂商属性；
- 主线该驱动的参考时钟门控只来自 PMUCRU 的 `CLK_PCIE30PHY_REF_M/N`（PPLL 分频），**代码里没有切外部 `REFCLK_IN` 的逻辑**（见 §6 待确认 2）。

### 2.3 配置缺口

- 原始 defconfig（61 行）没有任何 `CONFIG_PCI*`、`CONFIG_PHY_ROCKCHIP_*PCIE*`、`COMBOPHY`；2027-01-01 已在末尾追加 5 个配置（见 §3）。`.config` 仍是旧的 `# CONFIG_PCI is not set`，编译前要重新生成。
- 已有的依赖项：`CONFIG_ARCH_ROCKCHIP=y`、`CONFIG_ROCKCHIP_PM_DOMAINS=y`、`CONFIG_PM_GENERIC_DOMAINS_OF=y`、`CONFIG_COMMON_CLK_ROCKCHIP=y`、`CONFIG_CLK_RK3568=y`、`CONFIG_REGULATOR_FIXED_VOLTAGE=y`、`CONFIG_ROCKCHIP_IODOMAIN=y` —— 够用，不用额外补。

---

## 3. defconfig 改动（已落地 2027-01-01）

在 `arch/arm64/configs/rk3568_minimal_defconfig` 末尾追加（62–67 行）：

```make
# PCIe: pcie3x2 (M.2 M-key) + pcie2x1 (M.2 E-key WiFi)
CONFIG_PCI=y
CONFIG_PCI_MSI=y
CONFIG_PCIE_ROCKCHIP_DW_HOST=y
CONFIG_PHY_ROCKCHIP_SNPS_PCIE3=y
CONFIG_PHY_ROCKCHIP_NANENG_COMBO_PHY=y
```

| 配置 | 位置 / 依赖 | 作用 |
|---|---|---|
| `CONFIG_PCI` | `drivers/pci/Kconfig` | 打开 PCI 子系统（`CONFIG_PCI_MSI` 是其子菜单，驱动 `depends on PCI_MSI`） |
| `CONFIG_PCI_MSI` | `drivers/pci/Kconfig:44` | `PCIE_ROCKCHIP_DW_HOST` 的硬依赖（`select GENERIC_MSI_IRQ`） |
| `CONFIG_PCIE_ROCKCHIP_DW_HOST` | `drivers/pci/controller/dwc/Kconfig:372`（bool，`depends on PCI_MSI/ARCH_ROCKCHIP/OF`，`select PCIE_DW_HOST, PCIE_ROCKCHIP_DW, PCI_HOST_COMMON`） | RK3568 RC 主控驱动 `pcie-dw-rockchip.c` |
| `CONFIG_PHY_ROCKCHIP_SNPS_PCIE3` | `drivers/phy/rockchip/Kconfig:110`（tristate，`depends on (ARCH_ROCKCHIP && OF) \|\| COMPILE_TEST`，`select GENERIC_PHY, MFD_SYSCON`） | PCIe3 PHY（`pcie30phy`） |
| `CONFIG_PHY_ROCKCHIP_NANENG_COMBO_PHY` | `drivers/phy/rockchip/Kconfig:69`（tristate，`depends on ARCH_ROCKCHIP && OF`，`select GENERIC_PHY`） | Combo PHY（`combphy2`，PCIe2.0 x1 用） |

> `PCI_HOST_COMMON`、`PCIE_DW_HOST`、`GENERIC_PHY`、`MFD_SYSCON` 等由上面 `select` 自动带出，不必手写。
> 改法同 eMMC：`./build.sh kernel-config-7.3` 进 menuconfig（Device Drivers → PCI support / PHY Subsystem）退出保存，自动 `savedefconfig` 回写 defconfig；或直接往 defconfig 追加 5 行后 `./build.sh k738`。
> 最小验证只看 `pcie3x2` 的话，`PHY_ROCKCHIP_NANENG_COMBO_PHY` 可不加（但 `combphy0/1` 若当前依赖它，本来就该开；先确认 `&combphy0/1` 现在能否 probe）。

---

## 4. DTS 改动（已落地并已与参考内核对齐，`rk3568-evb1-v10.dts`）

> 2027-01-01 第二轮：按用户要求“和参考内核一致”，把 PCIe 部分改成参考内核 `~/ztl/kernel-zhengdianyuanzi`
> （项目内 `rk3568-evb1-ddr4-v10.dtsi:38-78, 91-101, 355-362`，最终 dtb 反编译 `.ztl-YM568-linux.dtb.dts.tmp`）的写法。
> 第一轮自创的 `vcc3v3_pi6c`/`vcc3v3_wifi`/`pcie3x2 pinctrl`/`pcie2x1` 等已按参考内核移除。
>
> 参考内核有而 7.3.8 未加的一项：`pcie30_avdd0v9`/`pcie30_avdd1v8`（always-on 固定 0.9/1.8V，无 GPIO）——7.3.8 主线 `pcie30phy` 节点和驱动都不消费 supply（`rk3568.dtsi:138-148` 无 supply 属性），加不加等效，故未加。
> 参考内核 `&sata2 { status="okay" }`（用 combphy2）而 7.3.8 未开 sata2：因参考内核 pcie2x1=disabled，sata2 才能用 combphy2；本板 7.3.8 暂不启用 sata2，combphy2 保持 okay 无消费者。

### 4.1 供电 regulator（落地后）

```dts
	vcc3v3_pcie: regulator-vcc3v3-pcie {
		compatible = "regulator-fixed";
		enable-active-high;
		gpio = <&gpio0 RK_PD4 GPIO_ACTIVE_HIGH>;	/* 与参考内核一致（参考 dtb: gpio0 28） */
		regulator-name = "vcc3v3_pcie";
		regulator-min-microvolt = <3300000>;
		regulator-max-microvolt = <3300000>;
		startup-delay-us = <5000>;
		vin-supply = <&dc_12v>;				/* VCC12V_DCIN */
	};
```

与原理图的差异（已写进 DTS 注释）：原理图上 `GPIO0_D4` 标的是 `USB_OTG_PWREN`、`PCIE_PWREN` 才是 `GPIO0_D5`；参考内核 `vcc3v3_pcie` 写的是 GPIO0_D4，且它的 `vcc5v0_otg` 也写 GPIO0_D4（参考 dtb 两处同为 `gpio0 28`，参考内核本身共用该脚）。按“和参考内核一致”保留 D4；若实测 J12 无 3.3V，把 `gpio` 改回 `RK_PD5` 即可（`vcc5v0_usb_otg` 已占 D4 且与参考内核一致；`dc_12v` 板级 DTS 已有）。

已删除：`vcc3v3_pi6c`（GPIO0_D6）、`vcc3v3_wifi`（GPIO3_A2）——参考内核没有这两个 regulator。

### 4.2 pinctrl

已删除 `&pinctrl` 下的 `pcie` 子节点（`pcie_pwren_en` / `pcie_clkpwren_en` / `pcie_wifi_pwren_en`）；`pcie30x2m0_pins` / `pcie20m2_pins` 不再被引用（dtsi 里仍定义着，不动）。`&pinctrl` 只剩 `leds` / `pmic` / `goodix_gpio` / `usb` 四组。

### 4.3 控制器节点（落地后）

```dts
&combphy0 { status = "okay"; };
&combphy1 { status = "okay"; };
&combphy2 { status = "okay"; };	/* 参考内核 combphy2_psq 也 okay；7.3.8 未启用 sata2 */

&pcie30phy {
	status = "okay";		/* 不写 data-lanes = 默认聚合 x2（参考内核亦裸节点） */
};

&pcie3x2 {
	reset-gpios = <&gpio2 RK_PD6 GPIO_ACTIVE_HIGH>;	/* 参考内核原样 */
	vpcie3v3-supply = <&vcc3v3_pcie>;
	status = "okay";
};

&pcie2x1 {
	status = "disabled";		/* 参考内核最终 dtb 即 disabled */
};
```

`reset-gpios` 极性说明：7.3.8 `pcie-dw-rockchip.c:579-583` probe 取 `reset` 为 `GPIOD_OUT_LOW`（可选），`rockchip_pcie_start_link()`（:386-411）依次 `gpiod_set_value_cansleep(rst_gpio, 0)`（assert）→ 使能 LTSSM → `msleep(PCIE_T_PVPERL_MS)` → `gpiod_set_value_cansleep(rst_gpio, 1)`（release）；参考内核 5.10 `pcie-dw-rockchip.c` 也是先 assert 再 release、DT 同样写 `GPIO_ACTIVE_HIGH`（5.10 里 `reset-gpios` 必填，7.3.8 为可选）。所以 `GPIO_ACTIVE_HIGH` 表示“1=释放、0=复位中”，与参考内核语义一致。

注意 `GPIO2_PD6`(球 AD6) 在本板原理图上是引到 J14 40pin 排针的通用 IO，并不是 PCIe 的 PERST#（图上网标 `PCIE30X2_PERSTn_M0`=GPIO0_C6）；参考内核就是用 GPIO2_PD6 当 `reset-gpios`，这里照参考内核，不再用 M0 pinctrl。

---

## 5. 板级 DTS 与 PCIe 引脚冲突处理（**已全部处理** 2027-01-01）

| # | 原有节点 | 原占 GPIO | 原理图真实功能 | 实际处理（已改） |
|---|---|---|---|---|
| 1 | `vcc5v0_usb_host` + pinctrl `vcc5v0_usb_host_en` | GPIO0_A6 | `PCIE30X2_CLKREQn_M0`（R227→J12-52） | regulator `gpio` 与 pinctrl 均改到 **GPIO0_D3**（`RK_PD3`，USB_PWREN→U4→`USB_PWREN_H`→U29 EN），A6 释放（最终按参考内核，pcie3x2 不用 M0 pinctrl） |
| 2 | `vcc3v3_lcd1_n` + pinctrl `vcc3v3_lcd1_n_en` | GPIO0_C5 | `PCIE30X2_WAKEn_M0`（R229→J12-54） | **整块删除**（本板无 LCD1），C5 释放（同上，不引用 `pcie30x2m0_pins`） |
| 3 | `led_work` + pinctrl `led_work_en` | GPIO0_C0 | GPIO0_C0 = `W_DISABLE1`（J19-56）；本板心跳灯 `WORKING_LEDEN_H` 实际在 **GPIO0_C3(AE23)**（第 8/21 页，Q6 NPN 高有效） | `led_work` 的 `gpios` 与 pinctrl 均改到 **GPIO0_C3**（`RK_PC3`），C0 释放给 W_DISABLE1 |
| 4 | `vcc5v0_usb_otg` + pinctrl `vcc5v0_usb_otg_en` | GPIO0_A5 | `HOST_WAKE_UART`（非 PCIe 侧带） | regulator `gpio` 与 pinctrl 均改到 **GPIO0_D4**（`RK_PD4`，USB_OTG_PWREN→U4→`USB_OTG_PWREN_H`→U30 EN） |

> 补充：`W_DISABLE1`(GPIO0_C0) / `W_DISABLE2`(GPIO0_C1) 在原理图上各有 10K 上拉到 VCC3V3_WIFI，**默认高 = WiFi 射频关闭**；若上板要用 E-key WiFi，需要后续在 DTS 里给这两个脚拉低（如 mmc-pwrseq 或 gpio-hog），并拉高 `WIFI_REG_ON`(GPIO3_D5)。这两脚目前未在 DTS 中配置。

---

## 6. 已按参考内核对齐的未决项 / 仍需上板验证的点

> 2027-01-01 第二轮：上一轮列出的 4 个未决项按用户“和参考内核一致”处理（参考内核 = `~/ztl/kernel-zhengdianyuanzi`，其 DTS/DTSI、`.config`、5.10 驱动源码与最终 dtb `.ztl-YM568-linux.dtb.dts.tmp` 均已核对）：

1. **`PCIECLKIC_OE_H` 无驱动源 → 不处理（与参考内核一致）**：参考内核 DTS/DTSI、`.config` 与 5.10 `phy-rockchip-snps-pcie3.c` 里都没有任何 PCIECLKIC / PI6C_OE 的 GPIO 控制，PI6C557 的 OE 脚靠 R242 上拉到 `VCC3V3_PI6C` 默认使能。7.3.8 同样不碰它；若实测 J12 无 100MHz，再查 `VCC3V3_PI6C` 是否上电（参考内核里它由硬件常供，没有 GPIO 控制，7.3.8 已删 `vcc3v3_pi6c`）。
2. **外部 REFCLK → 不处理（与参考内核一致）**：参考内核 5.10 `phy-rockchip-snps-pcie3.c` 只做 `phy_fw[]` 下载和 `rockchip,pcie30-phymode` / `rockchip,pipe-grf`（`PHP_GRF_PCIESEL_CON`），没有切换外部 `REFCLK_IN` 的寄存器逻辑；7.3.8 主线驱动只有 `data-lanes`、`rockchip,rx-common-refclk-mode`，DTS 保持 `&pcie30phy { status="okay"; }` 裸节点，不写额外属性。
3. **GPIO1_B0~B2 球号 → 不再需要**：参考内核最终 dtb 里 `pcie2x1` 是 `disabled`，不引用 `pcie20m2_pins`，7.3.8 已同样改回 disabled。
4. **J12 / J19 实焊 → 按参考内核只启 `pcie3x2`（J12）**，J19（`pcie2x1`）disabled；参考内核对 WiFi 走的是 `&sdmmc2` + `wireless_wlan`(GPIO3_PD4)，7.3.8 暂未启用，后续调 WiFi 再照参考内核补。
5. **`&sata2` 与 `&pcie2x1` 互斥**：7.3.8 两者都 disabled（combphy2 无消费者），不冲突；参考内核是 `sata2` okay + `pcie2x1` disabled，也不冲突。
6. **`reset-gpios`=GPIO2_PD6 与原理图不一致（照参考内核保留）**：原理图 GPIO2_PD6(AD6) 是 J14 排针的 GPIO2_D6，PCIe PERST# 是 GPIO0_C6（M0 功能脚）；参考内核就是用 GPIO2_PD6 做 `pcie3x2` 的 `reset-gpios`（`rk3568-evb1-ddr4-v10.dtsi:355-362`，参考 dtb `reset-gpios = <&gpio2 30 0>`）。若上板发现 J12 pin50 PERST# 不随复位动作、枚举失败，再改回 M0 方案（给 `&pcie3x2` 加 `pinctrl-0=<&pcie30x2m0_pins>` 并去掉 `reset-gpios`）。
7. **`vcc3v3_pcie` 用 GPIO0_D4（参考内核）与原理图 `PCIE_PWREN`=GPIO0_D5 不一致**：参考内核 `vcc3v3_pcie` 与 `vcc5v0_otg` 都写 GPIO0_D4（参考 dtb 同为 `gpio0 28`，共用）。已照参考内核写 D4；若 J12 无 `VCC3V3_PCIE`，把 `vcc3v3_pcie` 的 `gpio` 改为 `RK_PD5`（`vcc5v0_usb_otg` 保持 D4 = 原理图 USB_OTG_PWREN）。
8. **无 vendor phy_fw**：参考内核 5.10 驱动有 `phy_fw[]` 下载（`snps pcie3phy FW update! size` 打印），7.3.8 主线驱动没有；若上板 `dmesg` 出现 `lock failed ... check input refclk and power supply` 或 link 不稳，再决定是否移植 vendor 的 fw 下载 / `pcie30-phymode` 逻辑（属改 C，需授权）。
9. **未编译**：defconfig（§3）与 DTS（§4/§5）已写入，但还没过 `dtc`/编译；编译前先让 `.config` 由 defconfig 重新生成（§7 第 1 步）。上板重点看 `dmesg | grep -iE "pcie|lock failed"` 与 `/sys/kernel/debug/pinctrl` 里 GPIO0_PD4、GPIO2_PD6 的占用状态。

---

## 7. 复现 / 验证步骤（待做）

```bash
# 1) defconfig（§3）与 DTS（§4/§5）已改；先让 .config 从 defconfig 重新生成
cd ~/ztl
./build.sh kernel-config-7.3     # 进 menuconfig 退出保存即回写 .config；或删掉 kernel-7.3.8/.config 再编
./build.sh k738                  # 编 7.3.8：Image + dtb + resource.img + boot.img
./build.sh updateimg-linux       # 打包 update.img（同 eMMC/双千兆流程）
# 烧录 output/linux-7.3.8/update.img
```

上板验证（内核串口 ttyS2）：

```bash
dmesg | grep -iE "pcie|rockchip-dw|phy.*pcie|combphy|pcie3"
ls /sys/bus/pci/devices/          # 期望看到 0000:20:00.0（domain2/bus0x20 的 RC / 下游设备）
cat /sys/bus/pci/devices/*/vendor /sys/bus/pci/devices/*/device
ls /sys/bus/pci/drivers/          # 有 nvme 时：ls /sys/bus/pci/drivers/nvme
# 若装了 pciutils：lspci -nn -vv
cat /sys/kernel/debug/clk/clk_summary | grep -i pcie
```

硬件测量点（万用表/示波器）：
- `VCC3V3_PCIE`（J12 的 3.3V 脚或 R218 前端）：用 `pcie3x2` 时是否 3.3V（已按参考内核配成 GPIO0_D4 = `vcc3v3_pcie` 的 `gpio`；原理图丝印 `PCIE_PWREN` 是 GPIO0_D5，见 §6.7）；
- `VCC3V3_PI6C`（U21 OUT / U20 pin16）：参考内核与 7.3.8 都没有 GPIO 控制（硬件常供），确认是否 3.3V；
- J12 pin55/53（=`R233/R231` 座子侧）与 SoC Y25/AA25：应有 100MHz HCSL 差分时钟；
- J12 pin50 PERST#：上电后应从低变高（释放）；
- 若 `dmesg` 出现 `lock failed ... check input refclk and power supply` → 先测时钟与 VCC3V3_PCIE，再按 §6.2 查 refclk 选择。

---

## 8. 相关文件索引

| 文件 | 说明 |
|---|---|
| `~/ztl/原理图/引脚表/pcie的配置引脚.xlsx` | 原理图 → 引脚 → DTS 对照表（6 sheet） |
| `~/ztl/原理图/ATOMPI-CA1_V1.1.1.pdf` | 原理图（第 1/8/11/14/18/19 页为本篇依据） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568.dtsi:133-256` | `pcie30_phy_grf` / `pcie30phy` / `pcie3x1` / `pcie3x2` |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk356x-base.dtsi:1008-1050, 1821-1837` | `pcie2x1` / `combphy2`（`:241-257` 为 `sata2`，与 pcie2x1 互斥） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-pinctrl.dtsi:1499, 1561` | `pcie20m2_pins` / `pcie30x2m0_pins` |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 板级 DTS：已落 PCIe regulator/pinctrl/节点与冲突清理（§4/§5） |
| `kernel-7.3.8/drivers/pci/controller/dwc/pcie-dw-rockchip.c` | RK3568 RC 驱动（probe 见 575-605、init 见 830-880 行） |
| `kernel-7.3.8/drivers/phy/rockchip/phy-rockchip-snps-pcie3.c` | PCIe3 PHY 驱动（`rk3568_ops`） |
| `kernel-7.3.8/drivers/phy/rockchip/phy-rockchip-naneng-combphy.c` | Combo PHY 驱动（`rk3568_combphy_cfgs`） |
| `kernel-7.3.8/drivers/pci/controller/dwc/Kconfig:372`、`drivers/phy/rockchip/Kconfig:69,110` | 对应 Kconfig 开关 |
| `kernel-7.3.8/arch/arm64/configs/rk3568_minimal_defconfig` | 已加 5 个 PCIe 配置项（§3） |
| `kernel-7.3.8/doc/nvme驱动移植/readme.md` | NVMe 部分：`CONFIG_BLK_DEV_NVME=y`、probe 调用链、上板验证与排查 |
| `kernel-7.3.8/doc/emmc的驱动移植/readme.md`、`doc/双千兆网的驱动/readme.md` | 同风格移植记录（构建/烧录流程同） |
| 主线参考 DTS（WebFetch 存于工作区 `cache/pcie/mainline_evb1.dts`） | `rk3568-evb1-v10.dts` 的 `vcc3v3_pcie` + `&pcie3x2 { reset-gpios; vpcie3v3-supply; }` 写法 |
| 参考内核 `~/ztl/kernel-zhengdianyuanzi/arch/arm64/boot/dts/rockchip/rk3568-evb1-ddr4-v10.dtsi:38-78, 91-101, 355-362` | 参考内核 PCIe 配置：pcie30_avdd0v9/1v8、vcc3v3_pcie(GPIO0_D4)、combphy0/1/2 okay、pcie30phy okay、pcie3x2 reset-gpios GPIO2_PD6 + vpcie3v3-supply（§4 照搬来源） |
| 参考内核最终 dtb 反编译 `~/ztl/kernel-zhengdianyuanzi/arch/arm64/boot/dts/rockchip/.ztl-YM568-linux.dtb.dts.tmp` | 核对最终值：pcie3x2 okay + `reset-gpios=<&gpio2 30 0>`；pcie2x1 disabled；vcc3v3_pcie/vcc5v0_otg 同为 `gpio0 28`；work_led `gpio0 16`(C0)；vcc3v3_lcd0_n `gpio0 23`(C7) |
| 参考内核驱动 `kernel-zhengdianyuanzi/drivers/phy/rockchip/phy-rockchip-snps-pcie3.c`、`drivers/pci/controller/dwc/pcie-dw-rockchip.c`、`.config` | 5.10 vendor：phy_fw 下载、`rockchip,pcie30-phymode`、reset-gpios/vpcie3v3 必填；无外部 REFCLK 切换、无 PCIECLKIC_OE 控制（§6.1/§6.2/§6.8） |

---

## 9. 驱动调用流程（分层调用链 · 各阶段 C 文件与职责）

本节的调用链以 **pcie3x2（J12，M.2 M-key）** 为例，`pcie2x1`（J19）除 ① 的 match data 相同、③ 换成 `combphy2` 的 `rockchip_combphy_init()` 外，其余完全相同（同一 `rockchip_pcie_probe` / `dw_pcie_host_init`）。

### 9.1 总流程图

```mermaid
flowchart TD
  S1["① 匹配 + probe 入口<br/>pcie-dw-rockchip.c · rockchip_pcie_probe()"] --> S2["② 资源 + 3.3V 供电<br/>resource_get / reset_control_assert<br/>regulator core → fixed.c（GPIO0_D4 → U5，参考内核）"]
  S2 --> S3["③ PHY 初始化<br/>phy-core.c：phy_init + phy_power_on<br/>snps-pcie3.c rk3568_init / naneng-combphy.c"]
  S3 --> S4["④ 时钟 + 解复位<br/>rockchip_pcie_clk_init()（clk_bulk_*）<br/>reset_control_deassert()"]
  S4 --> S5["⑤ RC 模式配置<br/>rockchip_pcie_configure_rc()<br/>APB：MODE_RC / LTSSM_ENHANCE + INTx"]
  S5 --> S6["⑥ DWC host 通用初始化<br/>pcie-designware-host.c：dw_pcie_host_init()<br/>resources → ops->init → MSI → detect"]
  S6 --> S7["⑦ setup_rc + 起链<br/>dw_pcie_setup_rc() → start_link（PERST#/LTSSM）<br/>→ wait_for_link()"]
  S7 --> S8["⑧ 枚举 + 设备绑定<br/>drivers/pci/probe.c：pci_host_probe()<br/>→ nvme / pcieport / wifi probe"]
  S8 --> S9["运行时：INTx（链式）/ MSI（msi-map → GIC ITS）"]
  S8 --> S10["异常：sys 中断 → link down<br/>reset_root_port 重走 ③~⑦"]
```

### 9.2 分阶段明细

| 阶段 | 入口函数 | C 文件 | 做了什么 |
|---|---|---|---|
| ① 驱动匹配 | `rockchip_pcie_probe()` | `drivers/pci/controller/dwc/pcie-dw-rockchip.c:810`（`of_match` 表 `:975`，`builtin_platform_driver` `:999`） | platform bus 按 `compatible="rockchip,rk3568-pcie"` 匹配 → `rockchip_pcie_rc_of_data_rk3568{ .mode = DW_PCIE_RC_TYPE }`；`devm_kzalloc` rockchip_pcie；`pci.dev=dev; pci.ops=&dw_pcie_ops; pci.data=data`；`n_fts[0]=n_fts[1]=255`（默认 210 在 RK3568 上有问题）；同时两条 PHY 驱动各自 `module_platform_driver` 注册（`phy-rockchip-snps-pcie3.c:349`、`phy-rockchip-naneng-combphy.c:1441`），等待被引用 |
| ② 资源 + 供电 | `rockchip_pcie_resource_get()`、`devm_regulator_get_enable_optional()`、`reset_control_assert()` | `pcie-dw-rockchip.c:571`；`drivers/regulator/devres.c:110`、`drivers/regulator/core.c`、`drivers/regulator/fixed.c:321`（`gpiod_get_optional`）；`drivers/reset/core.c:517`；`drivers/gpio/gpiolib.c`；pinctrl：不再引用 `pcie30x2m0_pins`（已按参考内核删掉 pinctrl-0），GPIO2_PD6 由 gpiod 走 pinctrl 默认 GPIO 功能 | `devm_platform_ioremap_resource_byname("apb")` 映射 `0xfe280000`（APB 控制寄存器，独立于 DBI）；`devm_gpiod_get_optional("reset", GPIOD_OUT_LOW)`（本板用：`reset-gpios=<&gpio2 RK_PD6 GPIO_ACTIVE_HIGH>`）；`devm_reset_control_array_get_exclusive()` 取 `resets`+`reset-names="pipe"`（`SRST_PCIE30X2_POWERUP`）；读布尔 `supports-clkreq`；先 `reset_control_assert()` 按住控制器复位；`devm_regulator_get_enable_optional("vpcie3v3")` 拿 `vpcie3v3-supply` → fixed regulator 驱动把 `gpio`（本板按参考内核用 GPIO0_D4）拉高 → U5 SCT2250FPA 输出 `VCC3V3_PCIE`（失败 `-ENODEV` 被忽略，但本板必须配） |
| ③ PHY 初始化 | `rockchip_pcie_phy_init()` → `phy_init()` / `phy_power_on()` | `pcie-dw-rockchip.c:596`；`drivers/phy/phy-core.c:225`（`phy_init`）、`:302`（`phy_power_on`）；`drivers/phy/rockchip/phy-rockchip-snps-pcie3.c:208/99/247`；`drivers/phy/rockchip/phy-rockchip-naneng-combphy.c:257/823/403` | `devm_phy_get(dev, "pcie-phy")` 按 `phys` 拿 PHY；`phy_init()` 调 `phy_ops.init`：**pcie30phy** → `rockchip_p3phy_init()`（先 `clk_bulk_prepare_enable` 开 `refclk_m/refclk_n`（PMUCRU）+ `pclk`，`reset_control_assert(p30phy)`，再 `rk3568_init()`：写 `GRF_PCIE30PHY_CON9` 去 PMA clamp → 遍历 `data-lanes` 判是否 bifurcation（不写=data-lanes 默认聚合）→ 写 `CON6`（`BIFURCATION_LANE_0_1` 或清）→ `reset_control_deassert(p30phy)` → `regmap_read_poll_timeout(STATUS0, SRAM_INIT_DONE)`，超时报 `lock failed ... check input refclk and power supply`）；**combphy2** → `rockchip_combphy_init()`：开 clk → 按 `priv->type == PHY_TYPE_PCIE` 调 `rk3568_combphy_cfg()` 写 GRF `con0~con3_for_pcie` → `reset_control_deassert(phy_rst)`（PCIe 不轮询 ready，只有 USB3 才轮询）；`phy_power_on()` 因 p3phy/combphy 的 `phy_ops` 没有 `.power_on`，直接返回 0 |
| ④ 时钟 + 解复位 | `rockchip_pcie_clk_init()`、`reset_control_deassert()` | `pcie-dw-rockchip.c:553`；`include/linux/clk.h:1210`（`clk_bulk_prepare_enable` 内联）、`drivers/clk/clk-bulk.c:141`（`clk_bulk_get_all`）；`drivers/clk/rockchip/clk-rk3568.c`（gate）；`drivers/reset/core.c` | `devm_clk_bulk_get_all()` 取节点 `clocks`/`clock-names` 的 6 路（`ACLK_PCIE30X2_MST/SLV/DBI`、`PCLK_PCIE30X2`、`CLK_PCIE30X2_AUX_NDFT`、`CLK_PCIE30X2_PIPE_DFT`）并 `clk_bulk_prepare_enable()` 全部开；`reset_control_deassert(rst)` 释放 `SRST_PCIE30X2_POWERUP`；**注意 pcie30phy 的时钟/复位不在这里**，在 ③ 的 `rockchip_p3phy_init()` 里自己开、自己放 |
| ⑤ RC 模式配置 | `rockchip_pcie_configure_rc()` | `pcie-dw-rockchip.c:688`（`:626` 为 `dw_pcie_ops`，`:438` 为 `rockchip_pcie_host_ops`） | `platform_get_irq_byname("sys")` → `devm_request_threaded_irq(..., rockchip_pcie_rc_sys_irq_thread, IRQF_ONESHOT)`（GIC SPI 165）；写 APB `PCIE_CLIENT_HOT_RESET_CTRL`（0x180）`LTSSM_ENABLE_ENHANCE=1`；写 `PCIE_CLIENT_GENERAL_CON`（0x0）`MODE=RC`；`of_irq_get_byname("legacy")`（SPI 162）→ `rockchip_pcie_init_irq_domain()` 建 INTx 4 路线性 irq_domain（child 节点 `legacy-interrupt-controller`）→ `irq_set_chained_handler_and_data(legacy, rockchip_pcie_intx_handler)`；`pp->ops = &rockchip_pcie_host_ops` → **调 `dw_pcie_host_init(pp)`**；之后写 `INTR_MASK_MISC` 放开 hot-reset/link-down 中断 |
| ⑥ DWC host 通用初始化 | `dw_pcie_host_init()` | `drivers/pci/controller/dwc/pcie-designware-host.c:570`；`drivers/pci/controller/dwc/pcie-designware.c:114`（`dw_pcie_get_resources`）；`pcie-dw-rockchip.c:421`（`rockchip_pcie_host_init`，作为 `pp->ops->init`） | `devm_pci_alloc_host_bridge()` → `dw_pcie_host_get_resources()`（读 `reg-names="config"` 的窗口，判断是否 ECAM；读 `ranges` 得 IO/mem 窗口；再 `dw_pcie_get_resources()`：映射 `dbi`（`0x3c0800000`）、`atu`（缺省 `dbi+…`）、`dma`，并取复位/`pe_rst`）→ `pp->ops->init()` = **`rockchip_pcie_host_init()`**（设 `dbi_base2 = dbi_base + 0x100000`；`rockchip_pcie_configure_l1ss()`：有 `supports-clkreq` 才写 `CLKREQ_READY`+`l1ss_support=true`，否则 `CLKREQ_PULL_DOWN`；`rockchip_pcie_enable_l0s()` 写 LNKCAP 的 ASPM L0S；挂 `bridge->reset_root_port = rockchip_pcie_rc_reset_root_port`；用 `dbi2` 清 RP 的 BAR0/BAR1 假窗口）→ MSI：本板 `msi-map = <0x2000 &its 0x2000 0x1000>`，`use_imsi_rx=false` 且 `ops->msi_init=NULL`，**不走 `dw_pcie_msi_host_init()`**，MSI 交给 GIC ITS 的 `msi-map` 路径（`drivers/irqchip/irq-gic-its-msi-parent.c` + `irq-gic-v3-its.c`）→ `dw_pcie_version_detect()`、`dw_pcie_iatu_detect()`、`dw_pcie_edma_detect()`；`pci->num_lanes < 1` 时从 `num-lanes`（2）补齐 |
| ⑦ setup_rc + 起链 | `dw_pcie_setup_rc()` → `dw_pcie_start_link()` → `dw_pcie_wait_for_link()` | `pcie-designware-host.c:1110`；`pcie-designware.c:1270`（`dw_pcie_setup`）、`:769`（`dw_pcie_wait_for_link`）、`:830` 附近（`dw_pcie_link_up` 默认）；`pcie-dw-rockchip.c:386`（`start_link`）、`:334`（`link_up`）、`:322`（`enable_ltssm`）、`:413`（`stop_link`） | `dw_pcie_setup_rc()`：`dbi_ro_wr_en` 解锁只读 → `dw_pcie_setup()`（`link_set_max_speed`、写 `N_FTS=255` 到 `PORT_AFR`/`LINK_WIDTH_SPEED_CONTROL`、`PORT_LINK_CONTROL` 使能 DLL link、`link_set_max_link_width(2)`）→ RC 的 BAR0=4/BAR1=0、bus 号 0x00/0x01/0xff、`PCI_COMMAND=IO|MEM|MASTER|SERR`、`latency` → `dw_pcie_hide_unsupported_l1ss()` → `dw_pcie_iatu_setup()`（outbound iATU：`reg` 的 `ranges` 三项，把 CPU 物理地址 0x3c0000000→PCI 0x0、0x3c0800000 等映射）→ 写 `PCI_CLASS_DEVICE=0x060400`（PCI bridge）→ 写 `PORT_LOGIC_SPEED_CHANGE` → `dbi_ro_wr_dis`；然后 `if (!dw_pcie_link_up()) dw_pcie_start_link()` → `dw_pcie_ops.start_link` = **`rockchip_pcie_start_link()`**：`gpiod_set_value(rst_gpio,0)`（本板 `reset-gpios`=GPIO2_PD6，拉低 assert 复位）→ 写 APB `GENERAL_CON` 的 `ENABLE_LTSSM` → `msleep(PCIE_T_PVPERL_MS)` 等电源/时钟稳定 → `rockchip_pcie_ltssm_trace(true)`（debugfs/TRACE 用，无 CONFIG_TRACING 时为空）→ `gpiod_set_value(rst_gpio,1)` 释放复位（release）；`dw_pcie_wait_for_link()`：按 `PCIE_LINK_WAIT_MAX_RETRIES×SLEEP` 轮询 `dw_pcie_link_up()` = `rockchip_pcie_link_up()`（读 APB `0x300` LTSSM STATUS，`[17:16]==0x3` 即 LINKUP），成功读 `PCI_EXP_LNKSTA` 打印 `PCIe Gen.%u x%u link up`；若 LTSSM 停在 Detect.Quiet/Active 打印 `Device not found` 返回 `-ENODEV`（不致命，继续枚举），Poll.Active 返回 `-EIO`，其余 `Link failed to come up` 返回 `-ETIMEDOUT`（致命，走 `dw_pcie_stop_link()` 回退） |
| ⑧ 枚举 + 设备绑定 | `pci_host_probe()` | `drivers/pci/probe.c:3267`（`pci_host_probe`）、`drivers/pci/setup-bus.c`、`drivers/pci/bus.c`、`drivers/pci/pci-driver.c`；设备侧 `drivers/nvme/host/pci.c`、`drivers/pci/pcie/portdrv.c` 等 | `pci_scan_root_bus_bridge()` → 读 `0:0.0` 的 vendor/device、枚举 `pcie3x2_intc` 之后的子总线（下游设备，如 NVMe 一般在 domain2 bus 0x20 下）、`pci_assign_unassigned_root_bus_resources()` 分配 BAR/桥窗口 → `pcie_bus_configure_settings()` 协商 MPS/MRRS → `pci_bus_add_devices()` 注册 `struct pci_dev` 并 match 驱动（`nvme`/`pcieport` 等 probe）；`pp->ops->post_init`（未实现）→ `dwc_pcie_debugfs_init()` |
| ⑨ 运行时：中断 | — | `pcie-dw-rockchip.c:140`（`rockchip_pcie_intx_handler`）、`:156/163`（mask/unmask）、`:190`（`init_irq_domain`）、`:630`（`rockchip_pcie_rc_sys_irq_thread`）；`drivers/irqchip/irq-gic-v3-its.c`、`drivers/irqchip/irq-gic-its-msi-parent.c`；`drivers/pci/msi/irqdomain.c`(若有) | **INTx**：GIC SPI 162 → `rockchip_pcie_intx_handler`（chained：读 `PCIE_CLIENT_INTR_STATUS_LEGACY` 0x8，逐 bit `generic_handle_domain_irq`）→ 4 路线性域 → `rockchip_intx_mask/unmask`（写 `INTR_MASK_LEGACY` 0x1c 的上/下半字）；**MSI**：设备写 MSI 地址（由 ITS 分配）→ ITS 翻译 → GIC；**sys 中断线程**（SPI 165）：读 `INTR_STATUS_MISC` 0x10 并清，若 `LINK_REQ_RST_NOT_INT` 则对根端口调 `pci_host_handle_link_down()` |
| ⑩ 异常恢复 | `rockchip_pcie_rc_reset_root_port()` | `pcie-dw-rockchip.c:889`；`drivers/pci/pcie/err.c`（`pci_host_handle_link_down` 所在） | `dw_pcie_stop_link()`（写 `DISABLE_LTSSM`）→ `clk_bulk_disable_unprepare()` → `rockchip_pcie_phy_deinit()`（`phy_power_off`+`phy_exit`）→ `reset_control_assert()` → 再走 `rockchip_pcie_phy_init()` → `reset_control_deassert()` → `rockchip_pcie_clk_init()` → `pp->ops->init()` → `LTSSM_ENHANCE`、`MODE_RC` → `dw_pcie_setup_rc()` → `dw_pcie_start_link()` → `dw_pcie_wait_for_link()`（即在中断上下文里把 ③~⑦ 重做一遍，失败打印 `Root Port reset completed` 调试日志） |

### 9.3 涉及的全部 C 文件清单

| 层 | 文件 | 在本流程中的职责 |
|---|---|---|
| Rockchip glue（主控） | `drivers/pci/controller/dwc/pcie-dw-rockchip.c` | 匹配/探测、APB 侧寄存器（MODE、LTSSM 开关、中断状态与屏蔽）、PHY/时钟/复位/regulator 申请、`dw_pcie_ops`（link_up/start_link/stop_link/get_ltssm）、INTx chained 域、link-down 恢复 |
| DesignWare 核心 | `drivers/pci/controller/dwc/pcie-designware.c` | 映射 `dbi/atu/dma`、配置链路速率/宽度/N_FTS（`dw_pcie_setup`）、轮询 link up（`dw_pcie_wait_for_link`）、默认 `link_up` 读 `PCIE_PORT_DEBUG1` |
| DesignWare 核心 | `drivers/pci/controller/dwc/pcie-designware-host.c` | `dw_pcie_host_init()`：host bridge、config 窗口/ECAM、资源配置、`dw_pcie_setup_rc()`（RC BAR/bus/command/class/iATU/SPEED_CHANGE）、`dw_pcie_msi_host_init()`（无 `msi-map` 时才走） |
| DesignWare 核心 | `drivers/pci/controller/dwc/pcie-designware.h` | `dw_pcie_start_link/stop_link` 内联（转 `pci->ops->*`）、结构体与寄存器定义、`dw_pcie_link_up/get_ltssm` 内联 |
| PHY（PCIe3 2-lane） | `drivers/phy/rockchip/phy-rockchip-snps-pcie3.c` | `rk3568_ops`：`CON9` 去 clamp、`data-lanes` 判 bifurcation、`CON6`、释放 `p30phy` 复位、轮询 `SRAM_INIT_DONE`；probe 里 `syscon` 取 `pcie30_phy_grf`、`rx-common-refclk-mode` 默认全 1 |
| PHY（Combo，pcie2x1） | `drivers/phy/rockchip/phy-rockchip-naneng-combphy.c` | `rk3568_combphy_cfgs`（id 0/1/2 对应 `0xfe820000/0xfe830000/0xfe840000`，`combphy2=id2`）：按 `PHY_TYPE_PCIE` 写 GRF `con0~3_for_pcie`，释放 `phy_rst`；`force_rxterm_det_rdy=true`（`RK3568_PHYREG26`） |
| PHY 框架 | `drivers/phy/phy-core.c` | `phy_init/exit/power_on/power_off`、`devm_phy_get("pcie-phy")`、`of_phy_simple_xlate`/自定义 `xlate` 解析 `phys` 的 `#phy-cells` |
| Regulator | `drivers/regulator/core.c`、`drivers/regulator/devres.c`、`drivers/regulator/fixed.c` | `devm_regulator_get_enable_optional("vpcie3v3")` 解析 `vpcie3v3-supply` → `regulator-fixed` 的 `gpiod_get_optional(dev, NULL, gflags)` 申请 `gpio` 并驱动 EN 脚；`enable-active-high` 即 `GPIOD_OUT_HIGH` |
| GPIO / pinctrl | `drivers/gpio/gpiolib.c`、`drivers/pinctrl/core.c`、`drivers/pinctrl/rockchip/pinctrl-rockchip.c` | regulator-fixed 与 `reset-gpios`(GPIO2_PD6) 的 gpiod 申请；`pcie30x2m0_pins`/`pcie20m2_pins` 已不引用（参考内核无 pinctrl-0） |
| 时钟 | `include/linux/clk.h`（`clk_bulk_*` 内联）、`drivers/clk/clk-bulk.c`、`drivers/clk/rockchip/clk-rk3568.c` | `clk_bulk_get_all` 按 `clocks` 属性取 6 路；`prepare_enable` 逐路 enable；门控都在 `clk-rk3568.c`：CRU 的 `ACLK_PCIE30X2_*`/`PCLK_PCIE30X2`/`CLK_PCIE30X2_AUX_NDFT`/`CLK_PCIE30X2_PIPE_DFT`，以及 PMUCRU 表（`rockchip,rk3568-pmucru`，`GATE(CLK_PCIE30PHY_REF_M, "ppll_ph0")` 在 :1583、`GATE(CLK_PCIE30PHY_REF_N, "ppll_ph180")` 在 :1585） |
| 复位 | `drivers/reset/core.c` | `reset_control_array_get_exclusive()` / `assert` / `deassert`（CRU `SRST_PCIE30X2_POWERUP`、PHY 内部用的 `SRST_PCIE30PHY`/`SRST_PIPEPHY2`） |
| PCI 核心 | `drivers/pci/probe.c`、`drivers/pci/setup-bus.c`、`drivers/pci/bus.c`、`drivers/pci/pci-driver.c` | `pci_host_probe()` 枚举、BAR/窗口分配、`pci_bus_add_devices()`、设备与驱动 match/bind |
| 中断 | `drivers/irqchip/irq-gic-v3-its.c`、`drivers/irqchip/irq-gic-its-msi-parent.c`、`drivers/pci/msi/*`（如 `pci_msi_setup_msi_irqs`） | `msi-map` → ITS 分配 MSI 地址/中断；INTx 走 `pcie-dw-rockchip.c` 的链式 handler |
| 设备驱动 | `drivers/nvme/host/pci.c`、`drivers/pci/pcie/portdrv.c`、`drivers/net/wireless/...`（WiFi） | 枚举完成后各自 probe；它们的 PCI ID 匹配结果才是「J12/J19 是否真的 link + 枚举成功」的最终判据 |

### 9.4 关键失败点与对应日志 / 定位

| 现象 | 阶段 | 代码位置 | 先查什么 |
|---|---|---|---|
| `vpcie3v3` 相关 `failed to enable vpcie3v3 regulator` | ② | `pcie-dw-rockchip.c:847` | DT 是否写了 `vpcie3v3-supply`，`vcc3v3_pcie` regulator 是否 `enable-active-high` + `gpio=<&gpio0 RK_PD4>`（参考内核；若 J12 无 3.3V 见 §6.7 改 RK_PD5） |
| `... lock failed 0x%x, check input refclk and power supply` | ③ | `phy-rockchip-snps-pcie3.c:135` | 量 `VCC3V3_PI6C`（U21 输出，参考内核与 7.3.8 均无 GPIO 控制、硬件常供）与 REFCLK（J12-55/53 或 Y25/AA25 的 100MHz）；PI6C557 的 OE 由 Q7 反相，见 §6.1；另见 §6.2（外部 REFCLK 是否被 PHY 采用） |
| `failed to init phy ...` / `missing PHY` | ③ | `pcie-dw-rockchip.c:852` / `:604` | `phys = <&pcie30phy>` / `<&combphy2 PHY_TYPE_PCIE>` 是否存在、`pcie30phy`/`combphy2` 是否 `status="okay"`、PHY 的 `clocks`/`syscon` 是否齐全 |
| `failed to enable clocks` | ④ | `pcie-dw-rockchip.c:567` | 节点 `clocks` 是否全（6 路）、CRU 驱动是否注册（`CLK_RK3568`） |
| `Device not found`（dmesg 有、无报错退出） | ⑦ | `pcie-designware.c:790` | LTSSM 停在 Detect：J12 是否有模块、`reset-gpios`(GPIO2_PD6) 与 `vcc3v3_pcie`(GPIO0_D4) 是否生效、REFCLK 是否到位（§6.6/§6.7） |
| `Link failed to come up. LTSSM: ...`（`dw_pcie_host_init` 失败，返回 `-ETIMEDOUT`） | ⑦ | `pcie-designware.c:804` | 同上 + 查 `PHY_MODE`/bifurcation（`data-lanes` 不写=聚合，对应 J12 x2）、`&sata2` 是否与 pcie2x1 冲突 |
| `failed to get reset lines` / `failed to get clocks` | ② | `pcie-dw-rockchip.c:588` / `:560` | `resets=<&cru SRST_PCIE30X2_POWERUP>` 与 `reset-names="pipe"` 是否被板级覆盖；`combphy2` 的 `clocks` 是否被别处破坏 |
| INTx 无中断 / MSI 收不到 | ⑨ | `pcie-dw-rockchip.c:190`、ITS | `legacy-interrupt-controller` child 是否在（dtsi 自带）、`msi-map` 的 `0x2000` 与 `linux,pci-domain=<2>` 是否一致（pcie2x1 为 `<0>`，dtsi 已配） |

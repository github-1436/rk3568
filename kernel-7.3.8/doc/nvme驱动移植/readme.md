# kernel-7.3.8 NVMe 驱动移植记录（J12 M.2 M-key，PCIe3.0 x2）

> 目标：让**主线 Linux 7.3.8** 在 RK3568 实板（ztl-YM568，DTS `rk3568-evb1-v10.dts`）上识别 J12 上的 NVMe SSD 并正常读写。
> 前置：PCIe 已完成并**按参考内核对齐**（见 `doc/pcie驱动移植/readme.md`）：`&pcie3x2 { status="okay"; reset-gpios=<&gpio2 RK_PD6>; vpcie3v3-supply=<&vcc3v3_pcie>; }`、`&pcie30phy { status="okay"; }`。
> 状态（2027-01-01 10:26）：**已在实板验证通过——`/dev/nvme0n1` 出现，容量 128035676160 字节（119 GiB / 250069680×512），裸盘无分区表（正常）；待分区+格式化+挂载测速。**
> 引脚见 §1.1–§1.3；改了哪些配置和设备树见 §2.3–§2.4；完整驱动流程与 C 文件清单见 §3。
> 原则：**NVMe 驱动代码一字不改**（`drivers/nvme/host/pci.c` / `core.c` 主线自带，RK3568 走标准 PCIe 端点路径），只开 Kconfig；无新增 DTS 节点。

---

## 0. 当前状态

| 项 | 当前值 | 本轮是否改动 |
|---|---|---|
| 内核树 | `kernel-7.3.8/`（主线 vanilla 7.3.8） | — |
| PCIe 基础 | `pcie3x2` + `pcie30phy` 已 okay；PCI/MSI/GIC ITS 已在 `.config`（`CONFIG_PCI=y`、`CONFIG_PCI_MSI=y`、`CONFIG_ARM_GIC_V3_ITS=y`） | 之前已落地 |
| defconfig | `arch/arm64/configs/rk3568_minimal_defconfig` 末尾追加 `CONFIG_BLK_DEV_NVME=y`（67→69 行） | **已改**（§2） |
| `.config` | 已同步把 `# CONFIG_BLK_DEV_NVME is not set` 改为 `CONFIG_NVME_CORE=y` + `CONFIG_BLK_DEV_NVME=y`（生成物；重新 `kernel-config-7.3` 也会从 defconfig 得到同样结果） | **已改** |
| DTS | 无需再改（复用 `pcie3x2`；NVMe 无额外 GPIO/regulator 节点） | 不改 |
| NVMe 驱动 | `drivers/nvme/host/pci.c`（PCI 传输）、`core.c`（控制器/命名空间/块设备）、`Kconfig` 均在树内 | **未改** |
| 编译 / 上板 | 用户已编译烧录；实板 `fdisk -l` 已列出 `/dev/nvme0n1: 119 GB, 128035676160 bytes, 250069680 sectors`（§4.4） | **已验证** |
| 文件系统/分区 | `.config` 已有 `CONFIG_MSDOS_PARTITION=y`、`CONFIG_EFI_PARTITION=y`、`CONFIG_EXT4_FS=y`，无需再开 | 已有 |

---

## 1. 硬件与拓扑（为什么不需要改 DTS）

| 项 | 值 | 依据 |
|---|---|---|
| 插槽 | J12 M.2 M-key（PCIe3.0 x2），供电 `VCC3V3_M2` ← `VCC3V3_PCIE`（U5 SCT2250FPA） | 原理图第 18 页；`doc/pcie驱动移植/readme.md` §1 |
| 控制器 | `pcie3x2: pcie@fe280000`（`rk3568.dtsi:206-256`，`linux,pci-domain=<2>`、`bus-range=<0x20 0x2f>`、`max-link-speed=<3>`、`num-lanes=<2>`、`phys=<&pcie30phy>`） | dtsi |
| 枚举后 PCI 地址 | **`0000:20:00.0`**（domain 2 / bus 0x20）→ NVMe 命名设备 `/dev/nvme0`、`/dev/nvme0n1` | bus-range + probe.c |
| 中断 | `msi-map = <0x2000 &its 0x2000 0x1000>`（`rk3568.dtsi` pcie3x2 节点内）；`CONFIG_ARM_GIC_V3_ITS=y` → NVMe 用 **MSI-X**（多队列）；失败回退 MSI/INTx（`pci_alloc_irq_vectors` flags=`PCI_IRQ_ALL_TYPES`） | dtsi + pci.c:3213 |
| 供电/复位 | `vpcie3v3-supply=<&vcc3v3_pcie>`（GPIO0_D4，参考内核）、`reset-gpios=<&gpio2 RK_PD6>`（参考内核） | `rk3568-evb1-v10.dts` |
| 设备匹配 | `nvme_id_table` 最后一项 `PCI_DEVICE_CLASS(PCI_CLASS_STORAGE_EXPRESS, 0xffffff)`（`pci.c:4309`），即按 PCI class `0x010802` 匹配，**不依赖具体厂商 ID**；`pci_driver.name="nvme"`（`:4314`） | `drivers/nvme/host/pci.c` |

> 结论：NVMe 只是挂在 `pcie3x2` 下的一个标准 PCIe 端点（class 0x010802），**PCIe 起链成功 + NVMe Kconfig 打开**即可 probe，DTS 不需要加任何 NVMe 节点。

---

### 1.1 J12（M.2 M-key）连接器引脚（NVMe 实际走的信号）

| 功能 | J12 脚 | 板上网络 / 器件 | SoC 球 | 说明 |
|---|---|---|---|---|
| PCIe TX0+ / TX0− | 49 / 47 | `PCIE30_TX0P/N`，串 C321/C320 220nF | AA28 / AA27 | lane0 发送 |
| PCIe RX0+ / RX0− | 43 / 41 | `PCIE30_RX0P/N`（直连，无电容） | AC28 / AC27 | lane0 接收 |
| PCIe TX1+ / TX1− | 37 / 35 | `PCIE30_TX1P/N`，串 C318/C316 220nF | AB28 / AB27 | lane1 发送 |
| PCIe RX1+ / RX1− | 31 / 29 | `PCIE30_RX1P/N`（直连） | AD28 / AD27 | lane1 接收 |
| REFCLK+ / REFCLK− | 55 / 53 | `PCIE30_REFCLKP/N_CON` ← U20 PI6C557-03BLE `CLK0/CLK0#`（100MHz，经 33R 串阻 + 49.9R 并阻） | U20 输出；同源 `CLK1/CLK1#` 经 33R 回灌 SoC `PCIE30_REFCLKP/N_IN`（Y25/AA25） | 板载时钟 buffer，见 §1.3 |
| PERST# | 50 | `PCIE30X2_PERSTn_M0` ← R228 22R | GPIO0_C6（AD20）func3 | 原理图走 SoC M0 专用脚；**DTS 未用**（见 §1.2） |
| CLKREQ# | 52 | `PCIE30X2_CLKREQn_M0` ← R227 22R | GPIO0_A6（AE24）func2 | **DTS 未用** |
| PEWAKE# | 54 | `PCIE30X2_WAKEn_M0` ← R229 22R | GPIO0_C5（AC21）func3 | **DTS 未用** |
| 3.3V | 2/4/12/14/16/18/70/72/74 | `VCC3V3_M2` ← `VCC3V3_PCIE`（U5 SCT2250FPA，12V→3.3V） | — | 去耦 C308 10uF + C309/C310 100nF；EN=`PCIE_PWREN_H` |
| GND、其它 NC | — | — | — | 略 |

### 1.2 SoC 侧控制/使能脚与 DTS 实际用法

| 信号 / 用途 | 原理图 GPIO（球号） | 原理图上的作用 | 7.3.8 DTS 实际用法 |
|---|---|---|---|
| `PCIE_PWREN` | GPIO0_D5（AD25） | U4 RS0104 → `PCIE_PWREN_H` → U5 EN，开 `VCC3V3_PCIE` | ❌ 未用（`vcc3v3_pcie` 实际配 GPIO0_D4，对齐参考内核） |
| `USB_OTG_PWREN` | GPIO0_D4（AB23） | U4 → `USB_OTG_PWREN_H` → U30 EN（USB OTG 5V） | ✅ 实际当作 `vcc3v3_pcie` 的 `gpio`（参考内核就这么写）；同时 `vcc5v0_usb_otg` 也声明 D4，两者共用 |
| `PCIE_CLKPWREN` | GPIO0_D6（AC24） | U4 → `PCIE_CLKPWREN_H` → U21 EN，开 `VCC3V3_PI6C`（PI6C 供电） | ❌ 未用（参考内核无 vcc3v3_pi6c，该 regulator 已删） |
| `PCIECLKIC_OE_H` | 图上无驱动源 | 经 Q7 反相 → `PI6C_OE`（拉高=关时钟） | ❌ 未用（参考内核 DTS/驱动也不处理；R242 10K 上拉默认使能） |
| `PCIE30X2_PERSTn_M0` | GPIO0_C6（AD20） | J12-50 PERST#（M0 func3） | ❌ 未用（DTS 不引用 `pcie30x2m0_pins`） |
| `PCIE30X2_CLKREQn_M0` | GPIO0_A6（AE24） | J12-52 CLKREQ#（M0 func2） | ❌ 未用（原 EVB1 的 `vcc5v0_usb_host` 占 A6，已改到 GPIO0_D3） |
| `PCIE30X2_WAKEn_M0` | GPIO0_C5（AC21） | J12-54 PEWAKE#（M0 func3） | ❌ 未用（原 EVB1 的 `vcc3v3_lcd1_n` 占 C5，已删除） |
| `pcie3x2 reset-gpios` | GPIO2_D6（AD6） | 原理图上只是 J14 40pin 排针引出的通用 IO，**不是** PERST# | ✅ `reset-gpios = <&gpio2 RK_PD6 GPIO_ACTIVE_HIGH>`（对齐参考内核；7.3.8 驱动里 0=复位中、1=释放） |
| `WIFI_PWREN` | GPIO3_A2（AE5） | U32 MT9700HT5 EN → `VCC3V3_WIFI` → J19 | ❌ 未用（`pcie2x1` disabled，vcc3v3_wifi 已删） |
| `USB_PWREN` | GPIO0_D3（AE26） | U4 → `USB_PWREN_H` → U29 EN（USB HOST 5V） | ✅ `vcc5v0_usb_host` 的 `gpio`（从原 EVB1 的 A6 改来） |
| `USB_OTG_PWREN`（见上） | GPIO0_D4（AB23） | 见上 | ✅ `vcc5v0_usb_otg` 的 `gpio` |
| `WORKING_LEDEN` | GPIO0_C3（AE23） | 心跳灯 | ✅ `led_work`（从原 EVB1 的 C0 改来） |

> 结论：**NVMe 实际用到的 DTS 引脚只有 2 个**——`vcc3v3_pcie` 的 `gpio`=GPIO0_D4（开 U5 出 3.3V）与 `pcie3x2` 的 `reset-gpios`=GPIO2_D6（复位时序）；高速差分和 REFCLK 全是硬件直连，不进 DTS。

### 1.3 时钟与供电链路（硬件固定，DTS 只控 3.3V 使能与 reset）

| 链路 | 器件 / 走线 | 说明 |
|---|---|---|
| 100MHz 参考时钟 | Y1 25MHz 晶振 → U20 PI6C557-03BLE（S1S0=01→100MHz，SS1SS0=00 无展频，IREF R234 470R）→ `CLK0/CLK0#` → J12-55/53；`CLK1/CLK1#` → SoC `PCIE30_REFCLKP/N_IN`（Y25/AA25） | U20 由 `VCC3V3_PI6C`（U21 RT9193-33GB，VIN=VCC5V0_SYS，EN=`PCIE_CLKPWREN_H`）供电。参考内核与 7.3.8 都没给 U21/U20 配 GPIO 控制（按参考内核不配）；若上板没 100MHz，先量 U21 OUT 是否 3.3V |
| 3.3V 主供电 | DC12V → U5 SCT2250FPA（EN=`PCIE_PWREN_H`，U4 来自 GPIO0_D5）→ `VCC3V3_PCIE` → 0R R218/R219/R220 → `VCC3V3_M2` → J12 | DTS 的 `vcc3v3_pcie` 用 `gpio=GPIO0_D4` 拉高使能（对齐参考内核）；实板已能枚举盘，说明 3.3V 已到位 |
| 复位 | J12-50 PERST#；DTS 用 `reset-gpios=GPIO2_D6` 由驱动产生复位脉冲 | 7.3.8 `rockchip_pcie_start_link()`：拉低 → 使能 LTSSM → msleep → 拉高释放 |
| 中断 | `msi-map = <0x2000 &its 0x2000 0x1000>` → GIC ITS（`CONFIG_ARM_GIC_V3_ITS=y`） | 枚举地址 `0000:20:00.0`（domain 2 / bus 0x20） |

---

## 2. 改了哪些配置和设备树（defconfig / .config / rk3568-evb1-v10.dts）

### 2.1 改动

`arch/arm64/configs/rk3568_minimal_defconfig` 末尾追加：

```text
# NVMe: J12 M.2 M-key (PCIe3.0 x2, pcie3x2)
CONFIG_BLK_DEV_NVME=y
```

`.config`（当前生成物）同步：

```text
#
# NVME Support
#
CONFIG_NVME_CORE=y
CONFIG_BLK_DEV_NVME=y
```

### 2.2 依赖核对（`drivers/nvme/host/Kconfig:5-15`）

```text
config BLK_DEV_NVME
    tristate "NVM Express block device"
    depends on PCI && BLOCK
    select NVME_CORE
```

| 依赖/相关项 | 7.3.8 `.config` 现状 | 说明 |
|---|---|---|
| `CONFIG_BLOCK` / `CONFIG_BLK_DEV` | `=y` | 块层 |
| `CONFIG_PCI` / `CONFIG_PCI_MSI` | `=y` | 之前 PCIe 阶段已开 |
| `CONFIG_ARM_GIC_V3_ITS` | `=y` | MSI-X 走 GIC ITS（没有 ITS 也能回退 INTx，但多队列性能差） |
| `CONFIG_NVME_CORE` | 由 `BLK_DEV_NVME` select 自动变 `y` | 不可直接写在 defconfig 里（无 prompt 符号） |
| `CONFIG_NVME_MULTIPATH` | 未开（默认 n） | 单盘不需要；参考内核也没开 |
| `CONFIG_EFI_PARTITION` / `CONFIG_MSDOS_PARTITION` | `=y` / `=y` | GPT/MBR 分区可自动出 `/dev/nvme0n1pX` |
| `CONFIG_EXT4_FS` | `=y` | 挂载 ext4 盘 |
| `CONFIG_SWIOTLB` / `CONFIG_ZONE_DMA(32)` | `=y` | 64-bit DMA 受限时兜底（见 §6.4） |
| `CONFIG_PCIEASPM` | `=y`（`PCIEASPM_DEFAULT=y`） | 如遇不稳定可 bootargs `pcie_aspm=off` |

参考内核 `~/ztl/kernel-zhengdianyuanzi/.config:1675-1676` 也是 `CONFIG_NVME_CORE=y` + `CONFIG_BLK_DEV_NVME=y`（`NVME_MULTIPATH` 未开），与本次一致。

### 2.3 defconfig 全部改动（PCIe 前置轮 + 本轮 NVMe，汇总）

`arch/arm64/configs/rk3568_minimal_defconfig` 末尾当前内容（原 61 行 → 现 71 行）：

```text
# PCIe: pcie3x2 (M.2 M-key J12) + pcie2x1 (M.2 E-key J19)
CONFIG_PCI=y
CONFIG_PCI_MSI=y
CONFIG_PCIE_ROCKCHIP_DW_HOST=y
CONFIG_PHY_ROCKCHIP_SNPS_PCIE3=y
CONFIG_PHY_ROCKCHIP_NANENG_COMBO_PHY=y
# NVMe: J12 M.2 M-key (PCIe3.0 x2, pcie3x2)
CONFIG_BLK_DEV_NVME=y
```

| 配置项 | 作用 | 备注 |
|---|---|---|
| `CONFIG_PCI` / `CONFIG_PCI_MSI` | PCI 核心 + MSI/MSI-X | 必需 |
| `CONFIG_PCIE_ROCKCHIP_DW_HOST` | `pcie-dw-rockchip.c`（`rockchip,rk3568-pcie`） | 必需；**不要**开 `PCIE_ROCKCHIP_HOST`（那是 rk3399 的） |
| `CONFIG_PHY_ROCKCHIP_SNPS_PCIE3` | `pcie30phy` 驱动 | 必需 |
| `CONFIG_PHY_ROCKCHIP_NANENG_COMBO_PHY` | `combphy0/1/2` 驱动 | 参考内核同开；本板 pcie2x1 disabled 时它无 PCIe 消费者 |
| `CONFIG_BLK_DEV_NVME` | NVMe PCI 驱动（`drivers/nvme/host/pci.c`） | 本轮新加；`NVME_CORE` 由它 select |

由 defconfig 自动带出（当前 `.config` 已确认 `=y`，无需手写进 defconfig）：`CONFIG_PCI_DOMAINS`、`CONFIG_PCI_DOMAINS_GENERIC`、`CONFIG_PCI_ECAM`、`CONFIG_PCIEASPM(_DEFAULT)`、`CONFIG_NVME_CORE`、`CONFIG_ARM_GIC_V3_ITS`、`CONFIG_SWIOTLB`。
`.config` 里 `# CONFIG_PCIEPORTBUS is not set`、`# CONFIG_PCIE_PTM is not set`——NVMe 实测已通，**不需要**开。

### 2.4 设备树改动清单（`rk3568-evb1-v10.dts`）

> 全部是 DTS 改动，**未改任何 C**；已与参考内核 `~/ztl/kernel-zhengdianyuanzi` 对齐，实板已验证（NVMe 已识别）。

**新增 / 修改**

| 节点 / 属性 | 原值（EVB1 或第一轮试改） | 当前值 | 原因 |
|---|---|---|---|
| `vcc3v3_pcie` | EVB1 无；第一轮曾用 GPIO0_D5 + pinctrl `pcie_pwren_en` | `regulator-fixed; enable-active-high; gpio=<&gpio0 RK_PD4 GPIO_ACTIVE_HIGH>; startup-delay-us=<5000>; vin-supply=<&dc_12v>;`（**无** pinctrl） | 参考内核 `rk3568-evb1-ddr4-v10.dtsi:38-78`；被 `&pcie3x2` 的 `vpcie3v3-supply` 引用 |
| `&combphy0` / `&combphy1` / `&combphy2` | dtsi 默认 disabled | 都 `status = "okay"` | 参考内核同（`combphy2` 当前无消费者，`sata2` 保持 disabled，不冲突） |
| `&pcie30phy` | 默认 disabled | `status = "okay"`，**不写** `data-lanes` | 参考内核裸节点；7.3.8 驱动缺省聚合 x2（对应 J12 lane0+lane1） |
| `&pcie3x2` | 默认 disabled | `reset-gpios=<&gpio2 RK_PD6 GPIO_ACTIVE_HIGH>; vpcie3v3-supply=<&vcc3v3_pcie>; status="okay";`（**无** `pinctrl-0`） | 参考内核 `:355-362`；7.3.8 驱动 `reset-gpios` 可选但极性一致（低=复位中） |
| `vcc5v0_usb_host` | EVB1 GPIO0_A6（与 PCIe CLKREQ M0 冲突） | `gpio=<&gpio0 RK_PD3>`，pinctrl `vcc5v0_usb_host_en`(PIN 0 PD3) | 本板 USB_PWREN=GPIO0_D3，释放 GPIO0_A6 |
| `vcc5v0_usb_otg` | EVB1 GPIO0_A5 | `gpio=<&gpio0 RK_PD4>`，pinctrl `vcc5v0_usb_otg_en`(PIN 0 PD4) | 本板 USB_OTG_PWREN=GPIO0_D4；与 `vcc3v3_pcie` 共用（参考内核也是两处都写 gpio0 28） |
| `led_work` | EVB1 GPIO0_C0（与 J19 W_DISABLE1 冲突） | `gpios=<&gpio0 RK_PC3>`，pinctrl `led_work_en`(PIN 0 PC3) | 本板心跳灯 = GPIO0_C3（WORKING_LEDEN） |
| `&pmu_io_domains` | — | `pmuio1/pmuio2-supply=<&vcc3v3_pmu>`、`vccio2-supply=<&vcc_1v8>` | IO 域与原理图一致（GPIO0 3.3V、GPIO2 域 1.8V） |

**删除 / 不启用**

| 节点 / 属性 | 改前 | 现状 | 原因 |
|---|---|---|---|
| `&pcie2x1` | 第一轮曾 `status="okay"` + `pinctrl-0=<&pcie20m2_pins>` + `vpcie3v3-supply=<&vcc3v3_wifi>` | `status = "disabled"` | 参考内核最终 dtb 即 disabled（J19 E-key 走 SDIO WiFi，不占 PCIe） |
| `vcc3v3_pi6c` | 第一轮新增（GPIO0_D6，always-on） | 已删除 | 参考内核无此 regulator；PI6C 供电硬件固定 |
| `vcc3v3_wifi` | 第一轮新增（GPIO3_A2，always-on） | 已删除 | 参考内核无；`pcie2x1` disabled 后无消费者 |
| `&pinctrl` 下 `pcie` 组 | 第一轮新增 `pcie_pwren_en` / `pcie_clkpwren_en` / `pcie_wifi_pwren_en` | 已删除 | 参考内核无 pinctrl-0 |
| `pcie30x2m0_pins` / `pcie20m2_pins` 引用 | 第一轮 `pcie3x2`/`pcie2x1` 的 `pinctrl-0` | 不引用（dtsi 里仍保留定义） | 参考内核不用 M0/M2 专用复用脚 |
| `vcc3v3_lcd1_n` + `vcc3v3_lcd1_n_en` | EVB1 有（GPIO0_C5，与 PCIe WAKE M0 冲突） | 已删除 | 本板无 LCD1 |
| `vcc3v3_lcd0_n` 的 `gpio=<&gpio0 RK_PC7>` | EVB1 带 GPIO | 去掉 gpio，改 `boot-on/always-on` | 本板 LCD 3.3V 固定；C7 让给 HDMI CEC M1（屏幕轮的改动，非 PCIe 轮，记录在此备查） |

**`&pinctrl` 当前只剩 4 组**：`leds`(led_work_en, 0 PC3)、`pmic`(pmic_int, 0 PA3)、`goodix_gpio`(3 PA7/PB0)、`usb`(vcc5v0_usb_host_en 0 PD3 / vcc5v0_usb_otg_en 0 PD4)。

**冲突清理小结（4 处原 EVB1 占用 PCIe 相关脚）**：GPIO0_A6→`vcc5v0_usb_host` 改 D3；GPIO0_C5→删 `vcc3v3_lcd1_n`；GPIO0_C0→`led_work` 改 C3；GPIO0_B0→原 `pcie30x2m0_pins` 的 BUTTONRST（未接）不再引用。另 GPIO0_D4 由 `vcc5v0_usb_otg` 与 `vcc3v3_pcie` 共用（对齐参考内核），GPIO0_D5/D6/GPIO3_A2 在本板与 PCIe 相关但当前 DTS 未使用（原理图丝印的 PCIE_PWREN/PCIE_CLKPWREN/WIFI_PWREN）。

---

## 3. NVMe 驱动完整流程（含涉及的 C 文件与作用）

> **本板实际编入的对象**（`drivers/nvme/host/` 下已生成的 `.o` 确认）：`pci.o`（→ `nvme`）+ `core.o` `ioctl.o` `sysfs.o` `pr.o`（→ `nvme-core`）。其余文件因 Kconfig 开关未开**不编入**，见 §3.5。
> **分层要点**：`pci.c` 是唯一与 PCIe / 中断 / DMA 打交道的文件；`core.c` 只负责 NVMe 协议（队列命令、Identify、命名空间、块设备），不关心传输介质（PCIe / TCP / RDMA 共用）。所以 RK3568 上**只开 Kconfig、改 DTS，不改任何 C**。
> 调用方向：`block/blk-mq.c` →（`blk_mq_ops` 函数表，`pci.c:2296 nvme_mq_ops`）→ `pci.c` → `core.c` → 回到块层。

### 3.1 初始化流程（probe → `/dev/nvme0n1`）

```mermaid
flowchart TB
  subgraph PC[pci.c nvme.o PCIe 传输层]
    P1["nvme_probe() pci.c:3763"]
    P2["nvme_pci_alloc_dev() :3689<br/>dma mask 64bit / nvme_init_ctrl(core.c:5245)"]
    P3["nvme_dev_map() :3584<br/>ioremap BAR0 / 分配 queue 内存"]
    P4["nvme_reset_work() :3401（异步 work）"]
    P5["nvme_pci_enable() :3209<br/>pci_enable_device_mem / pci_set_master<br/>pci_alloc_irq_vectors 1 个 / 读 CAP 与 CSTS"]
    P6["nvme_pci_configure_admin_queue() :2347<br/>建 Admin SQ/CQ + queue_request_irq(:2182)"]
    P7["nvme_setup_io_queues() :2960<br/>nvme_setup_irqs :2909 / nvme_create_io_queues :2426"]
    P8["nvme_alloc_io_tag_set(core.c:5080) 注册 blk-mq ops :2296"]
  end
  subgraph CO[core.c nvme-core.o NVMe 通用层]
    C1["nvme_init_ctrl_finish() :3792"]
    C2["nvme_init_identify() :3645<br/>Identify Controller：型号/序列号/队列能力<br/>nvme_configure_apst :2958"]
    C3["nvme_start_ctrl() :5154<br/>状态 LIVE，唤醒 scan work"]
    C4["nvme_scan_work() :4669<br/>nvme_scan_ns_list :4576 / sequential :4628"]
    C5["nvme_alloc_ns() :4277<br/>nvme_init_ns_head :4138 / nvme_update_ns_info :2544<br/>add_disk → /dev/nvme0n1"]
  end
  subgraph IF[用户接口]
    I1["/dev/nvme0 字符设备 core.c:3891 nvme_dev_fops → ioctl.c"]
    I2["/sys/class/nvme/nvme0/*、/sys/block/nvme0n1/* → sysfs.c"]
    I3["/dev/nvme0n1 → 块层 blk-mq / 分区扫描"]
  end

  P1 --> P2 --> P3 --> P4 --> P5 --> P6 --> C1 --> C2 --> P7 --> P8 --> C3 --> C4 --> C5
  C5 --> I1
  C5 --> I2
  C5 --> I3
  C5 -. 失败 .-> X1["probe failed pci.c:3866<br/>Identify failed core.c:3655"]
```

### 3.2 读写 I/O 流程（提交 → 控制器 → 中断/完成）

```mermaid
flowchart LR
  subgraph BL[块层 block/blk-mq.c]
    A1["blk_mq_submit_bio :3115<br/>取 tag、按 CPU 选 hctx"]
    A2["blk_mq_end_request :1165"]
  end
  subgraph CO[core.c]
    B1["nvme_setup_cmd() :1107<br/>request → nvme_command<br/>读/写/FLUSH/DISCARD"]
    B2["nvme_complete_rq() :513<br/>nvme_end_req :466 解析状态码"]
  end
  subgraph PC[pci.c]
    D1["nvme_queue_rq() :1442<br/>nvme_prep_rq → nvme_map_data :1251"]
    D2["nvme_sq_copy_cmd + nvme_write_sq_db :722<br/>写 SQ tail doorbell"]
    D3["NVMe 控制器 DMA 读写 SSD"]
    D4["MSI-X 中断 nvme_irq() :1641<br/>轮询模式走 nvme_poll :1682"]
    D5["nvme_pci_complete_rq :1533<br/>nvme_unmap_data :938 + nvme_ring_cq_doorbell :1552"]
  end
  A1 --> B1 --> D1 --> D2 --> D3 --> D4 --> D5 --> B2 --> A2
  D4 -. 超时 .-> D6["nvme_timeout :1886<br/>nvme_dev_disable :3313<br/>重新 nvme_reset_work :3401"]
```

### 3.3 分阶段明细（阶段 → 文件:函数:行 → 做了什么 → 日志）

| # | 阶段 | 文件 : 函数 : 行 | 做了什么 | 正常 / 异常日志 |
|---|---|---|---|---|
| ① | 驱动注册 | `pci.c:4314 nvme_driver`（`.id_table=nvme_id_table` `:4114`，末项 `PCI_DEVICE_CLASS(PCI_CLASS_STORAGE_EXPRESS)` 按 class `0x010802` 匹配）；`:4337 module_init` | 启动时 `pci_register_driver(&nvme_driver)`，等待 PCI 枚举出设备 | — |
| ② | PCI 匹配 → probe | `pci.c:3763 nvme_probe`；`nvme_pci_alloc_dev` `:3689`；`nvme_dev_map` `:3584`；`core.c:5245 nvme_init_ctrl` | 分配 `nvme_dev`、`dma_set_mask_and_coherent(64 bit)`、建字符设备 `/dev/nvme0`（`nvme_dev_fops` core.c:3891）、BAR0 `ioremap`、挂 `nvme_reset_work` | `nvme nvme0: pci function 0000:20:00.0`（`pci.c:3784`） |
| ③ | 控制器使能 | `pci.c:3401 nvme_reset_work` → `pci.c:3209 nvme_pci_enable` | `pci_enable_device_mem`、`pci_set_master`、`pci_alloc_irq_vectors(1,1,ALL_TYPES)`（`:3233`）、读 CAP/CSTS（`CSTS==0xffffffff` 返回 `-ENODEV`）、算 `q_depth`/`db_stride` | 失败走 ⑨ |
| ④ | Admin 队列 | `pci.c:2347 nvme_pci_configure_admin_queue`；`core.c:5014 nvme_alloc_admin_tag_set`；`pci.c:3064 queue_request_irq` | 分配 4K 对齐 Admin SQ/CQ、写 AQA/ASQ/ACQ、置 CC.EN、等 RDY、申请 admin 中断 | 失败走 ⑨ |
| ⑤ | Identify Controller | `core.c:3792 nvme_init_ctrl_finish` → `:3645 nvme_init_identify`（发命令走 `nvme_submit_sync_cmd` `:1224`）→ `:2958 nvme_configure_apst` | 读型号/序列号/固件版本/队列能力/OAES/APST；配置 APST 省电 | `missing or invalid SUBNQN field.`（`core.c:3190`，**无害**）；失败 `Identify Controller failed`（`core.c:3655`） |
| ⑥ | IO 队列 | `core.c:5080 nvme_alloc_io_tag_set`；`pci.c:2960 nvme_setup_io_queues` → `:2909 nvme_setup_irqs`（`pci_alloc_irq_vectors_affinity` `:2944`）→ `:2426 nvme_create_io_queues`；`core.c:1752 nvme_set_queue_count` | 按 CPU 数与盘能力定队列数、申请 MSI-X 向量（每队列 1 个）、Create IO CQ/SQ、配 `nvme_mq_ops`（`pci.c:2296`，含 `.queue_rq`/`.complete`/`.timeout`/`.poll`） | `nvme nvme0: 4/0/0 default/read/poll queues`（`pci.c:3083`，数字随 CPU/盘变） |
| ⑦ | 上线 + 扫描命名空间 | `core.c:5154 nvme_start_ctrl`、`:4669 nvme_scan_work`、`:4576 nvme_scan_ns_list` / `:4628 nvme_scan_ns_sequential`、`:4480 nvme_scan_ns`、`:4277 nvme_alloc_ns`（→ `:4138 nvme_init_ns_head`、`:2544 nvme_update_ns_info`） | 状态切 LIVE、调度 scan work；Identify NS List / Identify NS 得到块大小与容量；`add_disk` 注册 `/dev/nvme0n1`，块层扫描分区表 | 成功无专用日志；`/proc/partitions` 出现 `nvme0n1`（本板实测已确认 119GB / 250069680 扇区） |
| ⑧ | 读写 I/O | `block/blk-mq.c:3115 blk_mq_submit_bio` → `core.c:1107 nvme_setup_cmd` → `pci.c:1442 nvme_queue_rq` → `pci.c:1251 nvme_map_data` → `pci.c:722 nvme_write_sq_db` → `pci.c:1641 nvme_irq` → `pci.c:1533 nvme_pci_complete_rq` → `core.c:513 nvme_complete_rq` → `core.c:466 nvme_end_req` → `block/blk-mq.c:1165 blk_mq_end_request` | 组命令、DMA 映射（PRP/SGL）、敲门铃、收完成、解析状态、回块层 | 无（`dd` 读写结果见 §4.4） |
| ⑨ | 失败 / 超时 | `pci.c:3866 dev_err_probe("probe failed")`；`pci.c:1886 nvme_timeout` → `:3313 nvme_dev_disable` → `:3401 nvme_reset_work` | probe 任一步失败打印 `probe failed <err>` 并释放；IO 超时则禁用控制器后重新走 ③~⑦ 复位恢复 | 见 §5 排查表 |

> 失败 errno 对照：`-ENODEV`(-19) = BAR0 读回 `0xffffffff`/CSTS 异常（设备没真正起来）；`-ETIMEDOUT`(-110) = admin 命令超时（链路/中断/时钟问题）；`-ENOMEM`(-12) = 队列内存/向量不够。

### 3.4 涉及的 C 文件清单（作用 + 关键函数 + 本板是否编入）

| 文件（`drivers/nvme/host/`） | 编成 | 作用 | 本板编入 | 关键函数（行号） |
|---|---|---|---|---|
| `pci.c`（4352 行） | `nvme.o` | **PCIe 传输层**：PCI 匹配/probe、BAR 映射、Admin/IO 队列内存、MSI-X 中断、PRP/SGL DMA 映射、超时复位、电源管理；`nvme_mq_ops` 实现 | ✅ `pci.o` 已生成 | `nvme_probe:3763`、`nvme_reset_work:3401`、`nvme_pci_enable:3209`、`nvme_pci_configure_admin_queue:2347`、`nvme_setup_io_queues:2960`、`nvme_queue_rq:1442`、`nvme_irq:1641`、`nvme_poll:1682`、`nvme_timeout:1886`、`nvme_pci_complete_rq:1533`、`nvme_map_data:1251`、`nvme_write_sq_db:722`、`nvme_id_table:4114`、`nvme_driver:4314` |
| `core.c`（5619 行） | `nvme-core.o` | **NVMe 通用层**：控制器状态机、Identify、命名空间/块设备、`nvme_command` 构造与完成解析、APST、tag_set 分配、盘复活扫描、字符设备注册 | ✅ `core.o` | `nvme_init_ctrl:5245`、`nvme_init_ctrl_finish:3792`、`nvme_init_identify:3645`、`nvme_start_ctrl:5154`、`nvme_scan_work:4669`、`nvme_alloc_ns:4277`、`nvme_setup_cmd:1107`、`nvme_complete_rq:513`、`nvme_end_req:466`、`nvme_submit_sync_cmd:1224`、`nvme_alloc_admin_tag_set:5014`、`nvme_alloc_io_tag_set:5080`、`nvme_set_queue_count:1752`、`nvme_dev_fops:3891` |
| `ioctl.c`（911 行） | `nvme-core.o` | **ioctl 接口**：`/dev/nvme0`、`/dev/nvme0n1` 的 `NVME_IOCTL_*`（admin cmd、user_io、subsystem reset 等），nvme-cli 走这里；块设备路径里的 `nvme_ioctl` | ✅ `ioctl.o` | `nvme_dev_ioctl:880`、`nvme_ns_chr_ioctl:663`、`nvme_ns_head_chr_ioctl:778`、`nvme_user_cmd:316`、`nvme_user_cmd64:364`、`nvme_submit_io:237`、`nvme_ioctl:647` |
| `sysfs.c`（1313 行） | `nvme-core.o` | **sysfs 属性**：`/sys/class/nvme/nvme0/{model,serial,state,...}`、`/sys/block/nvme0n1/...` 的 attribute group 与可见性过滤 | ✅ `sysfs.o` | `nvme_ns_attrs:252`、`nvme_ns_attr_groups:452`；控制器属性组同文件 |
| `pr.c`（348 行） | `nvme-core.o` | **持久化预留（PR）**：块设备 ioctl `BLK_*` → 转成 NVMe Reservation 命令（多主机访问控制） | ✅ `pr.o` | `nvme_pr_register:119`、`nvme_pr_reserve:144`、`nvme_pr_clear:180`、`nvme_pr_read_keys:232` |
| `constants.c`（203 行） | 条件 | 把 NVMe status 码转成可读错误字符串（`nvme_status_to_errno`）；仅 `CONFIG_NVME_VERBOSE_ERRORS=y` 时编入 | ❌ `.config` `# CONFIG_NVME_VERBOSE_ERRORS is not set` | — |
| `trace.c`（500 行） | 条件 | NVMe tracepoints（`nvme_complete_rq`、`nvme_init_request` 等），仅 `CONFIG_TRACING=y` 时编入 | ❌ `.config` 无 `CONFIG_TRACING=y`（仅 `TRACING_SUPPORT`） | — |
| `hwmon.c`（281 行） | 条件 | 把 Composite Temperature 等暴露为 hwmon 传感器；仅 `CONFIG_NVME_HWMON=y` | ❌ 未开（`HWMON=y` 但 `NVME_HWMON` 未开） | — |
| `multipath.c`（1504 行） | 条件 | NVMe 多路径：多个控制器共享 ns_head、故障切换；仅 `CONFIG_NVME_MULTIPATH=y` | ❌ 未开（单盘不需要，参考内核也未开） | — |
| `zns.c`（253 行） | 条件 | Zoned Namespace 支持；仅 `CONFIG_BLK_DEV_ZONED=y` | ❌ 未开 | — |
| `fault_inject.c`（93 行） | 条件 | 故障注入调试；仅 `CONFIG_FAULT_INJECTION_DEBUG_FS=y` | ❌ 未开（`CONFIG_FAULT_INJECTION` 未开） | — |
| `auth.c`（1130 行） | 条件 | NVMe in-band authentication（host 侧）；仅 `CONFIG_NVME_HOST_AUTH=y` | ❌ 未开 | — |
| `fabrics.c` / `rdma.c` / `tcp.c` / `fc.c` | 其他模块 | NVMe over Fabrics（TCP/RDMA/FC）传输层，非 PCIe 本地盘路径 | ❌ 未开（`NVME_TCP/FC` 未开，`NVME_CORE` 里也没编 fabrics） | — |
| `apple.c`（1732 行） | 其他模块 | Apple ANNS2 内置 NVMe 控制器（M1/M2），与本板无关 | ❌ 未开 | — |
| `nvme.h`（1352 行） | 头文件 | 内部结构体与接口声明：`struct nvme_ctrl`、`struct nvme_dev`、`struct nvme_queue`、`struct nvme_ops`（传输层函数表：`submit_async_event`/`reg_read32` 等）、命令/完成结构 | — | `nvme_ops` 是 `pci.c` 与 `core.c` 之间的契约 |

> 由 `drivers/nvme/host/Makefile`：`nvme-core-y += core.o ioctl.o sysfs.o pr.o`；`nvme-y += pci.o`；其余按 config 追加。本板 `.o` 实测只有 `core.o ioctl.o pr.o sysfs.o pci.o` 5 个。

### 3.5 流程边界：非 `drivers/nvme/` 目录但参与的 C 文件

| 文件 | 在本流程中的角色 |
|---|---|
| `drivers/pci/controller/dwc/pcie-dw-rockchip.c` | RK3568 PCIe RC 驱动：起链（LTSSM）、建立 `pci_bus`；调用 `nvme_probe` 的前提（前一份 `doc/pcie驱动移植/readme.md` §9） |
| `drivers/pci/probe.c` | PCI 枚举，读出 `0000:20:00.0` 的 vendor/device/class，创建 `pci_dev` 并匹配 `nvme_id_table` |
| `drivers/pci/irq.c`（`pci_alloc_irq_vectors*`） | 分配 MSI-X 向量（`pci.c:2944`/`:3233` 调用） |
| `drivers/irqchip/irq-gic-v3-its.c`、`irq-gic-v3.c` | GICv3 ITS：`msi-map` 把 PCIe MSI-X 地址映射到中断号（`CONFIG_ARM_GIC_V3_ITS=y`） |
| `block/blk-mq.c` | 块多队列：`blk_mq_submit_bio:3115`、`blk_mq_end_request:1165`、`blk_mq_complete_request:1342`，通过 `nvme_mq_ops` 回调 `nvme_queue_rq` |
| `kernel/dma/mapping.c` | `dma_map_sgtable` / `dma_unmap_sgtable` 等，`pci.c` 的 `nvme_map_data` / `nvme_unmap_data` 调用（64-bit DMA + `SWIOTLB=y` 兜底） |
| `drivers/nvme/common/keyring.c` | 仅 auth/ fabrics 用，本板不编 |

### 3.6 关键失败点 → 日志（与 §5 排查表对应）

| 失败点（文件:行） | 日志 | 先去 §5 看哪行 |
|---|---|---|
| `pci.c:3866` probe 失败 | `nvme 0000:20:00.0: probe failed -19` | 第 3 行（BAR0 全 ff / 设备没起来） |
| `core.c:3655` Identify 失败 | `nvme nvme0: Identify Controller failed (-110)` | 第 4 行（admin 超时，查链路/中断/时钟） |
| `core.c:1640` Identify NS 失败 | `nvme nvme0: Identify namespace failed (-5)` | 第 7 行（盘/命名空间异常） |
| `core.c:4602` Identify NS List 失败 | `nvme nvme0: Identify NS List failed (status=0x...)` | 第 7 行 |
| `pci.c:1886` IO 超时 | `nvme nvme0: I/O ... timeout, reset controller` | 第 6 行（ASPM/APST/链路） |
| 起链阶段 `pcie-dw-rockchip.c` / `phy-rockchip-snps-pcie3.c` | `lock failed ... check input refclk and power supply` | 第 1~2 行（供电/REFCLK/PHY fw） |

---

## 4. 编译与上板验证

### 4.1 编译

```bash
cd ~/ztl
./build.sh kernel-config-7.3      # 可选：.config 已同步；跑一遍可确认 BLK_DEV_NVME=y 生效
./build.sh k738                   # Image + dtb + resource.img + boot.img
./build.sh updateimg-linux        # 打包 output/linux-7.3.8/update.img
# 烧录 output/linux-7.3.8/update.img
```

### 4.2 上板检查（串口 ttyS2）

```bash
dmesg | grep -iE "pcie|nvme|rockchip-dw"
ls -l /dev/nvme*
ls /sys/class/nvme/                       # 期望有 nvme0
ls /sys/block/ | grep nvme                # 期望 nvme0n1
cat /sys/class/nvme/nvme0/model /sys/class/nvme/nvme0/firmware_rev /sys/class/nvme/nvme0/serial
cat /sys/class/nvme/nvme0/state           # 期望 live
cat /sys/block/nvme0n1/size               # 512B 扇区数
cat /proc/interrupts | grep -i nvme       # MSI-X 多队列中断
cat /proc/partitions
```

读写测试（**先确认 /dev/nvme0n1 是目标盘，raw dd 会破坏盘上数据**）：

```bash
# 只读测速（不破坏数据）
dd if=/dev/nvme0n1 of=/dev/null bs=1M count=256 iflag=direct

# 若要格式化/挂载 ext4（需板上有 mkfs.ext4，或先在别处格式化好）
# mkfs.ext4 -F /dev/nvme0n1
# mount -t ext4 /dev/nvme0n1 /mnt
# dd if=/dev/zero of=/mnt/test bs=1M count=256 conv=fsync
```

主机侧（若有 pciutils）：`lspci -nn -vv`（看 `0000:20:00.0` 的 vendor/device、LnkCap/LnkSta 速率与宽度、ASPM）。

### 4.3 期望的关键日志（从上到下）

```text
rockchip-pcie ...: PCIe Gen3 x2 link up               # pcie-dw-rockchip.c（doc/pcie驱动移植 §9 ⑦）
nvme nvme0: pci function 0000:20:00.0                  # pci.c:3784
nvme nvme0: missing or invalid SUBNQN field.          # 可选，core.c:3190，无害
nvme nvme0: 4/0/0 default/read/poll queues             # pci.c:3083
nvme0n1: p1                                           # 分区扫描（若有分区表）
```

### 4.4 实板结果（2027-01-01 10:18，用户串口 ttyS2）

```text
Disk /dev/mmcblk1boot1 doesn't contain a valid partition table
Disk /dev/nvme0n1: 119 GB, 128035676160 bytes, 250069680 sectors
122104 cylinders, 64 heads, 32 sectors/track
Units: sectors of 1 * 512 = 512 bytes
Disk /dev/nvme0n1 doesn't contain a valid partition table
```

结论：**NVMe 通路已通**。`nvme0n1` 已被块层注册且容量正确（250069680×512 = 128035676160），说明
PCIe 起链 → PCI 枚举 `0000:20:00.0` → `nvme_probe` → Identify Controller/Namespace → 注册 `/dev/nvme0n1` 全链路成功。
两条 `doesn't contain a valid partition table` 是裸盘（没写过分区表）的正常提示，不是错误；`mmcblk1boot1` 是 eMMC boot 分区，同理。

下一步（分区/格式化/挂载，**盘上无数据但操作前仍请确认设备名是 nvme0n1 而非 mmcblk***）：

```bash
# 1) 分区（交互：n → p → 1 → 回车 → 回车 → w）
fdisk /dev/nvme0n1
ls -l /dev/nvme0n1*          # 期望出现 /dev/nvme0n1p1

# 2) 格式化 + 挂载
mkfs.ext4 /dev/nvme0n1p1
mkdir -p /mnt/nvme && mount /dev/nvme0n1p1 /mnt/nvme
df -h /mnt/nvme

# 3) 测速（写后 fsync，读用 direct 跳过 page cache）
dd if=/dev/zero of=/mnt/nvme/test bs=1M count=512 conv=fsync
dd if=/mnt/nvme/test of=/dev/null bs=1M iflag=direct

# 4) 抓链路/队列信息（回填到本文档）
dmesg | grep -iE "pcie|nvme|rockchip-dw"
cat /sys/class/nvme/nvme0/state /sys/class/nvme/nvme0/model
cat /proc/interrupts | grep -i nvme
```

> 若 buildroot 里没有 `mkfs.ext4`/`fdisk`，先 `ls /sbin/mkfs* /sbin/fdisk /sbin/busybox` 确认可用命令（busybox 通常带 fdisk；ext4 可用 `mkfs.ext2` 或 `mount -t ext4` 先测）。

---

## 5. 失败现象 → 排查表

| 现象（dmesg / 状态） | 阶段 | 可能原因 / 排查 |
|---|---|---|
| 连 `rockchip-pcie` 起链日志都没有，或 `Device not found` | ① | PCIe 没起链：先按 `doc/pcie驱动移植/readme.md` §6 查供电（`vcc3v3_pcie` 配的是 GPIO0_D4，参考内核；原理图丝印 PCIE_PWREN 是 D5）、`reset-gpios` GPIO2_PD6、J12 是否插卡/实焊、REFCLK 100MHz（§6.1） |
| `lock failed ... check input refclk and power supply` | ① | PHY 未锁：量 `VCC3V3_PCIE`（J12 3.3V 脚）与 J12-55/53 100MHz；7.3.8 主线 PHY 驱动无 vendor `phy_fw`（pcie readme §6.8） |
| `nvme 0000:20:00.0: probe failed -19`（-ENODEV）且前面有 `reading CSTS register failed`（debug 日志） | ④ | BAR0 读回全 `0xffffffff`：设备未真正 enumerate 或供电/链路不稳；先看 `lspci` 是否能读到 vendor/device，再看 `dmesg` 的 PCIe 日志 |
| `nvme nvme0: pci function ...` 之后卡住，随后 `I/O ... timeout` / `Admin CQ ...` 超时 | ⑤ | Admin 命令（Identify）超时：多为链路不稳（ASPM/Gen3/PHY fw）、供电不足或中断未到；试 bootargs `pcie_aspm=off`，再查 `dmesg` 是否有 `lock failed` |
| 枚举成功但 `/proc/interrupts` 无 nvme 队列 / 中断数不涨，IO 极慢 | ⑥ | 检查 `CONFIG_ARM_GIC_V3_ITS=y`、`rk3568.dtsi` 的 `msi-map`；未开 ITS 时会退到 INTx 单队列 |
| 读写大流量时偶发 timeout / `Completion queue ...` / 盘掉线 | ⑧ | 先试 `pcie_aspm=off`、`nvme_core.default_ps_max_latency_us=0`（关 APST）；若仍偶发，考虑 RK3568 PCIe DMA 地址范围限制（驱动设 64-bit mask；可试给 `&pcie3x2` 补 `dma-ranges` 限 32-bit 并依赖 `CONFIG_SWIOTLB=y` 弹跳）——先上板拿日志再定 |
| 只认到 Gen1/Gen2 x1/x2 而非 Gen3 x2 | ① | 看 `lspci -vv` 的 LnkCap/LnkSta；无 phy_fw 时可能降速训练，**不影响 NVMe 使用**，仅性能差异 |
| 有 `/dev/nvme0` 但无 `/dev/nvme0n1` | ⑦ | 盘未格式化/无 namespace（Identify NS 返回 0）；检查盘本身（换盘/在其他机格式化） |
| 有 `nvme0n1` 但无 `nvme0n1p1` | ⑧ | 分区表类型：`.config` 已有 `EFI_PARTITION`/`MSDOS_PARTITION`；可 `cat /proc/partitions`、`dd if=/dev/nvme0n1 bs=512 count=1 | hexdump -C` 看前 512B |

---

## 6. 待确认 / 风险（上板时看）

1. **未编译、未上板**：本轮只加 `CONFIG_BLK_DEV_NVME=y`（defconfig + 当前 `.config`）并写本文档；没有改任何 C。编译由用户执行（§4.1）。
2. **PCIe 起链是前置**：NVMe 能否工作 100% 取决于 `pcie3x2` 先 link up。上一轮按“和参考内核一致”把 `vcc3v3_pcie` 定在 GPIO0_D4、`reset-gpios` 定在 GPIO2_PD6（与原理图丝印 PCIE_PWREN=D5 / PERST#=GPIO0_C6 不一致），若上板 NVMe 无枚举，**优先按 `doc/pcie驱动移植/readme.md` §6.6/§6.7 回退验证**（D4→D5、reset 改回 M0 pinctrl）。
3. **无 vendor phy_fw**：7.3.8 `phy-rockchip-snps-pcie3.c` 没有 5.10 参考内核的 `phy_fw[]` 下载和 `rockchip,pcie30-phymode`；若 link 不稳/PHY 不锁，可能需要移植 vendor 逻辑（改 C，需授权）。
4. **DMA**：`drivers/nvme/host/pci.c:3737-3740` 设 `DMA_BIT_MASK(64)`；RK3568 PCIe 对 64-bit DMA 的支持范围需上板验证，若大数据量 IO 异常再评估 `dma-ranges`/SWIOTLB。
5. **ASPM / APST**：`.config` 的 `PCIEASPM_DEFAULT=y` + NVMe APST（`core.c:2958`）在部分盘上会引起超时；出问题时先用 bootargs `pcie_aspm=off`、`nvme_core.default_ps_max_latency_us=0` 隔离。
6. **J12 实焊/卡型**：需实板确认 J12 焊接、插的是 M.2 M-key NVMe（不是 SATA M.2 或空槽）；M.2 E-key（J19）的 `pcie2x1` 仍按参考内核 disabled，不在本次范围。
7. **rootfs 仍在 eMMC**：NVMe 作为数据盘不影响启动；若要 NVMe 启动，需要 U-Boot 侧 NVMe 支持，后续另做。

---

## 7. 相关文件索引

| 文件 | 说明 |
|---|---|
| `kernel-7.3.8/drivers/nvme/host/pci.c` | NVMe PCI 传输驱动（`nvme_probe:3763`、`nvme_pci_enable:3209`、`nvme_setup_io_queues:2960`、`nvme_id_table:4309`、`nvme_driver:4314`） |
| `kernel-7.3.8/drivers/nvme/host/core.c` | NVMe 核心（`nvme_init_ctrl_finish:3792`、`nvme_init_identify:3645`、`nvme_scan_work:4669`、`nvme_alloc_ns:4277`、`nvme_start_ctrl:5154`） |
| `kernel-7.3.8/drivers/nvme/host/Kconfig:5-15` | `BLK_DEV_NVME` 依赖 `PCI && BLOCK`，select `NVME_CORE` |
| `kernel-7.3.8/arch/arm64/configs/rk3568_minimal_defconfig` | 已追加 `CONFIG_BLK_DEV_NVME=y`（§2） |
| `kernel-7.3.8/.config:1206-1213` | 当前生成配置已同步 `NVME_CORE=y` + `BLK_DEV_NVME=y` |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568.dtsi:206-256` | `pcie3x2` 节点（domain 2 / bus 0x20 / `msi-map` / `phys=<&pcie30phy>`） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 板级 `&pcie3x2`（`reset-gpios` / `vpcie3v3-supply`）与 `vcc3v3_pcie` |
| `kernel-7.3.8/doc/pcie驱动移植/readme.md` | PCIe 移植记录（前置；§6 风险、§9 调用链） |
| `~/ztl/kernel-zhengdianyuanzi/.config:1675-1676` | 参考内核 NVMe 配置（`NVME_CORE=y`、`BLK_DEV_NVME=y`、无 MULTIPATH） |

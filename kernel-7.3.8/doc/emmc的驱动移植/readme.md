# kernel-7.3.8 eMMC 驱动移植记录

> 目标：让**主线 Linux 7.3.8** 在 RK3568（实板 ztl-YM568，当前用 `rk3568-evb1-v10` 占位 DTS）上
> 通过 eMMC 启动并挂载 rootfs。结果：**已成功进系统**（2026-12-26 上板验证）。
> 驱动源码 `drivers/mmc/host/sdhci-of-dwcmshc.c` **一字未改**，全部改动集中在 defconfig、板级 DTS、DTS 裁剪和打包脚本。

---

## 0. 最终状态

| 项 | 值 |
|---|---|
| 内核树 | `kernel-7.3.8/`（主线 vanilla 7.3.8） |
| defconfig | `arch/arm64/configs/rk3568_minimal_defconfig`（21 行，见 §3） |
| 设备树 | `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`（EVB1 占位，改了 `chosen/bootargs` 与 `&sdhci`） |
| eMMC 驱动 | `drivers/mmc/host/sdhci-of-dwcmshc.c` **原版未改**，匹配 `rockchip,rk3568-dwcmshc` |
| 编译命令 | `./build.sh k738`（`./build.sh kernel-7.3.8`） |
| 打包命令 | `./build.sh updateimg-linux` → `output/linux-updateimg/update.img`（归档 `output/linux-7.3.8/update.img`） |
| 板上实测 | `Linux version 7.3.8 ... #3 SMP PREEMPT Sat Dec 26 14:23:10 CST 2026`，rootfs 挂载成功进入系统 |

---

## 1. 硬件核对结论（原理图 `ATOMPI-CA1_V1.1.1.pdf` vs DTS）

对照第 3 页（eMMC 电路）、第 7 页（RK3568 VCCIO2 引脚）、第 8 页（FLASH_VOL_SEL）、第 20 页（SPI Flash 侧）。
引脚明细表另存：`~/ztl/原理图/引脚表/emmc的配置引脚.xlsx`（4 sheet：eMMC 配置引脚 / 电源与 IO 配置 / DTS 与驱动配置 / 来源与注意）。

### 1.1 信号线 12 根：与 `rk3568-pinctrl.dtsi:422-471` 逐线一致（未改 pinctrl）

| 原理图网络 | SoC 引脚 | DTS pinctrl 组 | 复用 / 上下拉 |
|---|---|---|---|
| `eMMC_D0~D3/FLASH_D0~D3` | GPIO1_B4~B7 | `emmc_bus8` | func1，`pcfg_pull_up_drv_level_2` |
| `eMMC_D4~D7/FLASH_D4~D7` | GPIO1_C0~C3 | `emmc_bus8` | func1，`pcfg_pull_up_drv_level_2` |
| `eMMC_CMD/FLASH_WRn` | GPIO1_C4 | `emmc_cmd` | func1，`pcfg_pull_up_drv_level_2` |
| `eMMC_CLKOUT/FLASH_DQS` | GPIO1_C5 | `emmc_clk` | func1，`pcfg_pull_up_drv_level_2` |
| `eMMC_DATA_STROBE/FLASH_CLE` | GPIO1_C6 | `emmc_datastrobe` | func1，`pcfg_pull_none` |
| `eMMC_RSTn/FSPI_D2/FLASH_WPn` | GPIO1_C7 | `emmc_rstnout` | func1，`pcfg_pull_none`（在 dtsi 中带 `/omit-if-no-ref/`，未引用则不生成节点） |

### 1.2 供电与复位

- `FLASH_VOL_SEL`(GPIO0_A7) 经 R40 10K 上拉 PMUIO1(3.3V)，默认 Logic=H → `VCCIO2 = 1.8V`，经 R32 与 Q1/Q2 电平选择产生 `VCCIO_FLASH` 供 eMMC VCC/VCCQ。DTS 的 `&pmu_io_domains` 里 `vccio2-supply = <&vcc_1v8>`（`rk3568-evb1-v10.dts:622-633`）与此吻合，**未改**。
- SoC 侧 `mmc@fe310000` 节点在 `rk356x-base.dtsi:1101`（`compatible = "rockchip,rk3568-dwcmshc"`，5 路时钟，`status = "disabled"`，**无 `resets`**）；5.10 BSP 的对应节点多 5 路 `resets = <&cru SRST_C_EMMC ...>` 且 `compatible` 多 `"rockchip,dwcmshc-sdhci"`。主线驱动只按 `"rockchip,rk3568-dwcmshc"` 匹配，**未改 SoC dtsi**。
- **复位（R3 = 0R DNP，Page 3）**：SoC `eMMC_RSTn` 与 eMMC 侧 `RSTn` 之间串的 R3 默认不焊，eMMC `RSTn` 由 R7 10K + C9 2.2uF 上拉延时释放。所以 DTS **没有**加 `&emmc_rstnout` 到 `pinctrl-0`、也没写 `reset-gpios`——与硬件一致。
  - 注意别混淆：Page 20 还有 `R253 = 0R DNP`，那是 SPI Flash 的 `FSPI_D2/WPn` 侧，不是 eMMC 复位。
  - 只有实板把 R3 焊上 0R 后，才需要把 `&emmc_rstnout` 加进 `pinctrl-0` 并补 `reset-gpios = <&gpio1 RK_PC7 GPIO_ACTIVE_LOW>`。
- `VCCIO_FLASH` 硬件默认常开 1.8V，不靠内核"上电"。内核侧做到的是：打开 I2C/RK8XX/RK808 驱动让 `vcc_1v8` 这个 regulator 注册，使 `io-domain.c` 的 `devm_regulator_get_optional()` 不再返回 `-ENODEV`，从而真正去写 `RK3568_PMU_GRF_IO_VSEL2` 选择位（上板日志已见 `vcca1v8_image: Bringing ... into 1800000-1800000uV`、`io-domain: OK`）。

---

## 2. 改动总览

| 文件 | 改动 | 说明 |
|---|---|---|
| `arch/arm64/configs/rk3568_minimal_defconfig` | 改 | 补 MMC 链 + EXT4 + I2C/RK8XX/RK808 regulator（§3） |
| `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 改 | ① `chosen/bootargs` 加启动参数；② `&sdhci` 补属性；③ 删尾部重复 `&sdhci` 块与旧注释块（§4） |
| `arch/arm64/boot/dts/rockchip/rk356x-base.dtsi` | 未改 | `sdhci: mmc@fe310000` 原样（无 resets 可用） |
| `arch/arm64/boot/dts/rockchip/rk3568-pinctrl.dtsi` | 未改 | `emmc_bus8/clk/cmd/datastrobe/rstnout` 原样，与原理图一致 |
| `drivers/mmc/host/sdhci-of-dwcmshc.c` | **未改** | 主线原版，RK3568 pdata/ops 已内置（§5） |
| `arch/arm64/boot/dts` 全树 | 裁剪 | 删未用芯片/板级 dts（§6），备份在 `~/ztl/backup/` |
| `device/rockchip/common/scripts/build.sh`（+ `.build_defaults/ztl_build.sh`） | 改 | 打包链：`boot` 分区名、`resource` 分区、`boot_linux→boot`（§7） |
| `~/ztl/原理图/引脚表/emmc的配置引脚.xlsx` | 新增 | 原理图→引脚→DTS 对照表 |
| `~/ztl/kernel-7.3.8/doc/emmc的驱动移植/readme.md` | 新增 | 本文档 |

---

## 3. 配置：`rk3568_minimal_defconfig`

原文件仅 `mkimg` 生成的十几行最小项；经 `./build.sh kernel-config-7.3`（`rk3568_minimal_defconfig` → `menuconfig` → `savedefconfig` 回写）后，手工补齐下面这些。**当前文件全文 21 行：**

```make
CONFIG_LOG_BUF_SHIFT=18
CONFIG_KALLSYMS_ALL=y
CONFIG_ARCH_ROCKCHIP=y
# CONFIG_IOSCHED_BFQ is not set
CONFIG_SERIAL_8250=y
CONFIG_SERIAL_8250_CONSOLE=y
CONFIG_SERIAL_8250_DW=y
CONFIG_SERIAL_OF_PLATFORM=y
CONFIG_I2C=y
CONFIG_I2C_RK3X=y
CONFIG_MFD_RK8XX_I2C=y
CONFIG_REGULATOR=y
CONFIG_REGULATOR_FIXED_VOLTAGE=y
CONFIG_REGULATOR_RK808=y
CONFIG_MMC=y
CONFIG_MMC_SDHCI=y
CONFIG_MMC_SDHCI_PLTFM=y
CONFIG_MMC_SDHCI_OF_DWCMSHC=y
CONFIG_EXT4_FS=y
CONFIG_PRINTK_TIME=y
CONFIG_DEBUG_KERNEL=y
```

（说明：上面即全文 21 行；`CONFIG_MMC_BLOCK`、`CONFIG_MMC_CQHCI`、`CONFIG_MFD_RK8XX` 是 `select` 出来的，
`.config` 中已自动展开为 `=y`，不需要手写。当前值可在 `menuconfig` 的
Device Drivers → MMC/SD/SDIO card support 及其下 host controller drivers 里核对。）

各新增项作用：

| 配置 | 作用 |
|---|---|
| `CONFIG_MMC`、`MMC_BLOCK`(select) | MMC 子系统 + 块设备层，生成 `/dev/mmcblk0`、`/dev/mmcblk0pN` |
| `CONFIG_MMC_SDHCI` | SDHCI 核心 |
| `CONFIG_MMC_SDHCI_PLTFM` | SDHCI platform 总线宿主 |
| `CONFIG_MMC_SDHCI_OF_DWCMSHC` | RK3568 的 Synopsys DWC MSHC 宿主驱动（`Kconfig:241`，会 `select MMC_CQHCI`） |
| `CONFIG_EXT4_FS` | 挂载 ext4 rootfs / 分区 |
| `CONFIG_I2C`、`CONFIG_I2C_RK3X` | RK3568 I2C 控制器（主线是 `i2c-rk3x`） |
| `CONFIG_MFD_RK8XX_I2C`、`CONFIG_REGULATOR_RK808`、`CONFIG_REGULATOR_FIXED_VOLTAGE`、`CONFIG_REGULATOR` | RK809 PMIC 的 regulator 驱动，使 `vcc_1v8`/`vcca1v8_image` 等注册，`&pmu_io_domains` 的 `vccio2-supply` 才生效（§1.2） |

> 另外：`CONFIG_MODULES` 未开，所以驱动全部 built-in，不涉及模块加载。

---

## 4. DTS 改动：`rk3568-evb1-v10.dts`

### 4.1 `chosen/bootargs`（新增，原只有 `stdout-path`）

改前：
```dts
chosen: chosen {
	stdout-path = "serial2:1500000n8";
};
```

改后（现文件 34–37 行）：
```dts
chosen: chosen {
	bootargs = "earlycon=uart8250,mmio32,0xfe660000 console=ttyS2,1500000n8 root=PARTUUID=614e0000-0000 rw rootwait";
	stdout-path = "serial2:1500000n8";
};
```

为什么必须有它（第二次上板 panic 的根因）：
- 这份 `uboot.img`（OH 2017.09）`bootcmd=boot_android ...;boot_fit;...`，走 `boot_fit` 时 `bootargs` 仅由
  **环境变量 + FDT `/chosen/bootargs`** 合成（`u-boot/arch/arm/mach-rockchip/board.c` 的 `board_fdt_chosen_bootargs`）；
  GPT 模式**不读** `parameter.txt` 的 CMDLINE（`disk/part_rkparm.c` 的 CMDLINE 解析只用于旧 rkparm 分区）。
- 原 `chosen` 只有 `stdout-path` → 内核 cmdline 为空 → 日志无 `Kernel command line:`，0.25s 就 `VFS: Cannot open root device ""` / `Unable to mount root fs on unknown-block(0,0)`。
- 参考原版 `~/backup/ztl` 的 `kernel-5.10/.../rk3568-linux.dtsi:15`：`bootargs = "earlycon=uart8250,mmio32,0xfe660000 console=ttyFIQ0 root=PARTUUID=614e0000-0000 rw rootwait"`。本树没启 fiq-debugger，串口就是 `ttyS2`，故写 `console=ttyS2,1500000n8`。
- `root=PARTUUID=614e0000-0000` 是 Rockchip 约定的占位前缀；U-Boot 的 A/B 逻辑（`common/android_ab.c` `env_update_filter(...,"root=")` + `ab_update_root_uuid()`）会把它替换为 GPT 中 `system` 分区的实际 UUID（本包是 `614e0000-0000-4b53-8000-1d28000054a9`，即 buildroot rootfs 所在分区）。

### 4.2 `&sdhci` 板级节点（现文件 644–655 行）

改前（原版只有 4 个属性）：
```dts
&sdhci {
	bus-width = <8>;
	max-frequency = <200000000>;
	non-removable;
	pinctrl-names = "default";
	pinctrl-0 = <&emmc_bus8 &emmc_clk &emmc_cmd &emmc_datastrobe>;
	status = "okay";
};
```

改后：
```dts
&sdhci {
	bus-width = <8>;
	max-frequency = <200000000>;
	no-sd;
	no-sdio;
	non-removable;
	disable-wp;
	full-pwr-cycle-in-suspend;
	pinctrl-names = "default";
	pinctrl-0 = <&emmc_bus8 &emmc_clk &emmc_cmd &emmc_datastrobe>;
	status = "okay";
};
```

新增属性来源与含义（照 5.10 BSP `rk3568-evb.dtsi:1689-1697` 的验证写法补）：
- `no-sd;` `no-sdio;`：该控制器只接 eMMC，跳过 SD/SDIO 初始化流程（RK3568 的 sdhci 还可复用给 SD，本板不是）。
- `disable-wp;`：eMMC 无写保护脚。
- `full-pwr-cycle-in-suspend;`：suspend/resume 时执行完整上下电周期（厂商参考同款）。

未加的属性：
- `vmmc-supply` / `vqmmc-supply`：EVB1 与实板的 eMMC 供电均硬件常开（§1.2），当前能启动；严格做电源管理时才需要补。
- `reset-gpios`、`&emmc_rstnout`：R3 DNP，不焊就没有硬件复位通路（§1.2）。
- `rockchip,txclk-tapnum`：驱动支持，属 HS200/HS400 tuning 参数，只有出现 tuning 报错才需要调。

### 4.3 清理重复与注释块

- 原文件 `&sdhci` 出现过两处有效块（643–650 行与 753–760 行，内容相同）；已删除文件尾那处重复。
- 644–651 行原有一段被 `/* ... */` 注释掉的旧 `&sdhci` 块，也已删除，避免以后改一处漏一处。
- 现在全文件 `&sdhci` 只出现 2 次：第 22 行 `mmc1 = &sdhci;`（aliases）与第 644 行唯一有效节点。文件 759 行，LF 行尾。

### 4.4 明确未改的 DTS 部分

- `rk3568-pinctrl.dtsi:422-471` 的 emmc 引脚组（与原理图 12 线一致）
- `rk356x-base.dtsi:1101` 的 `sdhci: mmc@fe310000`
- `rk3568-evb1-v10.dts:622-633` 的 `&pmu_io_domains`（`vccio2-supply = <&vcc_1v8>` 已对）
- `aliases` 的 `mmc1 = &sdhci`（SD 是 `mmc0 = &sdmmc0`，别被 5.10 的 `mmc0=&sdhci` 带偏）

---

## 5. 驱动源码：未改，仅定位

`drivers/mmc/host/sdhci-of-dwcmshc.c`（81855 B，主线原版，mtime 12-06）已内置 RK3568 支持：

| 位置 | 内容 |
|---|---|
| `:2126` `sdhci_dwcmshc_rk3568_pdata` | RK3568 的 quirks（`CAP_CLOCK_BASE_BROKEN`、`BROKEN_TIMEOUT_VAL`、`PRESET_VALUE_BROKEN`、`CLOCK_DIV_ZERO_BROKEN`）、init/postinit、cqhci ops |
| `:909` `dwcmshc_rk35xx_init` | 读 `rockchip,txclk-tapnum`、取 optional reset |
| `:945` `dwcmshc_rk35xx_postinit` | `f_max <= 52MHz` 时自动关 HS200/HS400 |
| `:752` `dwcmshc_rk3568_set_clock` | RK3568 时钟设置 |
| `:2035` `sdhci_dwcmshc_rk35xx_ops` / `:2117` `rk35xx_cqhci_ops` | 宿主 ops / CQHCI（command queue） |
| `:2349` 匹配表 | `"rockchip,rk3568-dwcmshc"` |
| `cd drivers/mmc/host && grep -n DWCMSHC Makefile Kconfig` | `Makefile:92` 编译项、`Kconfig:241`（`select MMC_CQHCI`） |

与 5.10 BSP（`kernel-zhengdianyuanzi`，23253 B）的差异（若要调 tuning 再参考）：
- 5.10 的 `rk3568_drvdata` 带 `RK_PLATFROM`、`RK_RXCLK_NO_INVERTER` 及 `hs200_tx_tap=16 / hs400_tx_tap=8 / hs400_cmd_tap=8 / hs400_strbin_tap=4 / ddr50_strbin_delay_num=16`，且 `rk35xx_sdhci_reset` 联动 5 路复位；
- 7.3.8 没有完全等价的 tap 调校，但支持 DT 属性 `rockchip,txclk-tapnum`。**若出现 tuning 失败 / `error -110`：先把 `max-frequency` 降为 `<100000000>`（或 `<52000000>`）验证能识别，再尝试 `rockchip,txclk-tapnum`，最后才考虑移植 5.10 参数。**

本次未改驱动文件的任何一行。

---

## 6. 设备树裁剪（删除未用 dts）

为减少无关平台干扰，只保留本板 `rk3568-evb1-v10` 依赖链：

保留（`arch/arm64/boot/dts/` 下）：
- `Makefile`（仅 `subdir-y += rockchip`）
- `rockchip/Makefile`（仅 `dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3568-evb1-v10.dtb`）
- `rockchip/rk3568-evb1-v10.dts` / `.dtb`
- `rockchip/rk3568.dtsi`、`rk356x-base.dtsi`、`rk3568-pinctrl.dtsi`、`rockchip-pinconf.dtsi`
- 该 dtb 的隐藏增量文件（`.rk3568-evb1-v10.dtb.*` 等）

删除：
- `arch/arm64/boot/dts` 下其余 3343 个文件（~28MB，含其他厂商/其他 board dts 及 `rk8xx.h`）
- 其他 `arch/*/boot/dts` 下 3604 个文件（~22MB）

备份（完整可还原）：
- `~/ztl/backup/kernel-7.3.8-arch-arm64-boot-dts-full-20261226.tar.gz`（4.72MB，3356 entries）
- `~/ztl/backup/kernel-7.3.8-other-arch-dts-20261226.tar.gz`（3.72MB，3605 entries）

WSL 悬空软链说明：Windows 侧 SMB 删除对悬空符号链接/空目录会失败，WSL 内执行即可清干净（不影响编译）：
```bash
cd ~/ztl/kernel-7.3.8
find arch/arm64/boot/dts -type l -delete
find arch/arm64/boot/dts -type d -empty -delete
```

---

## 7. 打包与启动链改动（`build.sh`）

eMMC 驱动通了之后，还卡过几道打包/启动的关，一并记下（改动在 `device/rockchip/common/scripts/build.sh`，已同步备份到 `.build_defaults/ztl_build.sh`，两份 LF、`bash -n` 通过）。

### 7.1 `ztl_build_linux_updateimg`（主命令 `updateimg-linux`，别名 `linux-updateimg` / `kernel738-updateimg` / `k738-updateimg` / `linux738-updateimg` / `7.3-updateimg` / `主线内核updateimg`）

- `kernel-7.3.8/boot.img`（FIT，14.8MB，内含 `Image + rk3568-evb1-v10.dtb + resource.img`，无 ramdisk）放入 **`boot` 分区**；
- `parameter.txt`：把 OH 原表的 `(boot_linux:bootable)` 改为 `(boot:bootable)`、`uuid:boot_linux=` 改为 `uuid:boot=`；
- 新增 **`resource` 分区** ← `kernel-7.3.8/resource.img`（含 `rk-kernel.dtb`），因为 7.3.8 FIT 无 `fdt` 节点，U-Boot 需从 resource 分区取 DTB；
- buildroot `rootfs.img` 放 `system` 分区，CMD LINE 追加 `root=PARTUUID=<system uuid> rw rootwait`（双保险，实际由 chosen bootargs + U-Boot A/B UUID 补全生效）；
- 跳过 package-file 里 `uboot` 重复行，修正 `ztl_sdk_root` 缓存（此前打包时 `cd` 后相对路径被算成 `/home`）；
- 支持 `ZTL_BOOT_IMG=<boot.img>`、`ZTL_ROOTFS_IMG=<rootfs.img>` 覆盖；`all-updateimg` 一次产出四套，产物归档 `output/{android17,openharmony,linux-7.3.8,openwrt}/`。

### 7.2 启动链上踩过的两个现象与定位

1. `Can't find part: boot` / `Android image load failed` / `FIT: No boot partition` / `FIT: No fit blob`：
   U-Boot 的 `boot_android` 与 `boot_fit`（`arch/arm/mach-rockchip/fit.c:145` `PART_BOOT "boot"`）只认名为 `boot` 的分区，Linux 包原先沿用 OH 的 `boot_linux` 分区名，故找不到。改 §7.1 后解决。
   同时那段日志里 `MMC0: HS200, 200Mhz`、`Found DTB in resource part`、`DTB: rk-kernel.dtb`、`HASH(c): OK` 已经证明 **eMMC 硬件、引脚、VCCIO_FLASH(1.8V) 均正常**；`Card did not respond to voltage select`、`Failed to mount ext2`、`ethernet TIMEOUT` 只是 fallback 链连带失败。
2. 内核起来了但 `Kernel command line` 为空、`VFS: Cannot open root device ""`：见 §4.1，靠 `chosen/bootargs` 解决。

### 7.3 本次成功上板日志关键行（实测）

U-Boot 阶段：
```
MMC0: HS200, 200Mhz
Found DTB in resource part
DTB: rk-kernel.dtb
PMIC:  RK8090 ...
io-domain: OK
```
内核阶段：
```
[    0.000000] Linux version 7.3.8 ... #3 SMP PREEMPT Sat Dec 26 14:23:10 CST 2026
[    0.000000] Machine model: Rockchip RK3568 EVB1 DDR4 V10 Board
[    0.119737] printk: console [ttyS2] enabled
[    0.164244] mmc1: SDHCI controller on fe310000.mmc [fe310000.mmc] using ADMA
[    0.205675] vdda0v9_image: Bringing 600000uV into 900000-900000uV
[    0.237338] vcca1v8_image: Bringing 600000uV into 1800000-1800000uV
```
随后 rootfs 挂载成功，**进入系统**（用户 15:50 确认）。

---

## 8. 复现 / 重新编译步骤

```bash
cd ~/ztl
./build.sh k738              # 编 7.3.8：Image + dtb + resource.img + boot.img
./build.sh updateimg-linux   # 打成 output/linux-updateimg/update.img（归档 output/linux-7.3.8/update.img）
# 烧录 output/linux-7.3.8/update.img（或单独烧 boot/resource 分区）
```

改 `defconfig` 用：`./build.sh kernel-config-7.3`（打开 menuconfig，退出保存后自动 `savedefconfig` 回写 `rk3568_minimal_defconfig`）。

验证：
```bash
# U-Boot 串口应见：MMC0: HS200, 200Mhz / Found DTB in resource part / DTB: rk-kernel.dtb
# 内核串口应见：Linux version 7.3.8 ... #N ...  /  mmc1: SDHCI controller on fe310000.mmc ... using ADMA
# 以及 Kernel command line: 含 root=PARTUUID=... rw rootwait
```

---

## 9. 未做 / 后续项

- [ ] **实板专属 DTS**：现仍用 `rk3568-evb1-v10`（含 RK809+TCS4525 触摸 GT1151、双 RGMII 网口、HDMI/DSI 显示等 EVB1 接线）。做时新建 `ztl-YM568` dts，同步改 `arch/arm64/boot/dts/rockchip/Makefile` 与 `.rk-kernel.conf` 的 `RK_KERNEL_DTS_NAME`，并把 `chosen/bootargs` 的 `console=ttyS2,1500000n8` 等一并带过去。
- [ ] `&sdhci` 的 `vmmc-supply` / `vqmmc-supply` 未声明（当前硬件常开可用；做 suspend/电源管理时补，并确认 PMIC 供电来源）。
- [ ] `emmc_rstnout` / `reset-gpios` 未启用（R3 DNP；焊 R3 后再加）。
- [ ] HS200/HS400 tuning 兜底：若异常先降 `max-frequency` 到 100M/52M，再试 `rockchip,txclk-tapnum`，最后参考 5.10 的 DLL tap 参数。
- [ ] `~/ztl/gitee_upload_all.sh` 等 Gitee 脚本与远端仓库已弃用（配额/验证问题），不影响 eMMC。

---

## 10. 相关文件索引

| 文件 | 说明 |
|---|---|
| `kernel-7.3.8/arch/arm64/configs/rk3568_minimal_defconfig` | eMMC 所需配置（§3） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 板级 DTS（chosen bootargs + &sdhci，§4） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk3568-pinctrl.dtsi:422-471` | emmc 引脚组（未改，与原理图对照） |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk356x-base.dtsi:1101` | SoC eMMC 控制器节点（未改） |
| `kernel-7.3.8/drivers/mmc/host/sdhci-of-dwcmshc.c` | DWC MSHC 驱动（未改；关键行见 §5） |
| `kernel-7.3.8/doc/最简系统构建/readme.md` | 7.3.8 最小系统构建记录（编译环境、多树共存、mk-kernel 等） |
| `~/ztl/原理图/引脚表/emmc的配置引脚.xlsx` | 原理图 → 引脚 → DTS 对照表 |
| `~/ztl/backup/kernel-7.3.8-*.tar.gz` | 裁剪掉的 dts 全量备份 |
| `~/ztl/device/rockchip/common/scripts/build.sh` | 打包脚本（§7） |
| `~/ztl/output/linux-7.3.8/update.img` | 可烧录 Linux 7.3.8 镜像 |

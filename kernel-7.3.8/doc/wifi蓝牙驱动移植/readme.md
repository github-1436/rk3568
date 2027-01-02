# 最终方案：Realtek RTL8852BE（WiFi = PCIe x1 + 蓝牙 = USB），2027-01-02 实板验证通过

> **状态：✅ 已调通并完整实测**（内核 7.3.8 `g2c6b838b75bb-dirty` #51，DTS `rk3568-evb1-v10.dts`，镜像 `update_rtl8852be_v2.img`，md5 `52f7447d731019c8f1bc0dcb99588908`）。
>
> 历史说明：下方「RTL8821AE 方案」和「§0~§10 AP6398S/bcmdhd/SDIO 方案」都是排查过程记录，**均已废弃**，勿再照做。模块最终确认为 **BL-M8852BP4 / Realtek RTL8852BE**（依据旧内核调试记录 `RK3568_Y568_RTL8852BE_WIFI蓝牙调试修改总结.md`）。

## 1. 硬件与驱动结论

| 项 | 结论 |
|---|---|
| 模块 | BL-M8852BP4 / **RTL8852BE**，M.2 E-key（J19） |
| WiFi | PCIe x1，`10ec:b852`，主线内核树内驱动 **`rtw89_8852be`**（`CONFIG_RTW89=y` + `CONFIG_RTW89_8852BE=y`） |
| 蓝牙 | **USB HCI**，`0bda:b85b`，`btusb` + `btrtl`（`CONFIG_BT_HCIBTUSB=y`），**不是 UART8**，也不是 SDIO |
| 模块供电 | `WIFI_PWREN_H = GPIO3_A2`（高有效）→ U32 MT9700 → `VCC3V3_WIFI`；`startup-delay-us = <200000>`，`vin-supply = <&vcc3v3_pcie>`，`regulator-always-on` |
| Radio 使能 | `W_DISABLE1# = GPIO0_C0`（WiFi）、`W_DISABLE2# = GPIO0_C1`（蓝牙/radio），**高电平使能**；DTS 用 gpio-hog `output-high` 常开 |
| PCIe 侧带 | `CLKREQ# = GPIO1_B0`、`PEWAKE# = GPIO1_B1` 走 pinctrl func4；**`PERST# = GPIO1_B2` 必须当普通 GPIO 做 `reset-gpios`**（pinctrl 设 `RK_FUNC_GPIO`） |
| 关键根因 | 之前按 RTL8821AE 配成 `pcie20m2_pins` 全 func4 且无 `reset-gpios`，pcie2x1 一访问 DBI 就 RCU stall；改成 vendor 的「PERST# GPIO reset」后 pcie2x1 正常枚举 10ec:b852，且 3x2 NVMe 不受影响 |

## 2. DTS 改动（`arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`）

```dts
/* pcie2x1 = J19 E-key WiFi，PERST# 走 GPIO reset */
&pcie2x1 {
	pinctrl-names = "default";
	pinctrl-0 = <&pcie20_wifi_clkreq_wake &pcie20_wifi_perst_gpio>;
	reset-gpios = <&gpio1 RK_PB2 GPIO_ACTIVE_HIGH>;
	vpcie3v3-supply = <&vcc3v3_wifi>;
	status = "okay";
};
&combphy2 { status = "okay"; };   /* 与 sata2 共用，sata2 保持 disabled */
&sata2    { status = "disabled"; };
&sdmmc2   { status = "disabled"; };  /* 模块不走 SDIO */
&wireless_bluetooth { status = "disabled"; };
&uart8 { status = "disabled"; };     /* 蓝牙不走 UART */

&pinctrl {
	pcie20_wifi_clkreq_wake: pcie20-wifi-clkreq-wake {
		rockchip,pins = <1 RK_PB0 4 &pcfg_pull_none>,
				<1 RK_PB1 4 &pcfg_pull_none>;
	};
	pcie20_wifi_perst_gpio: pcie20-wifi-perst-gpio {
		rockchip,pins = <1 RK_PB2 RK_FUNC_GPIO &pcfg_pull_none>;
	};
};

/* W_DISABLE1/2 常高使能；蓝牙对应 GPIO0_C1 */
&gpio0 {
	gpio-hog {
		gpio-hog;
		gpios = <RK_PC0 GPIO_ACTIVE_HIGH>, <RK_PC1 GPIO_ACTIVE_HIGH>;
		output-high;
		line-name = "wifi-disable";
	};
};

vcc3v3_wifi: regulator-vcc3v3-wifi {
	compatible = "regulator-fixed";
	regulator-name = "vcc3v3_wifi";
	gpio = <&gpio3 RK_PA2 GPIO_ACTIVE_HIGH>;
	enable-active-high;
	startup-delay-us = <200000>;
	vin-supply = <&vcc3v3_pcie>;
	regulator-always-on;
	status = "okay";
};

/* 蓝牙走 USB Host：USB2 PHY + EHCI/OHCI/XHCI 全部 okay */
&usb2phy0 { status = "okay"; };
&usb2phy0_host { phy-supply = <&vcc5v0_usb_host>; status = "okay"; };
&usb_host0_ehci { status = "okay"; };
&usb_host0_ohci { status = "okay"; };
&usb_host0_xhci { extcon = <&usb2phy0>; status = "okay"; };
&usb_host1_ehci { status = "okay"; };
&usb_host1_ohci { status = "okay"; };
&usb_host1_xhci { status = "okay"; };
&usb2phy1 { status = "okay"; };
```

## 3. defconfig 改动（`rk3568_minimal_defconfig`）

```text
CONFIG_RTW89=y
CONFIG_RTW89_8852BE=y

CONFIG_BT=y
CONFIG_BT_BREDR=y
CONFIG_BT_LE=y
CONFIG_BT_RFCOMM=y
CONFIG_BT_HIDP=y
CONFIG_BT_HCIBTUSB=y

CONFIG_USB=y
CONFIG_USB_DWC3=y
CONFIG_USB_DWC3_HOST=y
CONFIG_USB_XHCI_HCD=y
CONFIG_USB_XHCI_PLATFORM=y
CONFIG_USB_EHCI_HCD=y
CONFIG_USB_EHCI_HCD_PLATFORM=y
CONFIG_USB_OHCI_HCD=y
CONFIG_USB_OHCI_HCD_PLATFORM=y
CONFIG_EXTCON=y                      # 关键！见下
CONFIG_PHY_ROCKCHIP_INNO_USB2=y
```

**USB Host 的两个坑**：
1. `PHY_ROCKCHIP_INNO_USB2` 在 Kconfig 里 `depends on EXTCON`。`CONFIG_EXTCON` 没开时该符号被静默丢弃，`usb2phy` 不 probe → 所有 USB Host 不 probe → `lsusb` 为空。必须显式加 `CONFIG_EXTCON=y`。
2. `rtw89` 是内建驱动，pcie2x1 在约 1.4s 就 probe，而 rootfs（eMMC ext4）到约 2.6s 才挂载，导致开机首次 `request_firmware("rtw89/rtw8852b_fw-2.bin")` 返回 `-ENOENT`（probe -22），之后驱动核心不会重试。解决见 §4 的 `S45wifibt`。

## 4. 固件与启动脚本（buildroot overlay）

- `fs-overlay/usr/lib/firmware/rtw89/rtw8852b_fw{,-1,-2}.bin`（来自 Ubuntu `linux-firmware-realtek` 包，zstd 解压）
- `fs-overlay/usr/lib/firmware/rtl_bt/rtl8852bu_{fw,config}.bin`
- `fs-overlay/etc/init.d/S45wifibt` 重写：删掉旧 Broadcom UART `brcm_patchram_plus1` 逻辑；rootfs 挂载后若 `0000:01:00.0` 未绑定，就向 `/sys/bus/pci/drivers/rtw89_8852be/bind` 写一次设备号，让 rtw89 重新 probe 并正常加载固件：

```sh
DEV=0000:01:00.0
DRV=/sys/bus/pci/drivers/rtw89_8852be
if [ -d "$DRV" ] && [ -e "/sys/bus/pci/devices/$DEV" ] && [ ! -e "$DRV/$DEV" ]; then
	echo "$DEV" > "$DRV/bind"
fi
```

## 5. 实测结果（2027-01-02 19:35~19:50）

**WiFi**
- `lspci -nn`：`01:00.0 Class 0280: 10ec:b852`；`21:00.0 Class 0108: 10ec:5765`（pcie3x2 NVMe Gen3 x2 仍正常）
- `dmesg`：`rtw89_8852be 0000:01:00.0: loaded firmware rtw89/rtw8852b_fw-2.bin`，FW `0.29.29.15`，`rfkill hardware state changed to enable`，`wlp1s0: renamed from wlan0`
- `iw dev wlp1s0 scan trigger; sleep 8; iw dev wlp1s0 scan dump`：27 个 BSS / 29 条 SSID，2.4G + 5G，最强 **360WiFi-BEC730**（2447MHz，-50 dBm）
- 注意：`iw scan` 前台直接跑可能很久不返回，用 `scan trigger` + 等几秒 + `scan dump` 更稳

**蓝牙**
- `lsusb`：`Bus 003 Device 002: ID 0bda:b85b Realtek Bluetooth Radio`
- `hci0`：`UP RUNNING`，BD `94:ba:06:f6:85:bf`，HCI 5.2；`btrtl` 加载 `rtl8852bu_fw.bin` + `rtl8852bu_config.bin`，FW `0x42d34e04`
- `bluetoothctl --timeout 15 scan on`：发现手机 `bt`（94:08:C7:99:79:4C）等 10+ 设备
- `pair` → `Pairing successful`；`trust` → Trusted yes；`Connected: yes`；`l2ping -c 3` → **3 sent, 3 received, 0% loss**（49/168/68 ms）

**GPIO 实际状态**（`/sys/kernel/debug/gpio`）
- `gpio-2  regulator-vcc3v3-wif (GPIO3_A2) out hi`
- `gpio-16 wifi_disable1 (GPIO0_C0) out hi`
- `gpio-17 wifi_disable2 (GPIO0_C1) out hi`（蓝牙使能脚）
- `gpio-28 regulator-vcc3v3-pci out hi`、`gpio-27 regulator-vcc5v0-usb out hi`

## 6. 复现步骤

```sh
# 内核（改 dts/defconfig 后）
cd ~/ztl && ./build.sh k738
# rootfs（改 overlay / 固件后）
cd ~/ztl && make -C buildroot O=$PWD/buildroot/output/rockchip_rk3568
# 打包镜像
cd ~/ztl && ./build.sh updateimg-linux     # → output/linux-updateimg/update.img
```

## 7. 旧 AP6398S/AIC 兼容层清理（2027-01-02，commit `632b63441`）

RTL8852BE 方案走主线 rtw89（PCIe）+ btusb/btrtl（USB），原为 AP6398S/bcmdhd 移植准备的 vendor 兼容层已全部删除并回退：

- defconfig 去掉 `CONFIG_RFKILL_RK`（保留主线 `CONFIG_RFKILL=y`）
- `drivers/net/wireless/rockchip_wlan/`（16 个 vendor 驱动，约 227MB）整体删除；`drivers/net/wireless/Kconfig`、`Makefile` 里的 `WL_ROCKCHIP` 引用回退
- `net/rfkill/rfkill-wlan.c`、`rfkill-bt.c` 删除，`net/rfkill/Kconfig`、`Makefile` 的 `RFKILL_RK` 条目回退
- 兼容头文件 `include/linux/{of_gpio,rfkill-wlan,rfkill-bt,wakelock}.h`、`include/linux/rockchip/`、`include/linux/soc/rockchip/` 删除；`drivers/gpio/gpiolib-of.c` 回退（去掉本地 `enum of_gpio_flags` 与 `of_get_named_gpio_flags()` 导出）
- buildroot overlay/target 只保留 `rtw89/rtw8852b_fw*.bin` 与 `rtl_bt/rtl8852bu_{fw,config}.bin`
- 复核：重编内核 0 warning；`System.map` 仍有 1392 个 rtw89/rtw8852b 符号、0 个 rfkill_wlan/rfkill_bt/rockchip_wifi 符号；`CONFIG_EXTCON=y`、`CONFIG_PHY_ROCKCHIP_INNO_USB2=y`、`CONFIG_RTW89_8852BE=y` 不变

---

# kernel-7.3.8 WiFi / 蓝牙驱动移植记录（J19 M.2 E-key）

> 目标：把参考内核 `kernel-zhengdianyuanzi`（5.10 vendor）里的 WiFi/BT 驱动搬到**主线 Linux 7.3.8**
>（DTS `rk3568-evb1-v10.dts`，板子 ztl-YM568），在实板上调通 WiFi（wlan0）与蓝牙（hci0）。
>
> **⚠ 方案更正（2027-01-01 21:33）：WiFi 模块实为 Realtek RTL8821AE（PCIe x1），不是 AP6398S（SDIO）**。
> 当前生效方案已切换为内核树内 `rtlwifi/rtl8821ae` + `pcie2x1`；下方 §0~§10 中 AP6398S/bcmdhd/SDIO 的内容是上一版记录（留档备查，勿再照做）。
>
> **当前状态（2027-01-01 21:33）**：
> - defconfig：去掉 `CONFIG_WL_ROCKCHIP/BCMDHD*/AP6XXX`，改为 `CONFIG_RTL8821AE=y`（自动 select `RTLWIFI=y`、`RTLWIFI_PCI=y`、`RTLBTCOEXIST=y`）；`CONFIG_PCI=y`、`PCIE_ROCKCHIP_DW_HOST=y`、`PHY_ROCKCHIP_NANENG_COMBO_PHY=y` 原已具备。
> - DTS（`rk3568-evb1-v10.dts`）：`&pcie2x1` 改为 `okay` + `pinctrl-0=<&pcie20m2_pins>` + `vpcie3v3-supply=<&vcc3v3_wifi>`；新增 gpio-hog：`W_DISABLE1/2`(GPIO0_C0/C1) 输出低、`WL_REG_ON`(GPIO3_D5) 输出高；删除 `sdio_pwrseq`、`wireless_wlan` 节点，`&sdmmc2` 改 `disabled`；`wireless_bluetooth`/`uart8` 保留未动。
> - 固件：`rtl8821aefw.bin`(28984)、`rtl8821aefw_29.bin`(28348)、`rtl8821aefw_wowlan.bin`(19858) 取自 Debian `firmware-realtek_20261124-1_all.deb`（`/tmp/fw_rtl`），已拷入 `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/usr/lib/firmware/rtlwifi/`（板上 `/lib/firmware/rtlwifi/`）。
> - 构建：`./build.sh k738` 21:25 成功（0 error，`rtl8821ae` 10 个 `.o` 编入内建，`System.map` 141 个 rtl8821ae 符号，DTB 含 `wifi_disable1/2`、`wl_reg_on`、`pcie20m2-pins`）；`./build.sh rootfs` 21:29 成功（`rootfs.ext2` 21:29:07）；`./build.sh updateimg-linux` 21:31 成功 → `output/linux-updateimg/update.img` = **873,544,266 B**（md5 `2f2d1e8907fa781fb823271f542ad2d4`），已复制到 Windows 桌面 `update_rtl8821ae.img` 待烧录。
> - 待办：烧录后在板上验证 `lspci`（应见 `10ec:8821` RTL8821AE）、`dmesg | grep -i rtl`、`wlan0` 与扫描；BT 是否也是 Realtek/是否保留原 Broadcom 方案待确认。

---

## 更正说明：RTL8821AE（PCIe）方案改动清单（2027-01-01 21:27~21:33）

| 项 | 旧方案（AP6398S SDIO） | 新方案（RTL8821AE PCIe） |
|---|---|---|
| 驱动 | `rockchip_wlan/rkwifi/bcmdhd`（拷入并 6 轮适配） | 内核自带 `drivers/net/wireless/realtek/rtlwifi/rtl8821ae`，`CONFIG_RTL8821AE=y` |
| 总线 | `&sdmmc2` SDIO 4-bit + `sdio_pwrseq` + `wireless_wlan` | `&pcie2x1`（`pcie@fe260000`，`pcie20m2_pins`，`combphy2`） |
| 模块控制脚 | WL_REG_ON 由 sdio_pwrseq 控制；WIFI_PWREN=GPIO3_A2（vcc3v3_wifi） | 仍用 `vcc3v3_wifi`（GPIO3_A2 常开）；WL_REG_ON（GPIO3_D5）gpio-hog 常高；**W_DISABLE1/2（GPIO0_C0/C1，低有效且板上 10K 上拉）gpio-hog 拉低使能**；PCIe PERST#/CLKREQ#/PEWAKE#=GPIO1_B2/B0/B1 func4（`pcie20m2_pins`） |
| 固件 | `fw_bcmdhd.bin`/`nvram.txt`（rootfs 内已有，仍保留但不再使用） | `/lib/firmware/rtlwifi/rtl8821aefw{,_29,_wowlan}.bin` |
| 用户态 | `S45wifibt`（brcm_patchram 给 BT；WiFi 无需脚本） | WiFi 无需初始化脚本，内核 PCIe probe 自动加载固件；`wpa_supplicant`/`wpa_cli`/`wpa_passphrase`、`hciconfig` 等已在 rootfs |
| defconfig | `CONFIG_WL_ROCKCHIP/BCMDHD/BCMDHD_SDIO/AP6XXX` | 改为 `CONFIG_RTL8821AE=y`（`CONFIG_RFKILL/RFKILL_RK/CFG80211/MAC80211` 保留） |
| 验证入口 | `dmesg | grep -i bcmdhd` | `lspci -nn`、`dmesg | grep -iE "rtl|pcie"`、`ip link`、`wpa_cli -i wlan0 scan_results` |

> 说明：RTL8821AE 是单 WiFi 芯片（PCIe，无蓝牙）；原 AP6398S 的 `bcmdhd`/SDIO 固件和 `S45wifibt`（Broadcom `brcm_patchram_plus1`）仍留在树/rootfs 内未删，待确认蓝牙方案后再处理。

---

## 以下 §0~§10 为旧 AP6398S/bcmdhd（SDIO）方案记录（已废弃，留档）

## 0. 当前状态

| 项 | 当前值 | 说明 |
|---|---|---|
| 模块 | AP6398S（WiFi = BCM4359 1x1/2x2 802.11ac + BT = BCM4359） | M.2 E-key J19；参考 `wifi_chip_type="ap6398s"` |
| WiFi 总线 | SDIO 4-bit（SDMMC2 M0） | DTS `&sdmmc2` 已 okay |
| BT 总线 | UART8 M0（H4）+ PCM（I2S3_M0 经 U31 电平转换） | DTS `&uart8` 已 okay；BT 语音 PCM 未启用 I2S3 |
| 驱动来源 | `kernel-zhengdianyuanzi/drivers/net/wireless/rockchip_wlan/` 整目录（16 个子驱动，本板只用到 `rkwifi/bcmdhd`） | 已拷到 7.3.8 同路径 |
| 编译方式 | **内建 `=y`**：`CONFIG_WL_ROCKCHIP=y`、`CONFIG_BCMDHD=y`、`CONFIG_AP6XXX=y`、`CONFIG_BCMDHD_SDIO=y` → `bcmdhd.o` 进 `built-in.a`，不生成 `.ko` | bcmdhd Makefile 已改 3 处（§2.4） |
| 平台驱动 | `net/rfkill/rfkill-wlan.c` + `rfkill-bt.c`（`CONFIG_RFKILL_RK=y`） | 已拷入并做 7.3.8 编译适配 |
| defconfig | `arch/arm64/configs/rk3568_minimal_defconfig`（69→80 行） | 已改并生效：`.config` 里 `CONFIG_BCMDHD=y`、`CONFIG_BCMDHD_SDIO=y`、`CONFIG_AP6XXX=y`、`CONFIG_RFKILL_RK=y`、`CONFIG_BT_HCIUART_H4=y` 等均为 `=y`（`CONFIG_RTC_CLASS` 未开，故 rtc 走兼容封装，§10 第 6 轮） |
| DTS | `rk3568-evb1-v10.dts`（已加 `sdio_pwrseq`/`wireless_wlan`/`wireless_bluetooth`/`&sdmmc2`/`&uart8`/pinctrl；本轮补 `wifi_enable_h`、`vcc3v3_wifi` regulator） | 已改，且编出的 `rk3568-evb1-v10.dtb` 已含 `vcc3v3_wifi`/`uart8-gpios`/`uart8m0-rtsn`/`sdmmc2`/`wireless-wlan`/`wireless-bluetooth` 节点 |
| 编译 / 上板 | ✅ 编译通过（2027-01-01 19:44，第 6 轮）；❌ 尚未上板 | bcmdhd 内建已链进 `vmlinux`，见 §6.2、§10 |
| 固件 | WiFi：`fw_bcm4359c0_ag.bin`→`fw_bcmdhd.bin`、`nvram_ap6398s.txt`→`nvram.txt`；BT：`BCM4359C0.hcd` | ✅ 已进 rootfs overlay（`fs-overlay/usr/lib/firmware/` → `/lib/firmware/`），`./build.sh rootfs` 已打出新 `rootfs.ext2`（20:02），`update.img` 已重打（20:03，874,373,706 B） |

---

## 1. 硬件与引脚

### 1.1 J19（M.2 E-key）模块信号（原理图第 19 页 `19_ATK_RK3568_PCIE_WIFI.SchDoc`）

| 功能 | 板上网络 | 接到 SoC / 器件 | 说明 |
|---|---|---|---|
| SDIO 数据 | `SDMMC2_D0~D3_M0` | GPIO3_C6 / C7 / D0 / D1（func3） | 串 22R（R295~R303 一组） |
| SDIO 命令 | `SDMMC2_CMD_M0` | GPIO3_D2（func3） | |
| SDIO 时钟 | `SDMMC2_CLK_M0` | GPIO3_D3（func3） | `sd-uhs-sdr104`，max 150MHz |
| WL_REG_ON | `WIFI_REG_ON_H_GPIO3_D5` → `WIFI_REG_ON` | GPIO3_D5 | 模块使能/复位，高有效；DTS 走 `sdio_pwrseq` reset-gpios（ACTIVE_LOW） |
| WL_HOST_WAKE | `WIFI_WAKE_HOST_H_GPIO3_D4` → `WIFI_WAKE_HOST` | GPIO3_D4 | OOB 中断（模块唤醒主机），高有效 |
| 模块 3.3V 供电 | `VCC3V3_WIFI` ← U32 MT9700HT5（EN=`WIFI_PWREN_H`，VIN=`VCC3V3_PCIE`，ISET R301 3.4K，100nF C368 + 22uF C369） | EN = GPIO3_A2 | 负载开关，高有效 |
| BT UART | `UART8_TX_M0` / `UART8_RX_M0` / `UART8_CTSn_M0` / `UART8_RTSn_M0` | TX=GPIO2_C5(func3)，RX=GPIO2_C6(func2)，CTS=GPIO2_B2(func3)，RTS=GPIO2_B1(func3) | 经 U31 RS0104YTQF14（VCC_1V8 ↔ VCC3V3_WIFI）电平转换 |
| BT PCM（语音） | `PCM_CLK/SYNC/RX/TX` | 来自 `I2S3_SCLK_M0 / LRCK / SDI / SDO`，同经 U31 | BT 语音通路，本阶段不用，未在 DTS 启用 I2S3 |
| 32.768k 低功耗时钟 | `RK809_32KOUT_WIFI` | RK809 `CLKOUT`（`<&rk809 1>`） | 模块 ext_clock；`sdio_pwrseq` 与 `wireless_bluetooth` 都写 `clocks=<&rk809 1>` |
| PCIe（模块的 PCIe 版） | `PCIE20_TX/RX/REFCLK/CLKREQn/WAKEn/PERSTn` | pcie2x1 相关脚 | **本板模块走 SDIO，不用 PCIe**：`&pcie2x1` 保持 disabled（与参考内核一致） |

### 1.2 SoC 控制/使能脚与 DTS 实际用法

| 信号 | GPIO（球号） | 原理图作用 | 7.3.8 DTS 实际用法 |
|---|---|---|---|
| `WIFI_PWREN_H` | GPIO3_A2（AE5） | U32 MT9700 EN → `VCC3V3_WIFI`（模块主供电） | ✅ `vcc3v3_wifi` regulator（`gpio=<&gpio3 RK_PA2 GPIO_ACTIVE_HIGH>`，`enable-active-high`，`vin-supply=<&vcc3v3_pcie>`，`regulator-always-on`），并作为 `&sdmmc2` 的 `vmmc-supply` → mmc core 上电时序里**先开电** |
| `WIFI_REG_ON_H` | GPIO3_D5（AA5） | 模块 WL_REG_ON（复位/使能，高有效） | ✅ `sdio_pwrseq: reset-gpios=<&gpio3 RK_PD5 GPIO_ACTIVE_LOW>` + pinctrl `wifi_enable_h`（GPIO func + pull-none） + `post-power-on-delay-ms=<200>` |
| `WIFI_WAKE_HOST_H` | GPIO3_D4（AA1） | 模块 WL_HOST_WAKE → SoC（OOB 中断） | ✅ `wireless_wlan: WIFI,host_wake_irq=<&gpio3 RK_PD4 GPIO_ACTIVE_HIGH>` + pinctrl `wifi_host_wake_irq`（pull-down） |
| `UART8_RTSn_M0` | GPIO2_B1 | 模块 UART RTS（BT 休眠时拉高防误收） | ✅ `wireless_bluetooth: uart_rts_gpios=<&gpio2 RK_PB1 GPIO_ACTIVE_LOW>`，pinctrl 两态：`default`=`uart8m0_rtsn`(func3)、`rts_gpio`=`uart8_gpios`(GPIO pull-none) |
| `UART8_CTSn_M0` | GPIO2_B2 | 模块 CTS | ✅ `&uart8 pinctrl-0=<&uart8m0_xfer &uart8m0_ctsn>` |
| `UART8_TX/RX_M0` | GPIO2_C5/C6 | 模块 RX/TX | ✅ 同上 |
| `SDMMC2_*_M0` | 见 §1.1 | SDIO | ✅ `&sdmmc2 pinctrl-0=<&sdmmc2m0_bus4 &sdmmc2m0_cmd &sdmmc2m0_clk>` |
| `BT,reset_gpio`/`BT,wake_*` | — | 本板 M.2 E-key 未引出独立 BT reset/wake | ❌ `wireless_bluetooth` 不写这些属性（rfkill-bt 解析不到时置 -1，不申请） |

> 与参考内核的差异（重要）：
> - 参考板 DTS：`wireless_wlan { WIFI,poweren_gpio=<&gpio3 RK_PD5>; WIFI,host_wake_irq=<&gpio3 RK_PD4>; }`、`sdio_pwrseq { reset-gpios=<&gpio3 RK_PD5>; }`（poweren 与 pwrseq 复用同一脚）。
> - 本板 GPIO3_D5 是 WL_REG_ON、GPIO3_A2 才是 3.3V 负载开关，所以**拆开**：A2 交给 `regulator-fixed` + `sdmmc2 vmmc-supply`，D5 交给 `mmc-pwrseq-simple`，`wireless_wlan` **不再写 `WIFI,poweren_gpio`**（避免 GPIO 被 regulator 与 rfkill-wlan 重复申请；`rockchip_wifi_power()` 无 poweren 时为空操作，不影响 dhd 流程）。
> - 参考内核 `&&uart8 { pinctrl-0=<&uart8m0_xfer>; status="okay"; }`；7.3.8 加上了 `&uart8m0_ctsn`（硬件 CTS 也接了）。参考内核最终 dtb 里 `wireless_wlan`/`wireless_bluetooth` 反而是 `status="disabled"`（Android 由 `wifi_chip_type` 二次覆盖），7.3.8 里置 `okay` 才能触发 platform driver probe。

### 1.3 供电 / 时钟 / 中断链路

```
VCC3V3_PCIE(GPIO0_D4, vcc3v3_pcie) ──► U32 MT9700HT5(VIN) ──EN(GPIO3_A2)──► VCC3V3_WIFI ──► J19 模块
RK809 CLKOUT(32.768k) ──► RK809_32KOUT_WIFI ──► J19 模块（ext_clock）
GPIO3_D5(WL_REG_ON) ──► 模块复位释放（pwrseq：上电→等 200ms→拉高）
模块 WL_HOST_WAKE ──► GPIO3_D4 ──► rfkill-wlan 申请的 OOB IRQ ──► bcmdhd dhd_sdio 中断
UART8 M0 ◄─ U31 RS0104 电平转换(1.8V↔3.3V) ◄─► 模块 BT UART
```

---

## 2. 改了哪些文件（配置 / 设备树 / 驱动接入 / 兼容层）

### 2.1 总表

| 文件 | 动作 | 目的 |
|---|---|---|
| `drivers/net/wireless/rockchip_wlan/`（16 个子目录，约 7200 文件） | **新增（从参考内核整目录拷入）** | 提供 `rkwifi/bcmdhd` 等 vendor WiFi 驱动 |
| `drivers/net/wireless/Kconfig` | 末尾 `source ".../rockchip_wlan/Kconfig"` | 让 `WL_ROCKCHIP`/`BCMDHD` 出现在 menuconfig |
| `drivers/net/wireless/Makefile` | `obj-$(CONFIG_WL_ROCKCHIP) += rockchip_wlan/` | 把目录纳入编译 |
| `rockchip_wlan/Kconfig`、`Makefile` | 拷入（未改） | `menuconfig WL_ROCKCHIP`（select CFG80211/MAC80211/WIRELESS_EXT/WEXT_PRIV）、`menuconfig BCMDHD default y`、`obj-$(CONFIG_BCMDHD) += rkwifi/` |
| `rockchip_wlan/rkwifi/Kconfig`、`Makefile` | 拷入（未改） | `config AP6XXX (tristate, depends on RFKILL_RK)`；`obj-$(CONFIG_AP6XXX) += bcmdhd/` |
| `rockchip_wlan/rkwifi/bcmdhd/Makefile` | **改 3 处** | ① `CONFIG_BCMDHD ?= m`→`y`；② `dhd_static_buf.o` 从 `obj-m +=` 改为并入 `DHDOFILES`；③ `$(MODULE_NAME)-objs`→`$(MODULE_NAME)-y` → 内建 `bcmdhd.o`（§2.4） |
| `rockchip_wlan/rkwifi/bcmdhd/*.{c,h}` | **第 1 批 7.3.8 接口适配**（5 个文件，§2.5） | 对齐 7.3.8 `cfg80211_ops` 签名 / cfg80211 API |
| `net/rfkill/rfkill-wlan.c`、`rfkill-bt.c`、`rfkill.h`、`include/linux/rfkill-wlan.h`、`rfkill-bt.h` | 拷入 + 适配（class 回调 const、`.remove` 返回 void） | `wlan-platdata` / `bluetooth-platdata` 平台驱动：供电/复位/OOB IRQ/proc/rfkill |
| `net/rfkill/Kconfig`、`Makefile` | 加 `RFKILL_RK` 与 `rfkill-rk-y += rfkill-wlan.o rfkill-bt.o` | `CONFIG_RFKILL_RK=y` |
| `include/linux/wakelock.h` | **新增（兼容 shim）** | vendor 代码用 `wake_lock_*`；改成基于 `wakeup_source_register/__pm_stay_awake/pm_wakeup_ws_event` 的内联实现 |
| `include/linux/of_gpio.h` | **新增（兼容 shim）** | 7.3.8 删了旧的 `of_get_named_gpio[_flags]()`；补 `enum of_gpio_flags` + 原型 |
| `drivers/gpio/gpiolib-of.c` | **改**：删本地 enum、导出 `of_get_named_gpio_flags()`（内部转调 `of_get_named_gpiod_flags()` + `desc_to_gpio()`） | 给 rfkill-wlan/bt 提供旧 GPIO 号 API；`EXPORT_SYMBOL_GPL` |
| `include/linux/soc/rockchip/rk_vendor_storage.h`、`drivers/soc/rockchip/` | 原有头（无 `rk_vendor_storage.c` 驱动） | `rk_vendor_read()` 内联返回 -1 → WiFi MAC 走随机/默认逻辑，不阻塞 probe |
| `arch/arm64/configs/rk3568_minimal_defconfig` | 追加 13 行（§2.2） | WiFi/BT 配置 |
| `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 改（§2.3） | `sdio_pwrseq`、`vcc3v3_wifi`、`wireless_wlan`、`wireless_bluetooth`、`&sdmmc2`、`&uart8`、pinctrl `wireless-wlan`/`wireless-bluetooth` |
| `doc/wifi蓝牙驱动移植/readme.md` | **新增（本文件）** | 本文档 |

### 2.2 defconfig 追加（`rk3568_minimal_defconfig` 末尾，69→80 行）

```ini
# WiFi/BT: AP6398S (SDIO WiFi + UART BT) on M.2 E-key J19, reference kernel bcmdhd builtin
CONFIG_RFKILL=y
CONFIG_RFKILL_RK=y
CONFIG_CFG80211=y
CONFIG_MAC80211=y
CONFIG_WL_ROCKCHIP=y
CONFIG_BCMDHD=y
CONFIG_BCMDHD_SDIO=y
CONFIG_BCMDHD_FW_PATH="/vendor/etc/firmware/fw_bcmdhd.bin"
CONFIG_BCMDHD_NVRAM_PATH="/vendor/etc/firmware/nvram.txt"
CONFIG_AP6XXX=y
# BT: AP6398S UART BT (hci_uart H4 + userspace brcm_patchram_plus1 下载 BCM4359C0.hcd)
CONFIG_BT=y
CONFIG_BT_BREDR=y
CONFIG_BT_LE=y
CONFIG_BT_RFCOMM=y
CONFIG_BT_HIDP=y
CONFIG_BT_HCIUART=y
CONFIG_BT_HCIUART_H4=y
```

依赖核对：
- `MAC80211` 不是 bcmdhd 必需（bcmdhd 是 fullmac，只用 cfg80211），但参考内核 `.config` 也开了，且 `WL_ROCKCHIP` 的 Kconfig `select MAC80211`，保持一致。
- `BCMDHD_SDIO` 由 `choice Enable Chip Interface` 提供，`depends on BCMDHD && MMC`（`.config` 已有 `CONFIG_MMC=y`、`CONFIG_MMC_SDHCI_OF_DWCMSHC=y`）。
- `RFKILL_RK` `depends on RFKILL && ARCH_ROCKCHIP`，`AP6XXX` `depends on RFKILL_RK`，故 `RFKILL=y` 必须显式打开（改前是 `# CONFIG_RFKILL is not set`）。
- BT 走用户态 `brcm_patchram_plus1`（H4），**不需要** `CONFIG_BT_HCIUART_BCM`（那个要 `BT_HCIUART_SERDEV`→`SERIAL_DEV_BUS`，本树未开）；`hci_uart` 只需要 `CONFIG_BT_HCIUART_H4=y`（参考内核同样只开 H4+ATH3K）。
- `CONFIG_WERROR` 未开，vendor 驱动新出现的 warning 不会中断编译。
- 改完 defconfig 必须重新生成 `.config`：`./build.sh kernel-config-7.3`（或 `make ARCH=arm64 rk3568_minimal_defconfig`）；当前 `.config` 还是 10:12 的旧版。

### 2.3 DTS 改动（`rk3568-evb1-v10.dts`）

**根节点新增/修改：**

```dts
vcc3v3_wifi: regulator-vcc3v3-wifi {
	compatible = "regulator-fixed";
	enable-active-high;
	gpio = <&gpio3 RK_PA2 GPIO_ACTIVE_HIGH>;     /* WIFI_PWREN_H -> U32 MT9700 EN */
	regulator-name = "vcc3v3_wifi";
	regulator-min-microvolt = <3300000>;
	regulator-max-microvolt = <3300000>;
	regulator-always-on;
	startup-delay-us = <10000>;
	vin-supply = <&vcc3v3_pcie>;
};

sdio_pwrseq: sdio-pwrseq {
	compatible = "mmc-pwrseq-simple";
	clocks = <&rk809 1>;                          /* RK809_32KOUT_WIFI */
	clock-names = "ext_clock";
	pinctrl-names = "default";
	pinctrl-0 = <&wifi_enable_h>;
	post-power-on-delay-ms = <200>;
	reset-gpios = <&gpio3 RK_PD5 GPIO_ACTIVE_LOW>; /* WIFI_REG_ON */
};

wireless_wlan: wireless-wlan {
	compatible = "wlan-platdata";
	rockchip,grf = <&grf>;
	wifi_chip_type = "ap6398s";
	WIFI,host_wake_irq = <&gpio3 RK_PD4 GPIO_ACTIVE_HIGH>;
	pinctrl-names = "default";
	pinctrl-0 = <&wifi_host_wake_irq>;
	status = "okay";
};

wireless_bluetooth: wireless-bluetooth {
	compatible = "bluetooth-platdata";
	clocks = <&rk809 1>;
	clock-names = "ext_clock";
	uart_rts_gpios = <&gpio2 RK_PB1 GPIO_ACTIVE_LOW>;
	pinctrl-names = "default", "rts_gpio";
	pinctrl-0 = <&uart8m0_rtsn>;
	pinctrl-1 = <&uart8_gpios>;
	status = "okay";
};
```

**`&pinctrl` 新增：**

```dts
wireless-wlan {
	wifi_host_wake_irq: wifi-host-wake-irq { rockchip,pins = <3 RK_PD4 RK_FUNC_GPIO &pcfg_pull_down>; };
	wifi_enable_h: wifi-enable-h           { rockchip,pins = <3 RK_PD5 RK_FUNC_GPIO &pcfg_pull_none>; };  /* 本轮补：原来 pwrseq 引用了未定义的 wifi_enable_h */
};
wireless-bluetooth {
	uart8_gpios: uart8-gpios { rockchip,pins = <2 RK_PB1 RK_FUNC_GPIO &pcfg_pull_none>; };
};
```

**`&sdmmc2`（新节点）：**

```dts
&sdmmc2 {
	max-frequency = <150000000>;
	no-sd; no-mmc; bus-width = <4>; disable-wp;
	cap-sd-highspeed; cap-sdio-irq;
	keep-power-in-suspend;
	mmc-pwrseq = <&sdio_pwrseq>;
	non-removable;
	pinctrl-names = "default";
	pinctrl-0 = <&sdmmc2m0_bus4 &sdmmc2m0_cmd &sdmmc2m0_clk>;
	sd-uhs-sdr104;
	vmmc-supply = <&vcc3v3_wifi>;                 /* 本轮加：先开 3.3V 再放 WL_REG_ON */
	status = "okay";
};
```

**`&uart8`（新节点）：**

```dts
&uart8 {
	pinctrl-names = "default";
	pinctrl-0 = <&uart8m0_xfer &uart8m0_ctsn>;
	status = "okay";
};
```

（`&uart8m0_rtsn`/`&uart8m0_ctsn`/`&uart8m0_xfer`/`&sdmmc2m0_*` 均来自 `rk3568-pinctrl.dtsi`，标签存在；`&pcie2x1` 保持 disabled。）

### 2.4 内建（=y）与 Kconfig/Makefile 链路

```
drivers/net/wireless/Kconfig  ──source──► rockchip_wlan/Kconfig : menuconfig WL_ROCKCHIP / BCMDHD
drivers/net/wireless/Makefile ──obj-$(CONFIG_WL_ROCKCHIP)──► rockchip_wlan/
rockchip_wlan/Makefile        ──obj-$(CONFIG_BCMDHD)──► rkwifi/
rkwifi/Makefile               ──obj-$(CONFIG_AP6XXX)──► bcmdhd/
bcmdhd/Makefile:
  MODULE_NAME := bcmdhd
  CONFIG_BCMDHD ?= y ──► DHDCFLAGS/DHDOFILES（按 CONFIG_WIRELESS_EXT / CONFIG_CFG80211 / CONFIG_BCMDHD_SDIO / CONFIG_MACH_PLATFORM / CONFIG_BCMDHD_AG / CONFIG_BCMDHD_REQUEST_FW / CONFIG_DHD_USE_STATIC_BUF / CONFIG_BCMDHD_ANDROID_VERSION 累积）
  obj-$(CONFIG_AP6XXX) += bcmdhd.o
  bcmdhd-y += $(DHDOFILES)
  ccflags-y := $(EXTRA_CFLAGS)
```

- 改前参考内核：`CONFIG_AP6XXX=m`，产出 `bcmdhd.ko`（并单独 `obj-m += dhd_static_buf.o`）；现在 `CONFIG_AP6XXX=y`，`bcmdhd.o` 直接链进 vmlinux，`module_init(rockchip_wifi_init_module_rkwifi)` 在开机时自动执行（不需要 `WIFI_BUILD_MODULE`/`insmod`）。
- `CONFIG_BCMDHD_SDIO=y` 使 `BUS_TYPE="sdio"`，编入 `bcmsdh.o bcmsdh_linux.o bcmsdh_sdmmc.o bcmsdh_sdmmc_linux.o dhd_sdio.o dhd_cdc.o dhd_wlfc.o`。
- `CONFIG_BCMDHD_OOB=y`（Makefile 内写死）→ `-DOOB_INTR_ONLY -DCUSTOMER_OOB -DHW_OOB`：中断走 `WL_HOST_WAKE`（GPIO3_D4），不轮询。
- `CONFIG_MACH_PLATFORM=y` → `-DCUSTOMER_HW -DDHD_OF_SUPPORT -DCUSTOMER_HW_ROCKCHIP`，并编入 `dhd_gpio.o`（通过 `rockchip_wifi_power/set_carddetect/get_oob_irq/get_oob_irq_flag/mac_addr` 与 rfkill-wlan 交互）。
- `CONFIG_BCMDHD_REQUEST_FW=y` → `-DDHD_LINUX_STD_FW_API`，固件名 `fw_bcmdhd.bin` / `nvram.txt` / `clm_bcmdhd.blob`（`request_firmware` 路径）。
- `CONFIG_BCMDHD_ANDROID_VERSION=12` → `-DANDROID_VERSION=12 -DGSCAN_SUPPORT -DRTT_SUPPORT -DDHD_FW_COREDUMP -DAPF ...`，并追加 `dhd_rtt.o bcm_app_utils.o`。
- `CONFIG_DHD_USE_STATIC_BUF=y` → `dhd_static_buf.o` 进 DHDOFILES（内建下不能是 `obj-m`）。

### 2.5 兼容层改动（7.3.8 vs 5.10 vendor）

**已做：**

1. `include/linux/wakelock.h`（新增 shim）：`struct wake_lock { struct wakeup_source *ws; }`，`wake_lock_init/destroy/lock/unlock/timeout` 内联到 `wakeup_source_register/__pm_stay_awake/__pm_relax/pm_wakeup_ws_event`。
2. `include/linux/of_gpio.h`（新增）+ `drivers/gpio/gpiolib-of.c` 导出 `of_get_named_gpio_flags()`：7.3.8 已删除旧 `of_get_named_gpio[_flags]()`/`enum of_gpio_flags`；实现为 `of_get_named_gpiod_flags()`（仍是 static，留在 gpiolib-of.c 内）+ `desc_to_gpio()`，原型在 `include/linux/of_gpio.h`，供 `rfkill-wlan.c`/`rfkill-bt.c` 直接 include。
3. `net/rfkill/rfkill-wlan.c`：
   - class 属性 show/store 回调首参改 `const struct class *` / `const struct class_attribute *`（7.3.8 `class_create()` 单参、`struct class` 为 const）；
   - `rfkill_wlan_remove()` 返回 `void`（platform_driver.remove 7.3.8 为 void）；
   - `of_get_named_gpio_flags()`/`of_gpio_flags` 由上面的兼容层提供。
4. `net/rfkill/rfkill-bt.c`：同上的 class/remove 适配（其 `proc_ops` 已是 5.6+ 的 `struct proc_ops`，7.3.8 可直接编）。
5. `bcmdhd` 第 1 批 `cfg80211_ops`/cfg80211 适配（已改到 WSL 树里，**未经编译验证**）：

| 函数/调用 | 5.10 vendor 签名 | 7.3.8 改为 |
|---|---|---|
| `set_wiphy_params` | `(wiphy, u32 changed)` | `(wiphy, int radio_idx, u32 changed)` |
| `set_tx_power` | `(wiphy, wdev, type, s32 mbm)` | `(wiphy, wdev, int radio_idx, type, s32 mbm)` |
| `get_tx_power` | `(wiphy, wdev, s32 *dbm)` | `(wiphy, wdev, int radio_idx, unsigned int link_id, int *dbm)` |
| `add_key` / `del_key` / `get_key` | `(wiphy, net_device *dev, [key_idx...])` | `(wiphy, wireless_dev *wdev, int link_id, ...)`，函数体首行 `dev = wdev->netdev` |
| `set_default_key` | `(wiphy, dev, key_idx...)` | 多 `int link_id` |
| `set_default_mgmt_key` | `(wiphy, net_device *dev, key_idx)` | `(wiphy, wireless_dev *wdev, int link_id, key_idx)` |
| `get_station` / `dump_station` / `del_station` / `change_station` | 第 2 参 `net_device *` | 第 2 参 `wireless_dev *wdev`，函数体首行 `dev/ndev = wdev->netdev` |
| `stop_ap` | `(wiphy, dev)` | `(wiphy, dev, unsigned int link_id)` |
| `change_beacon` | `(wiphy, dev, cfg80211_beacon_data *info)` | `(wiphy, dev, cfg80211_ap_update *ap_update)`，体内 `info = &ap_update->beacon` |
| `tdls_mgmt` | `(wiphy, dev, peer, action_code, ...)` | `peer` 后多 `int link_id` |
| `remain_on_channel` | `(..., duration, u64 *cookie)` | `(..., duration, u64 cookie, const u8 *rx_addr)`，cookie 用 cfg80211 传入值（不再回写 id） |
| `mgmt_tx` | `(..., params, u64 *cookie)` | `(..., params, u64 cookie)`，`*cookie` 全部改用传入 `cookie` |
| `cfg80211_port_authorized` | `(dev, bssid, GFP_KERNEL)` | `(dev, bssid, NULL, 0, GFP_KERNEL)` |
| `cfg80211_ch_switch_notify` | `(dev, &chandef)` | `(dev, &chandef, 0)` |
| `cfg80211_sched_scan_stopped_rtnl` | `(wiphy, reqid)` | 改用 `cfg80211_sched_scan_stopped(wiphy, reqid)` |
| `cfg80211_new_sta` / `del_sta` / `rx_mgmt` | 传 `net_device *` | 传 `wireless_dev *`（`ndev->ieee80211_ptr`） |

**已知还没做 / 需编译迭代（第 2 批候选）：**
- bcmdhd 里 `ndev_to_wlc_ndev`、`wdev->netdev`、`wdev->wiphy` 等新字段/新 helper 的零散调用；
- `struct station_info`、`struct cfg80211_scan_request`、`struct cfg80211_bss`、`wiphy` 字段在 7.x 的变化（vendor 有大量 `LINUX_VERSION_CODE` 分支，最高只写到 5.18）；
- WEXT（`iw_handler_def`/`wireless_send_event`/`iwe_stream_*`）、`net_device_ops`、`ethtool_ops`、`sdio_*`/`mmc_*`、`skb` 等 6.x/7.x 其他 API 变动；
- 以上只能用编译器逐个暴露，见 §6.3 的迭代方式。

---

## 3. 驱动流程（开机 → wlan0 / hci0）

### 3.1 WiFi：上电 → SDIO 枚举 → 固件 → wlan0

```mermaid
flowchart TD
  A[开机 kernel_init] --> B[regulator 注册<br/>vcc3v3_wifi: GPIO3_A2 high via U32]
  B --> C[rfkill-wlan probe<br/>compatible=wlan-platdata]
  C --> C1[解析 wifi_chip_type / host_wake_irq<br/>申请 GPIO3_D4 IRQ, 注册 class wlan]
  A --> D[sdmmc2 probe<br/>compatible=rockchip,rk3568-dwcmshc]
  D --> D1[mmc core: vmmc=vcc3v3_wifi 打开]
  D1 --> D2[mmc-pwrseq-simple: ext_clock RK809 clkout 开<br/>reset-gpios=WL_REG_ON 先复位再拉高, 延时200ms]
  D2 --> D3[SDIO 枚举: CMD/CLK/D0-D3 读 CIS/OCR]
  D3 --> E[bcmsdh_sdmmc_probe<br/>bcmsdh_sdmmc_linux.c]
  E --> F[dhd_attach / dhd_bus_register<br/>dhd_linux.c / dhd_sdio.c]
  F --> F1[dhd_wlan_init: rockchip_wifi_power(1)<br/>dhd_gpio.c → rfkill-wlan 导出符号]
  F1 --> G[下载固件: request_firmware fw_bcmdhd.bin<br/>+ nvram.txt, dhd_config.c 解析 nvram]
  G --> H[wl_cfg80211_attach<br/>wiphy_new + cfg80211_register_wdev]
  H --> I[netdev wlan0 / wlan1 注册<br/>wireless_dev->netdev]
  I --> J[用户态 wpa_supplicant / iw 通过 cfg80211 走 wl_cfg80211_ops]
  C1 -. OOB IRQ GPIO3_D4 .-> K[dhd_sdio 中断 → 唤醒 DPC]
```

### 3.2 WiFi 数据/控制路径（简述）

- 控制：`nl80211` → `net/wireless/` → `wl_cfg80211_ops`（`wl_cfg80211.c` / `wl_cfgvif.c` / `wl_cfgscan.c` / `wl_cfgp2p.c`）→ `wldev_common.c`（ioctl/iovar 封装）→ `dhd_cdc.c` / `dhd_sdio.c` → `bcmsdh.c` → `bcmsdh_sdmmc.c` → SDIO 总线。
- 数据：`ndo_start_xmit`（`dhd_linux.c`）→ `dhd_sdio` 发送队列（`dhd_wlfc.c` 流控）→ SDIO 下层；接收由 SDIO IRQ（OOB `WL_HOST_WAKE`）触发 `dhd_sdio` 读帧 → `netif_rx` 上协议栈。
- 电源管理：`dhd_gpio.c` 的 `dhd_wlan_power()` 调 `rockchip_wifi_power(0/1)`，`dhd_wlan_set_carddetect()` 调 `rockchip_wifi_set_carddetect()`（本板 poweren 已交给 regulator，这两个调用在 rfkill-wlan 侧只会打日志/空闲）；`rockchip_wifi_mac_addr()` 获取 MAC（无 vendor storage 时用默认/随机逻辑）。

### 3.3 蓝牙：UART8 + hci_uart(H4) + 用户态 hcd

```mermaid
flowchart TD
  A[开机] --> B[rfkill-bt probe<br/>compatible=bluetooth-platdata]
  B --> B1[解析 uart_rts_gpios=GPIO2_B1 / ext_clock=RK809<br/>pinctrl state: default uart8m0_rtsn / rts_gpio uart8_gpios]
  B --> B2[注册 /proc/bluetooth/sleep/lpm, btwrite, powerupkey<br/>注册 rfkill 设备 bluetooth]
  B --> B3[注册 KEY_POWER input 设备]
  A --> C[&uart8 驱动 ok<br/>8250_dw / ttyS8]
  B1 --> D[用户态 brcm_patchram_plus1<br/>/lib/firmware/BCM4359C0.hcd + /dev/ttyS8]
  C --> D
  D --> E[hci_uart 驱动: H4 协议<br/>drivers/bluetooth/hci_ldisc.c / hci_h4.c]
  E --> F[hci0 注册<br/>net/bluetooth/hci_core.c]
  F --> G[bluetoothd / hciconfig / btmgmt]
  B2 -. btwrite .-> H[rfkill_rk_sleep_bt / rts_gpio 切换]
```

> BT 没有独立 power/reset GPIO：`rfkill-bt` 解析不到 `BT,reset_gpio`/`BT,wake_gpio` 时这些 io=-1，不影响 probe；BT 真正上电/复位由用户态 `brcm_patchram_plus1` 通过 UART 完成（与参考内核一致，参考 `external/rkwifibt/scripts/wifibt-init.sh` 的 `start_bt_brcm`）。

### 3.4 阶段 → 文件/函数对照

| 阶段 | 文件:函数 | 做了什么 |
|---|---|---|
| ① 供电（WiFi 3.3V） | `rk3568-evb1-v10.dts` `vcc3v3_wifi` + `drivers/regulator/fixed.c` | GPIO3_A2 拉高 → U32 导通 → VCC3V3_WIFI |
| ② 平台数据（WiFi） | `net/rfkill/rfkill-wlan.c:rfkill_wlan_probe()` / `wlan_platdata_parse_dt()` | 解析 `wifi_chip_type`/`WIFI,host_wake_irq`，申请 IRQ，创建 `/sys/class/wlan` 属性，导出 `rockchip_wifi_*` |
| ③ SDIO 上电时序 | `drivers/mmc/core/core.c:mmc_power_up()` + `drivers/mmc/core/pwrseq_simple.c` | vmmc(vcc3v3_wifi) 开 → ext_clock 开 → reset-gpios(WL_REG_ON) 复位后释放 → 延时 200ms |
| ④ SDIO 枚举 | `drivers/mmc/core/sdio.c` / `sdio_uart`… | 识别 SDIO 卡、读 CIS、设置 4-bit/SDR104 时钟 |
| ⑤ SDIO 功能驱动 probe | `bcmdhd/bcmsdh_sdmmc_linux.c:bcmsdh_sdmmc_probe()` → `bcmsdh_sdmmc.c` / `bcmsdh.c` | 绑定 `SDIO_VENDOR_ID_BROADCOM`/`SDIO_CLASS_NONE`；建立 bcmsdh 通道 |
| ⑥ dhd 核心 attach | `bcmdhd/dhd_linux.c:dhd_attach()`、`dhd_linux_platdev.c`（platform 设备 `bcmdhd_wlan`）、`dhd_sdio.c:dhd_bus_attach()` | 分配 dhd_info/net_device，起 `dhd_dpc` 内核线程/工作组，挂总线回调 |
| ⑦ 电源/中断接口 | `bcmdhd/dhd_gpio.c`（`CUSTOMER_HW_ROCKCHIP`） | `dhd_wlan_power()`→`rockchip_wifi_power()`；`dhd_wlan_get_oob_irq()`→`rockchip_wifi_get_oob_irq()` |
| ⑧ 固件/NVRAM | `bcmdhd/dhd_linux.c`（`request_firmware` 封装 `dhd_os_get_img_fwreq`）+ `dhd_config.c` + `dhd_sdio.c` | `fw_bcmdhd.bin` → 下载到 dongle；`nvram.txt` 解析；`clm_bcmdhd.blob` 可选 |
| ⑨ cfg80211/wiphy | `bcmdhd/wl_cfg80211.c:wl_cfg80211_attach()` → `wiphy_new()`/`cfg80211_register_wdev()`、`wl_cfgvif.c` | 注册 wiphy + wdev + `wlan0`；`wl_cfg80211_ops` 表（§2.5） |
| ⑩ 用户态控制 | `net/wireless/nl80211.c` → `wl_cfg80211_ops` → `wldev_common.c` → `dhd_cdc.c` → `bcmsdh_sdmmc.c` | scan/connect/key/AP/P2P |
| ⑪ 蓝牙平台数据 | `net/rfkill/rfkill-bt.c:rfkill_rk_probe()` / `bluetooth_platdata_parse_dt()` | 解析 `uart_rts_gpios`/`ext_clock`，建 `/proc/bluetooth/sleep/*`、rfkill、input |
| ⑫ 蓝牙 UART 协议 | `drivers/tty/serial/8250/8250_dw.c` + `drivers/bluetooth/hci_ldisc.c` + `hci_h4.c` | ttyS8 上 H4 帧收发，注册 hci0 |

---

## 4. 涉及的 C 文件清单

### 4.1 本次新增/修改的 C/H（内核侧）

| 文件 | 作用 | 状态 |
|---|---|---|
| `include/linux/of_gpio.h` | 7.3.8 兼容：`enum of_gpio_flags` + `of_get_named_gpio_flags()/of_get_named_gpio()` 原型 | 新增 |
| `drivers/gpio/gpiolib-of.c` | 实现并导出 `of_get_named_gpio_flags()`（`of_get_named_gpiod_flags` + `desc_to_gpio`） | 修改 |
| `include/linux/wakelock.h` | Android wakelock → `wakeup_source` 内联 shim | 新增 |
| `include/linux/rfkill-wlan.h` / `rfkill-bt.h` | rfkill-wlan/bt 的结构、`rockchip_wifi_*`/`rfkill_get_*` 原型 | 拷入（未改） |
| `net/rfkill/rfkill-wlan.c` | `wlan-platdata` 平台驱动：DT 解析、GPIO/OOB IRQ、class 属性、`rockchip_wifi_power/set_carddetect/mac_addr` 导出 | 拷入 + 适配 |
| `net/rfkill/rfkill-bt.c` | `bluetooth-platdata` 平台驱动：RTS/Wake/Reset GPIO、`/proc/bluetooth/sleep/*`、rfkill、休眠 | 拷入 + 适配 |
| `net/rfkill/rfkill.h` | rfkill 内部头（vendor 版本，加 `rfkill-rk.o` 共用） | 拷入 |
| `include/linux/soc/rockchip/rk_vendor_storage.h` | 原有；无 `rk_vendor_storage.c` → `rk_vendor_read()` 返回 -1（WiFi MAC 走默认） | 原有 |

### 4.2 bcmdhd（`rkwifi/bcmdhd/`）按流程分组的核心 C 文件

| 文件 | 作用 | 是否编入（SDIO 内建） |
|---|---|---|
| `dhd_linux.c` | 模块入口 `module_init(rockchip_wifi_init_module_rkwifi)`、`dhd_attach/dhd_net_open`、netdev 发包收包、固件 `request_firmware` 封装、`dhd_dpc`、wake lock、sysfs | ✅ |
| `dhd_linux_platdev.c` | platform 设备/驱动（`bcmdhd_wlan`）注册、`dhd_wifi_platform_register_drv()` | ✅ |
| `dhd_sdio.c` | SDIO 总线层：`dhd_bus_attach`、固件下载（`dhd_bus_download_firmware`）、SDIO 帧收发、OOB IRQ 处理 | ✅ |
| `bcmsdh.c` / `bcmsdh_linux.c` | bcmsdh 抽象层（os 适配） | ✅ |
| `bcmsdh_sdmmc.c` / `bcmsdh_sdmmc_linux.c` | Linux SDIO 驱动：`sdio_register_driver(&bcmsdh_sdmmc_driver)`、probe/remove、`bcmsdh_sdmmc_ids[]`（`SDIO_VENDOR_ID_BROADCOM` + `SDIO_CLASS_NONE`） | ✅ |
| `dhd_cdc.c` | 控制/数据通道协议（ioctl/iovar 打包） | ✅ |
| `dhd_wlfc.c` | 流控（WLFC） | ✅ |
| `dhd_gpio.c` | `CUSTOMER_HW_ROCKCHIP` 电源/OOB IRQ/MAC 适配（调 rfkill-wlan 导出符号）；`BCMDHD_DTS` 分支本板不编 | ✅ |
| `dhd_config.c` | fw/nvram/clm 文件名与参数解析、按芯片选择固件名 | ✅ |
| `dhd_common.c` / `dhd_ip.c` / `dhd_pno.c` / `dhd_custom_gpio.c` / `dhd_ccode.c` / `wl_event.c` / `wl_android.c` / `wl_android_ext.c` / `wl_iapsta.c` / `wl_escan.c` / `dhd_debug*.c` / `dhd_dbg_ring.c` / `dhd_mschdbg.c` / `wldev_common.c` / `dhd_linux_exportfs.c` / `dhd_linux_pktdump.c` / `dhd_linux_sched.c` / `dhd_linux_wq.c` | 事件、PNO、国家码、vendor 命令、调试、ioctl 封装等辅助 | ✅ |
| `wl_cfg80211.c` | `cfg80211_ops`（`wl_cfg80211_ops` 表）、扫描/连接/密钥/AP/P2P 入口、vendor 命令 | ✅（第 1 批适配） |
| `wl_cfgvif.c` | 虚拟接口 add/del/change、AP start/stop/change_beacon、TDLS、channel switch | ✅（第 1 批适配） |
| `wl_cfgscan.c` | scan / sched scan / remain-on-channel | ✅（第 1 批适配） |
| `wl_cfgp2p.c` | P2P（GO/GC、P2P Device wdev） | ✅ |
| `wl_cfgvendor.c` / `wl_linux_mon.c` / `wl_cfg_btcoex.c` / `dhd_cfg80211.c` | vendor 命令、monitor、BT coex、cfg80211 辅助 | ✅ |
| `wl_iw.c` | WEXT（`WIRELESS_EXT`/`WEXT_PRIV` 已开） | ✅ |
| `bcmstdlib_s.c` | vendor 自带 `strlcpy()`（7.3.8 内核已删 strlcpy） | ✅ |
| `dhd_static_buf.c` | 预分配静态内存（`CONFIG_DHD_USE_STATIC_BUF`） | ✅（内建：放进 DHDOFILES） |
| `dhd_rtt.c` / `bcm_app_utils.c` | RTT / 应用工具（`ANDROID_VERSION=12` + cfg80211 带出） | ✅ |
| 底层通用库：`aiutils.c siutils.c sbutils.c bcmutils.c bcmevent.c hndpmu.c hnd_pktq.c hnd_pktpool.c bcmwifi_channels.c bcmxtlv.c linux_osl.c linux_pkt.c frag.c` | siutils/bcmutils 等共享库、OS 抽象 | ✅ |
| **未编入**：`dhd_pcie*.c`/`pcie_core.c`/`dhd_msgbuf.c`/`dhd_flowring.c`/`dhd_linux_lb.c`（PCIE 专用，本板 SDIO）；`dbus*.c`（USB）；`dhd_custom_cis.c`/`bcmsrom.c` 等（不在 DHDOFILES）；`wl_cfgnan.c`/`wl_ext_genl.c`/`dhd_csi.c`（对应功能未开）；`wb_regon_coordinator.c`（未编，故其 `class_create(THIS_MODULE,...)` 不参与编译） | — | ❌ |

### 4.3 流程依赖但是内核主线自带（非本次新增）的 C 文件

| 文件 | 作用 |
|---|---|
| `drivers/mmc/core/pwrseq_simple.c` | `mmc-pwrseq-simple`：ext_clock 开关、reset-gpios 时序、post-power-on-delay |
| `drivers/mmc/core/sdio.c` / `sdio_ops.c` / `sdio_irq.c` | SDIO 枚举、CIS、IRQ |
| `drivers/mmc/host/sdhci-of-dwcmshc.c` | RK3568 SDMMC2 控制器（`CONFIG_MMC_SDHCI_OF_DWCMSHC=y`） |
| `drivers/tty/serial/8250/8250_dw.c` | UART8（8250_dw） |
| `drivers/bluetooth/hci_ldisc.c` / `hci_h4.c` / `hci_core.c` | BT H4 与 hci0 |
| `net/wireless/*.c`（`core.c`/`nl80211.c`/`sme.c`/`scan.c`/`util.c`…） | cfg80211 核心（`CONFIG_CFG80211=y`） |
| `net/rfkill/core.c` | rfkill 核心（`CONFIG_RFKILL=y`） |
| `drivers/clk/clk-rk808.c` | RK809 CLKOUT（`<&rk809 1>`） |
| `drivers/regulator/fixed.c`、`drivers/gpio/gpiolib*.c` | `vcc3v3_wifi`、GPIO 控制 |

---

## 5. 固件与用户态（已落 rootfs，2027-01-01 20:03）

固件源：`~/ztl/external/rkwifibt/firmware/broadcom/AP6398S/`

**实际加载路径是 `/lib/firmware/`**：编译宏 `-DDHD_LINUX_STD_FW_API`（`CONFIG_BCMDHD_REQUEST_FW=y`）下，`dhd_os_get_img_fwreq()` 走内核 `request_firmware()`，文件名固定为 `fw_bcmdhd.bin` / `nvram.txt` / `clm_bcmdhd.blob`；defconfig 里的 `CONFIG_BCMDHD_FW_PATH=/vendor/etc/firmware/...` 只用于非 STD_FW_API 分支，当前不生效（`CONFIG_BCMDHD_NVRAM_PATH` 同理）。

| 源文件 | 大小 | 放进 rootfs 的位置（overlay 源 → 板上路径） | 说明 |
|---|---|---|---|
| `wifi/fw_bcm4359c0_ag.bin` | 645610 | `fs-overlay/usr/lib/firmware/fw_bcmdhd.bin` → `/lib/firmware/fw_bcmdhd.bin` | 重命名；rootfs 里 `/lib` → `usr/lib` 符号链接 |
| `wifi/nvram_ap6398s.txt` | 5861 | `.../usr/lib/firmware/nvram.txt` → `/lib/firmware/nvram.txt` | 重命名 |
| `bt/BCM4359C0.hcd` | 76629 | `.../usr/lib/firmware/BCM4359C0.hcd` → `/lib/firmware/BCM4359C0.hcd` | `brcm_patchram_plus1 --patchram /lib/firmware/` 按芯片名找 `<dir>/BCM4359C0.hcd` |
| （缺）`clm_bcmdhd.blob` | — | `/lib/firmware/clm_bcmdhd.blob` | AP6398S 目录无 clm；缺省时 dhd 会报 `request_firmware clm...` 但不阻塞（上板看 dmesg） |

已做的改动（脚本 `cache/patch_rootfs_wifibt.py`，幂等，经 SSH 在 WSL 执行）：

1. `buildroot/configs/rockchip_rk3568_defconfig` 末尾（原“Disable WiFi/BT userspace stack”块）改为打开：`BR2_PACKAGE_RKWIFIBT=y`、`BR2_PACKAGE_BLUEZ5_UTILS=y`（+`_DEPRECATED`/`_CLIENT`/`_TOOLS`）、`BR2_PACKAGE_WPA_SUPPLICANT=y`（+`_NL80211`/`_CLI`/`_PASSPHRASE`）；仍保持 `RKWIFIBT_APP`/`BLUEZ_ALSA`/`HOSTAPD` 关闭。注意该文件前面 `#include` 的 `wifibt/bt.config`、`wifibt/wireless.config` 会在父包打开后把 `AP_SUPPORT`/`EAP`/`AUTOSCAN`/`WPA_CLIENT_SO` 等一起带开，本轮没关。
2. 固件拷进 `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/usr/lib/firmware/`（该 overlay 经 `BR2_ROOTFS_OVERLAY` + `board/rockchip/common/post-build.sh` 合入 target）。
3. 新增 init 脚本 `fs-overlay/etc/init.d/S45wifibt`（0755）：等 `/dev/ttyS8` 出现 → 把 `/sys/class/rfkill/rfkill*/type == bluetooth` 的 `state` 写 0（`rfkill-bt.c` 默认 `BT_BLOCKED` 软阻塞）→ 后台跑
   `/usr/bin/brcm_patchram_plus1 --enable_hci --no2bytes --use_baudrate_for_download --tosleep 200000 --baudrate 1500000 --patchram /lib/firmware/ /dev/ttyS8 &`（与 `external/rkwifibt/scripts/wifibt-init.sh` 的 Broadcom 分支一致）。**没用官方 `S36wifibt-init.sh`/`wifibt-init.sh`**：它们 `set -e` 且 `start_wifi` 会 `insmod bcmdhd.ko`，内建驱动下找不到 .ko 会直接退出。
4. `rkwifibt` 包（`SITE_METHOD=local`、meson）只装工具、不装脚本/固件；工具 `brcm_patchram_plus1`、`dhd_priv`、`rtk_hciattach`、`rk_hciattach` 都在 target 里。

编译产物核对（`debugfs` 直接查 `rootfs.ext2`）：
- `/lib/firmware/`：`fw_bcmdhd.bin` 645610、`nvram.txt` 5861、`BCM4359C0.hcd` 76629。
- `/etc/init.d/S45wifibt`（987 B）、`S40bluetoothd`（bluez5_utils 自带）、`S30dbus`。
- `/usr/bin/brcm_patchram_plus1`、`dhd_priv`、`hciconfig`、`hcitool`、`bluetoothctl`；`/usr/sbin/wpa_supplicant`、`wpa_cli`、`wpa_passphrase`；`/usr/libexec/bluetooth/bluetoothd`；`/etc/wpa_supplicant.conf`。

上板预期与排查：
- WiFi：内建 bcmdhd 在开机 probe 时 `request_firmware` 从已挂载的 rootfs 取 `/lib/firmware/fw_bcmdhd.bin`+`nvram.txt`，成功后出现 `wlan0`。先 `dmesg | grep -iE "bcmdhd|dhd|bcmsdh|firmware"`，再 `ip link set wlan0 up; iw dev wlan0 scan | head`；连接用 `wpa_passphrase SSID PASS > /etc/wpa_supplicant/wpa_supplicant.conf` 后 `wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant/wpa_supplicant.conf`。
- 蓝牙：`dmesg | grep -iE "bluetooth|hci|ttyS8"` + `ps | grep brcm_patchram` + `hciconfig -a`（应见 `hci0`）。若 `brcm_patchram_plus1` 退出，手动前台跑一遍看 `FW path = ...` 与芯片名。
- 临时覆盖路径仍可用启动参数：`bcmdhd.firmware_path=/lib/firmware/fw_bcmdhd.bin bcmdhd.nvram_path=/lib/firmware/nvram.txt`（`module_param` 存在）。
- 构建命令：改内核 → `./build.sh k738`；改 rootfs → `./build.sh rootfs`（会重跑 `make rockchip_rk3568_defconfig` 并重生成 `rootfs.ext2` 843,055,104 B，约 2 分钟）；再 `./build.sh updateimg-linux` 重打整包。

---

## 6. 编译与迭代

### 6.1 重新生成配置并编译（在 WSL `~/ztl`）

```bash
cd ~/ztl
./build.sh kernel-config-7.3     # 重新生成 .config（从 rk3568_minimal_defconfig）
# 确认生成的 .config 里有下面这些=y 的项，然后再编内核
grep -E "CONFIG_(RFKILL|RFKILL_RK|CFG80211|WL_ROCKCHIP|BCMDHD|BCMDHD_SDIO|AP6XXX|BT|BT_HCIUART|BT_HCIUART_H4)=" kernel-7.3.8/.config
./build.sh k738                  # 编译 7.3.8 内核（日志 kernel-7.3.8/kernel-7.3.8-build.log）
```

### 6.2 当前编译状态

- ✅ **编译通过**（2027-01-01 19:44，第 6 轮）：`./build.sh k738` 无 error、无 undefined reference；`kernel-7.3.8/vmlinux`（17.9 MB）、`arch/arm64/boot/Image`、`boot.img`（24.2 MB）、`resource.img` 全部刷新；`bcmdhd` 56 个 `.o` 全部编出并链进 `vmlinux`（`System.map` 里 1089 个 bcmdhd 相关符号：`dhd_attach`、`bcmsdh_probe`、`dhd_bus_register`、`wl_cfg80211_attach`、`rockchip_wifi_init_module_rkwifi`、`rfkill_rk_init`、`hci_uart_init` 等都在），`CONFIG_BCMDHD*`/`CONFIG_RFKILL_RK`/`CONFIG_BT_HCIUART_H4` 均为 `=y`，内核 0 error（210 条 warning 均为 vendor 代码的老告警：`no previous prototype`、`isprint`/`tolower`/`MAC_ADDR_STR_LEN` 重定义、const 丢弃等，不影响功能）。
- 说明：`./build.sh k738` 结尾那行 `[kernel-7.3.8] 编译成功: boot.img / resource.img 已刷新` 和 `BUILD_EXIT=0` 在失败时也会打印（脚本包装问题），**判断成功要以 `grep -n "error:\|undefined reference" ~/k738_build.log` 为空 + `vmlinux/Image` 时间戳刷新为准**。

### 6.3 迭代方式（历史：第 2~6 轮这样跑，已收敛）

早期本机不能执行 WSL 命令，只能让用户跑 `./build.sh k738` 后把第一屏 `error:` 贴回来。**2027-01-01 19:38 起已打通 SSH 直连 WSL（`user@172.30.23.158`，在 WSL 里装了 openssh-server；Windows 侧用 `cache/wslssh/run.sh` 走 `SSH_ASKPASS_REQUIRE=force` 输密码），之后由我直接后台编译、读日志、打补丁、再编译**：

```bash
# 我这边（Windows Git Bash）实际执行的等价流程
cache/wslssh/run.sh 'cd ~/ztl && setsid nohup bash -c "./build.sh k738 > ~/k738_build.log 2>&1; echo BUILD_EXIT=\$? >> ~/k738_build.log" >/dev/null 2>&1 < /dev/null &'
cache/wslssh/run.sh 'grep -n "error:" ~/k738_build.log | head -30'
cache/wslssh/run.sh 'cat > /tmp/patch_roundN.py' < cache/patch_roundN.py
cache/wslssh/run.sh 'python3 /tmp/patch_roundN.py'
```

每轮约 1~2 分钟（defconfig + 增量 make）。补丁一律写成 `cache/patch_roundN.py`（幂等、带 `already patched` 判断），只改必要文件；`linuxver.h` 这种公共头一改会触发 bcmdhd 全部 55 个 `.c` 重编，属正常。

---

## 7. 上板验证（编译通过后）

1. 串口 ttyS2 看启动日志：
   - `[WLAN_RFKILL]`：probe、`wifi_chip_type = ap6398s`、host_wake_irq 解析；
   - `mmc2:` / `mmc1:`：SDIO 卡识别（应打印 `mmc2: new SDIO card`、`SDIO Vendor ID 0x02d0` 之类，Broadcom 0x02d0）；
   - `bcmsdh_sdmmc` / `dhd`：`dhd_attach`、`firmware_path=`、`request_firmware fw_bcmdhd.bin` 成功、`wlan0` 注册、`dhd_bus_...`；
   - `[BT_RFKILL]`：probe、`uart_rts_gpios`。
2. 命令：
   ```sh
   dmesg | grep -iE "wlan|wifi|bcmdhd|dhd|sdio|mmc2|rfkill|bluetooth|hci"
   ip link            # 应出现 wlan0
   iw dev             # wiphy0 / wlan0
   iw list
   rfkill list
   # BT
   brcm_patchram_plus1 --enable_hci --no2bytes --use_baudrate_for_download \
       --tosleep 200000 --baudrate 1500000 --patchram /lib/firmware/ /dev/ttyS8 &
   hciconfig -a       # 应出现 hci0
   ```
3. 典型排障：
   | 现象 | 先查 |
   |---|---|
   | 无 `mmc2: new SDIO card` | GPIO3_A2(vcc3v3_wifi) 是否被 regulator 拉高（`cat /sys/kernel/debug/regulator/regulators` 或 dmesg vcc3v3_wifi）、GPIO3_D5(WL_REG_ON) pwrseq 是否生效、pinctrl `sdmmc2m0_*` 冲突、`&sdmmc2 status`；可先用 `/sys/class/wlan/wifi_power` 或手动拉 A2/D5 定位 |
   | SDIO 能识别但 dhd 不 probe | `bcmsdh_sdmmc_ids` 的 `SDIO_CLASS_NONE` 是否匹配（看 `SDIO Vendor ID`/`Device ID`）；`OF_ONLY` 平台设备是否创建（`/sys/bus/platform/devices/bcmdhd_wlan`） |
   | `request_firmware ... err -2` | 固件没放对路径/名字（§5）或 `CONFIG_BCMDHD_FW_PATH` 没进 autoconf.h |
   | probe 到 wlan0 但 scan 失败 | cfg80211 适配是否漏了 `wl_cfg80211_ops` 签名（运行期崩溃多半是回调签名不匹配指针被截断） |
   | BT 无 hci0 | ttyS8 是否注册（`ls /dev/ttyS*`）、`&uart8 status`、CTS/RTS pinctrl、`BCM4359C0.hcd` 是否在 /lib/firmware、`brcm_patchram_plus1` 是否运行、`/proc/bluetooth/sleep/btwrite` 是否存在 |

---

## 8. 风险 / 待确认

1. **编译已过，风险转到运行期**：bcmdhd 是 5.10 vendor 代码，7.3.8 的 cfg80211 `wdev`/`links[]`/ops 签名适配是照着新头文件逐处推的（§10），能编过、能链上不等于报文路径都对；上板后要重点看 `wl_cfg80211_attach`/`wiphy_register`/扫描/关联有没有 oops 或 `WARN_ON`（命令见 §7）。
2. **`bcmsdh_sdmmc_ids[]` 里有 `{ SDIO_DEVICE_CLASS(SDIO_CLASS_NONE) }` 通配项**（vendor 原样）：理论上会匹配任意 SDIO 设备（本板只有 WiFi 一个 SDIO），保留原样。
3. **`vcc3v3_wifi` 用 `regulator-always-on` + `vmmc-supply`**：若实测发现 suspend 时模块不断电导致功耗/唤醒异常，可去掉 always-on 仅保留 vmmc-supply。
4. **bt 侧无 power/reset GPIO**、`BT,reset_gpio` 等未接；依赖用户态 `brcm_patchram_plus1`（参考内核方案）。若 `rfkill-bt` probe 因缺 `BT,power_gpio` 报错，日志应为 `No gpio...`（-1 跳过），不影响。
5. **固件已落 rootfs 并重打整包**（§5，2027-01-01 20:03）：`/lib/firmware/` 有 `fw_bcmdhd.bin`/`nvram.txt`/`BCM4359C0.hcd`，rootfs 内置 `brcm_patchram_plus1`/`wpa_supplicant`/`hciconfig`/`bluetoothd`；**尚未上板验证**（`wlan0`/`hci0` 是否出现、dmesg 是否报 clm 缺失、BT H4 是否握手成功都待实测）。`clm_bcmdhd.blob` 缺失，若 dmesg 显示 CLM 请求失败且影响连接，再从其它 AP6398S 固件包补。
6. **PCM/I2S3 未启用**：BT 语音通路（I2S3 M0）本阶段未配，仅数据/控制链路。
7. `CONFIG_BCMDHD_ANDROID_VERSION := 12` 固定写在 bcmdhd Makefile；`wl_android.c`/`wl_cfgvendor.c` 实际已编过（`wl_cfgvendor.o` 在 56 个 `.o` 里），`wl_cfgnan.c`/`wl_ext_genl.c` 对应功能未开未编。
8. `.config` 已不是旧版：第 1 轮后重新生成过，现在 `CONFIG_BCMDHD=y`/`CONFIG_RFKILL_RK=y` 等都在；`./build.sh k738` 每次会自动重跑 `rk3568_minimal_defconfig`，改动 defconfig 后直接编即可。

---

## 9. 文件索引

- 本文档：`doc/wifi蓝牙驱动移植/readme.md`（工作区副本 `out_wifi_bt/readme.md`）
- 相关文档：`doc/pcie驱动移植/readme.md`、`doc/nvme驱动移植/readme.md`、`doc/双千兆网的驱动/`、`doc/最简系统构建/readme.md`
- 参考内核：`~/ztl/kernel-zhengdianyuanzi`（5.10 vendor）：
  - `drivers/net/wireless/rockchip_wlan/`（原目录）
  - `net/rfkill/rfkill-wlan.c`、`rfkill-bt.c`
  - `arch/arm64/boot/dts/rockchip/rk3568-evb.dtsi`、`rk3568-evb1-ddr4-v10.dtsi`（`sdio_pwrseq`/`wireless_wlan`/`wireless_bluetooth`/`&sdmmc2`/`&uart8`）
- 固件与脚本：`~/ztl/external/rkwifibt/`（`firmware/broadcom/AP6398S/`、`scripts/wifibt-init.sh`、`scripts/wifibt-util.sh`、`bin/arm64/`）
- 原理图：`~/ztl/原理图/` 第 19 页 `19_ATK_RK3568_PCIE_WIFI.SchDoc`（J19、U32 MT9700HT5、U31 RS0104、RTS/CTS/32K 等）


---

## 10. 编译迭代记录

| 轮次 | 报错 | 根因 | 修复（文件） |
|---|---|---|---|
| 1（2027-01-01 11:49） | `drivers/net/wireless/rockchip_wlan/rkwifi/bcmdhd/include/linuxver.h:193:10: fatal error: net/lib80211.h: No such file or directory`（aiutils.c 首个触发） | 7.3.8 已把 `net/lib80211.h`（lib80211）整个移除；bcmdhd 只 include、不使用任何 lib80211 符号 | 删掉 `bcmdhd/include/linuxver.h` 里的 `#include <net/lib80211.h>`（原 `#if >= 2.6.29` 块，换成注释） |
| 1（预判，一并修） | `#include <asm/unaligned.h>` | 7.3.8 的 arm64 既没有 `arch/arm64/include/asm/unaligned.h`，也没有 `asm-generic/unaligned.h`，统一用 `include/linux/unaligned.h` | `dhd.h:49`、`dhd_linux.c:66`、`dbus_usb_linux.c:79` 改为 `#if LINUX_VERSION_CODE >= KERNEL_VERSION(7,0,0) → <linux/unaligned.h> #else <asm/unaligned.h>`（bcmdhd 源码里没直接调 `get_unaligned_*`，只被头文件间接包含） |
| 1（改前静态排查） | 其它 99 个“7.3.8 找不到”的头 | 逐个核对：`asm/semaphore.h`(<2.6.27)、`linux/autoconf.h`(<2.6.33)、`linux/config.h`(<2.6.0)、`linux/tqueue.h`、`linux/malloc.h`、`net/ieee80211.h`(<2.6.29)、`linux/earlysuspend.h`/`partialsuspend_slp.h`/`power/irq_history.h`/`power/sleep_monitor.h`、`dev_ril_bridge.h`、`net_stat_tizen.h`、`exynos-pci-*`、`msm_pcie.h`、`aspm_ext.h`、`platform_data/gpio-odin.h`、`wlan_plat.h`、`ctf/hndctf.h`、`nanho.h`、`wl_shim.h`、`wl_port_if.h`、`wlc_cfg.h`/`wlc_pub.h`、`dhd_{bt_interface,l2_filter,wmf_linux,psta,qmon}.h`、`bcm_osl.h`/`bcmstdlib.h` 等 | 全部位于未激活的 `#if` 分支（旧内核版本 / Android vendor / 三星 / 高通 / PCIE / USB / NDIS / EFI 宏），本次 SDIO+cfg80211+内建构建不会走到，未动 |
| 2（2027-01-01 11:58） | `net/rfkill/rfkill-bt.c:165: implicit declaration of function 'devm_gpio_request'` | 7.3.8 的 legacy GPIO（`include/linux/gpio/legacy.h`）只保留 `gpio_request()` / `devm_gpio_request_one()`，删除了 `devm_gpio_request()` | `rfkill-bt.c` 改用 `gpio_request(gpio->io, gpio->name)`（内建驱动，生命周期同 probe 后不再释放） |
| 2 | `rfkill-bt.c:362/598/601: implicit declaration of 'pinctrl_select_state'/'devm_pinctrl_get'/'pinctrl_lookup_state'` | `rfkill-bt.c` 没有显式包含 pinctrl 消费端头；旧内核经其它头间接带入 | `rfkill-bt.c` 增加 `#include <linux/pinctrl/consumer.h>`（rfkill-wlan.c 无 pinctrl/gpio 相关调用，已核对） |
| 2 | `dhd_ip.c:461/560`（宏展开自 `include/linuxver.h:394/396`）、`dhd_linux.c:12818: implicit declaration of 'del_timer'/'del_timer_sync'` | 7.3.8 `include/linux/timer.h` 已把 `del_timer()`/`del_timer_sync()` 改名为 `timer_delete()`/`timer_delete_sync()` | `linuxver.h` 的 `timer_list_compat` 适配宏加版本分支：`>= 6.16` 映射到 `timer_delete/timer_delete_sync` |
| 2 | `dhd_linux.c:380: 'VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver' undeclared` + `MODULE_INFO` static_assert 失败 | 7.3.8 的 `MODULE_IMPORT_NS(ns)` 要求参数是字符串字面量（`static_assert(sizeof(info)-1 == strlen(info))`） | `dhd_linux.c` 改为 `MODULE_IMPORT_NS("VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver")`（`>= 6.13` 分支） |
| 2 | `dhd_common.c:2520`、`bcmutils.c:4515`、`dhd_linux.c:2956/12500`、`dhd_custom_gpio.c:403` 等 `implicit declaration of 'strncpy'/'strlcpy'` | 7.3.8 `<linux/string.h>` 已不再声明 `strlcpy`（5.7 起移除）也不再声明/提供 `strncpy`；bcmdhd 共 30+ 文件在用（通过 `bcm_strncpy_s` 宏或直接调用） | 在 `bcmdhd/include/linuxver.h` 末尾加 `>= 7.0.0` 兼容块：`static inline bcmdhd_strlcpy()`（返回源串长度，同 BSD 语义）与 `bcmdhd_strncpy()`（截断并补 0），并用 `#define strlcpy/strncpy` 映射；已核对全部活跃 .c 的包含链都会经过 linuxver.h |
| 2 | `dhd_linux.c:26249: implicit declaration of 'local_clock'` | 7.3.8 需要显式 `#include <linux/sched/clock.h>`，旧内核经其它头间接带入 | `linuxver.h` 增加 `#if >= 4.0 #include <linux/sched/clock.h> #endif` |
| 2 | `dhd_linux.c:30135`（宏自 `linuxver.h:891`）、`wl_cfg80211.c` 等 `implicit declaration of 'prandom_bytes'` | 7.3.8 移除了全局 `prandom_u32()`/`prandom_bytes()`/`prandom_seed()`（`prandom.h` 只剩 `*_state` 版本）；原 `>=3.8` 分支映射已不成立 | `linuxver.h` 增加 `>=7.0.0` 分支：`RANDOM32→get_random_u32`、`RANDOM_BYTES→get_random_bytes`、`SRANDOM32(entropy)` 变为空操作 |
| 3（2027-01-01 12:02） | `wl_cfg80211.c:6541/6586/13951/17446/12948: 'struct wireless_dev' has no member named 'ssid_len'/'ssid'/'current_bss'` | 7.3.8 把 `wireless_dev` 按 iftype 拆进 `union u`（`u.client`/`u.ap`/`u.ibss`/`u.mesh`），并把 STA 的关联 BSS 挪到 `links[0].client.current_bss`；顶层只保留 `connected` 位 | `wl_cfg80211.c` 新增 `wl_wdev_ssid_len(wdev)` 按 iftype 取 ssid_len；disconnect 判断改为 `wdev->connected \|\| wl_wdev_ssid_len(wdev)`；roam-exp 事件、connect_done、down 路径改用 `wdev->u.client.ssid(_len)` |
| 3 | `wl_cfg80211.c:9511: passing argument 7 of 'wl_cfg80211_mgmt_auth_tx' makes pointer from integer` | 第 1 批把 `cfg80211_ops.mgmt_tx` 的 cookie 改成按值传，但内部静态函数 `wl_cfg80211_mgmt_auth_tx` 原型/定义仍是 `u64 *cookie` | 原型（L640）与定义（L22920）参数改为 `u64 cookie`，函数体内 `cfg80211_mgmt_tx_status(cfgdev, *cookie, ...)` 改传 `cookie` |
| 3 | `wl_cfg80211.c:10675: 'REGULATORY_IGNORE_STALE_KICKOFF' undeclared` | 7.3.8 `enum ieee80211_regulatory_flags` 删除了该标志（bit 6 空出） | `wl_config_custom_regulatory()` 两处置位加版本分支：`>= 7.0` 只保留 `REGULATORY_WIPHY_SELF_MANAGED` / `REGULATORY_CUSTOM_REG` |
| 3 | `wl_cfg80211.c:13643/13644: 'struct cfg80211_roam_info' has no member named 'channel'/'bssid'` | 7.3.8 `cfg80211_roam_info` 改为 MLD 风格 `links[]`（每链路 `addr/bssid/channel/bss`）+ `valid_links`；`valid_links==0` 时 `for_each_valid_link` 只遍历 link 0 | 单链路赋值改到 `roam_info.links[0].channel` / `.bssid`（`>= 7.0` 分支） |
| 3 | `wl_cfg80211.c:13838/13839/13841: 'struct cfg80211_connect_resp_params' has no member named 'bssid'/'bss'` | 同上，`cfg80211_connect_resp_params` 也改成 `links[0].{bssid,bss,addr,status}` | `wl_fillup_resp_params()` 改填/判断 `resp_params->links[0].bssid`、`links[0].bss`（`>= 7.0` 分支；非 MLO 时 `valid_links` 保持 0，`links[0].status` 默认 0 即 `WLAN_STATUS_SUCCESS`） |
| 3 | `wl_cfgscan.c:4217: implicit declaration of 'show_workqueue_state'` | 7.3.8 已删除该函数，`workqueue.h` 提供 `show_all_workqueues()`（`workqueue.c` 无条件定义、不导出；bcmdhd 内建 `=y` 可直接链接） | `wl_cfgscan.c` 在 `>= 7.0` 分支改调 `show_all_workqueues()`；同时删除 `wl_cfgscan_remain_on_channel()` 里已不用的 `u32 id;`（消除 unused warning） |
| 3（预判，一并修） | `wl_cfgvif.c:3681/3687: dev->ieee80211_ptr->preset_chandef` | 7.3.8 `wireless_dev` 的 `preset_chandef` 已归入 `u.ap` / `u.mesh`；这段在 `wl_cfg80211_start_ap()` 里，属于 AP/GO | 改为 `dev->ieee80211_ptr->u.ap.preset_chandef.chan` |

- 修改脚本：`cache/patch_bcmdhd_2.py`（改 `cache/bcmdhd/` 副本后拷回 WSL，4 个文件 md5 已核对一致）。
- 说明：`include/linux/wlan_plat.h` 未拷（`dhd_linux.h` 只在 `CONFIG_WIFI_CONTROL_FUNC || CUSTOMER_HW4` 时用它，本构建两个宏都未定义，走本地 `dhd_plat.h` 自带的 `struct wifi_platform_data`）；`rfkill-wlan.c` / `rfkill-bt.c` 的 include 已逐个核对，7.3.8 只缺 `linux/earlysuspend.h`，同样在未定义的 `CONFIG_HAS_EARLYSUSPEND` 分支里。
- 修改脚本：`cache/patch_bcmdhd_3.py`（改 `cache/bcmdhd/` 与 `cache/k738/` 副本后拷回 WSL：`linuxver.h`、`dhd_linux.c`、`rfkill-bt.c`，md5 已核对一致）。
- 说明：本轮输出里 dhd_linux.c / dhd_common.c / bcmutils.c / dhd_ip.c / dhd_custom_gpio.c 的 `warning:`（no previous prototype、isprint 重定义、const 丢弃等）不影响编译，本轮未动。
- 修改脚本：`cache/patch_round4.py`（改 `cache/bcmdhd/` 后拷回 WSL：`wl_cfg80211.c`、`wl_cfgscan.c`、`wl_cfgvif.c`，md5 已核对一致）。

### 第 5、6 轮（2027-01-01 19:38 ~ 19:44，SSH 直连 WSL 自动迭代至编过）

| 轮次 | 报错 | 根因 | 修复（文件） |
|---|---|---|---|
| 5（19:38） | `bcmsdh_sdmmc.c:87: error: conflicting types for 'mmc_sw_reset'; have 'int(struct mmc_host *)'`（内核 `include/linux/mmc/core.h:185` 已是 `int mmc_sw_reset(struct mmc_card *card)`） | 7.3.8 的 `mmc_sw_reset()` 参数由 `struct mmc_host *` 改为 `struct mmc_card *`（`drivers/mmc/core/core.c:2082`，仍 `EXPORT_SYMBOL`） | `bcmsdh_sdmmc.c`：`extern int mmc_sw_reset(struct mmc_card *card);`；`sdio_sw_reset()` 里 `struct mmc_host *host = sd->func[0]->card->host;` 改成 `struct mmc_card *card = sd->func[0]->card;`，调用 `mmc_sw_reset(card)` |
| 5 | `wl_cfgvif.c:3782: error: too few arguments to function 'wl_cfg80211_stop_ap'; expected 3, have 2` | 第 1 批按 7.3.8 `cfg80211_ops.stop_ap(wdev, link_id)` 给 `wl_cfg80211_stop_ap()` 加了第 3 个参数 `link_id`，但 `wl_cfg80211_start_ap()` 失败回滚分支里还有一处内部 2 参调用没跟着改 | `wl_cfgvif.c:3782`（`fail:` 分支）改为 `wl_cfg80211_stop_ap(wiphy, dev, 0);`（非 MLO，link_id=0） |
| 6（19:42） | 编译全过但链接失败：`ld: dhd_linux.o: in function 'dhd_dbg_get_system_timestamp'/'get_debug_dump_time': undefined reference to 'rtc_time64_to_tm'` | bcmdhd `linuxver.h:414` 把 `rtc_time_to_tm()` 映射到 `rtc_time64_to_tm()`（定义在 `drivers/rtc/lib.c`，`EXPORT_SYMBOL`）；本工程 `rk3568_minimal_defconfig` 里 `# CONFIG_RTC_CLASS is not set`，`drivers/rtc/lib.o` 未内建，内建 bcmdhd 链接缺符号（若为 ko 只会是 modpost 警告） | `include/linuxver.h` 的 `rtc_time_to_tm` 映射加 `>= 7.0.0` 分支：`static inline bcmdhd_rtc_time_to_tm()` 用无条件内建的 `time64_to_tm(time, 0, &t)`（`kernel/time/timeconv.c`，`obj-y`）再填 `struct rtc_time`（`tm_mon+1`、`tm_yday+1`、`tm_isdst=0`，语义同原 `rtc_time64_to_tm`），`#define rtc_time_to_tm(a,b) bcmdhd_rtc_time_to_tm(a,b)`；不改 defconfig |
| 6（结果） | — | — | `./build.sh k738` 通过：`vmlinux` 17,897,984 B、`Image`、`boot.img` 24,183,296 B、`resource.img` 6,214,656 B 均 19:44 刷新；bcmdhd 56 个 `.o` 全部编出、`System.map` 1089 个 bcmdhd 符号；0 error / 210 warning |

- 修改脚本：`cache/patch_round5.py`（`bcmsdh_sdmmc.c`、`wl_cfgvif.c`）、`cache/patch_round6.py`（`include/linuxver.h`），均经 SSH 在 WSL 内直接执行、幂等。
- 第 5 轮首次 patch 的注释误用 `\xe5\x8f\x82...` 转义写进 C 文件导致乱码，已改为纯 ASCII 注释（`/* 7.3.8: takes card instead of host */`）。
- 第 6 轮改 `linuxver.h` 触发 bcmdhd 全量重编（日志 55 条 `CC`），属预期。
- 验证命令：`grep -n "error:/|undefined reference" ~/k738_build.log`（空）、`ls -la --time-style=+%H:%M:%S kernel-7.3.8/vmlinux kernel-7.3.8/boot.img`、`aarch64-linux-gnu-nm kernel-7.3.8/vmlinux | grep -c bcmdhd`（1089）、`strings arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dtb | grep -E "vcc3v3_wifi|uart8|sdmmc2|wireless-"`。
- 备注：`rk3568-evb1-v10.dtb`（11:46 编出）已含 `vcc3v3_wifi`/`uart8-gpios`/`uart8m0-rtsn`/`sdmmc2`/`wireless-wlan`/`wireless-bluetooth`，并被 `resource.img`/`boot.itb` 打包；虽然板级 defconfig 写着 `RK_KERNEL_DTS_NAME="ztl-YM568-linux"`，但 7.3.8 树里没有该 dts，`k738` 实际编的是 `rk3568-evb1-v10.dts`（日志：`make ... rk3568-evb1-v10.img`、`mk-fitimage ... rk3568-evb1-v10.dtb`）。
- 19:48 已跑 `./build.sh updateimg-linux` 重打整包：`output/linux-updateimg/update.img`（854,450,762 B，`boot.img`=19:44 新 FIT 内核，`system.img`=12-17 的旧 buildroot rootfs，尚未含固件），`output/linux-7.3.8/update.img` 是指向它的符号链接；烧录用 `output/firmware/` 下对应 `update.img`/`boot.img` 时注意 `output/firmware/update.img` 仍指向旧的 `output/update/Image/update.img`（不存在），请直接用 `output/linux-updateimg/update.img`。

### 第 7 步（2027-01-01 20:03）：固件与用户态落入 buildroot rootfs、重打 update.img

| 项 | 内容 |
|---|---|
| 配置 | `buildroot/configs/rockchip_rk3568_defconfig` 末尾原“Disable WiFi/BT userspace stack”块改为：`BR2_PACKAGE_RKWIFIBT=y`、`BR2_PACKAGE_BLUEZ5_UTILS=y` + `_DEPRECATED`/`_CLIENT`/`_TOOLS`、`BR2_PACKAGE_WPA_SUPPLICANT=y` + `_NL80211`/`_CLI`/`_PASSPHRASE`；`RKWIFIBT_APP`/`BLUEZ_ALSA`/`HOSTAPD` 保持关。`#include` 的 `wifibt/*.config` 会让 `AP_SUPPORT`/`EAP`/`AUTOSCAN`/`WPA_CLIENT_SO`/`WPA3` 等一并生效（可接受） |
| 固件 | 拷入 `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/usr/lib/firmware/`：`fw_bcmdhd.bin`(645610) ← `fw_bcm4359c0_ag.bin`、`nvram.txt`(5861) ← `nvram_ap6398s.txt`、`BCM4359C0.hcd`(76629) ← `bt/BCM4359C0.hcd`；rootfs 中 `/lib → usr/lib`，板上即 `/lib/firmware/*` |
| init | 新增 `fs-overlay/etc/init.d/S45wifibt`(0755)：unblock bluetooth rfkill → 后台 `brcm_patchram_plus1 --enable_hci --no2bytes --use_baudrate_for_download --tosleep 200000 --baudrate 1500000 --patchram /lib/firmware/ /dev/ttyS8 &`；不用官方 wifibt-init.sh（`set -e` + `insmod bcmdhd.ko` 对内建驱动会失败退出） |
| 构建 | `./build.sh rootfs`（19:59~20:02，ROOTFS_EXIT=0）：新编 `libical`/`bluez5_utils 5.77`/`rkwifibt 1.0.0`/`wpa_supplicant 2.10` 等，`rootfs.ext2` 843,055,104 B（20:02:10）、`rootfs.squashfs` 309,698,560 B（20:02:22） |
| 验证 | `debugfs` 查新 `rootfs.ext2`：`/usr/lib/firmware/{fw_bcmdhd.bin,nvram.txt,BCM4359C0.hcd}`、`/etc/init.d/{S45wifibt,S40bluetoothd}`、`/usr/bin/{brcm_patchram_plus1,dhd_priv,hciconfig,hcitool,bluetoothctl}`、`/usr/sbin/{wpa_supplicant,wpa_cli,wpa_passphrase}`、`/usr/libexec/bluetooth/bluetoothd` 全部在位 |
| 整包 | `./build.sh updateimg-linux`（20:03:16，UPD_EXIT=0）：`output/linux-updateimg/update.img` = **874,373,706 B**（旧 854,450,762）；`output/linux-7.3.8/update.img` 符号链接指向它；`boot.img`=19:44 FIT 内核，`system.img`=20:02 rootfs.ext2 |
| 脚本 | 本地 `cache/patch_rootfs_wifibt.py`，经 SSH 执行于 WSL（幂等）；WSL 侧 `/tmp/patch_rootfs_wifibt.py` |
| 关键认知 | 因为 `CONFIG_BCMDHD_REQUEST_FW=y`（`DHD_LINUX_STD_FW_API`），bcmdhd 实际用 `request_firmware("fw_bcmdhd.bin"/"nvram.txt")` 从 `/lib/firmware/` 取，不是 defconfig 里写的 `/vendor/etc/firmware/`（该路径只在非 STD_FW_API 编译分支使用） |

### 第 8 步（2027-01-01 21:22~21:33）：改按 Realtek RTL8821AE（PCIe）方案

| 项 | 内容 |
|---|---|
| 依据 | 用户确认参考内核只有 `kernel-zhengdianyuanzi`（5.10.226），WiFi 模块是 Realtek RTL8821AE（PCIe x1）；引脚表确认 J19 的 PCIe 信号与 W_DISABLE1/2（GPIO0_C0/C1，低有效、10K 上拉到 VCC3V3_WIFI） |
| 驱动 | 7.3.8 树内 `drivers/net/wireless/realtek/rtlwifi/rtl8821ae`（`config RTL8821AE`，depends on PCI，select RTLWIFI/RTLWIFI_PCI/RTLBTCOEXIST） |
| defconfig 改 | 删 `CONFIG_WL_ROCKCHIP`/`CONFIG_BCMDHD*`/`CONFIG_AP6XXX`；加 `CONFIG_RTL8821AE=y`（`CONFIG_PCI/PCIE_ROCKCHIP_DW_HOST/PHY_ROCKCHIP_NANENG_COMBO_PHY` 原有）。`CONFIG_MMC_DW*` 保留未动 |
| DTS 改（`rk3568-evb1-v10.dts`） | `&pcie2x1 { pinctrl-names="default"; pinctrl-0=<&pcie20m2_pins>; vpcie3v3-supply=<&vcc3v3_wifi>; status="okay"; }`；`&gpio0` 加 2 个 gpio-hog（RK_PC0/RK_PC1，ACTIVE_HIGH，`output-low`，line-name `wifi_disable1/2`）；`&gpio3` 加 gpio-hog（RK_PD5 `output-high`，line-name `wl_reg_on`）；删除 `sdio_pwrseq` 与 `wireless_wlan` 节点；`&sdmmc2` 改 `status="disabled"`；combphy2 保持 okay 并更新注释；`wireless_bluetooth`/`uart8` 未动 |
| 固件 | 从 `http://deb.debian.org/debian/pool/non-free-firmware/f/firmware-nonfree/firmware-realtek_20261124-1_all.deb`（4.3MB）解出 `usr/lib/firmware/rtlwifi/rtl8821aefw{,_29,_wowlan}.bin`（28984/28348/19858），拷入 `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/usr/lib/firmware/rtlwifi/` |
| 脚本 | 本地 `cache/patch_round8_rtl8821ae.py`（幂等），经 SSH 在 WSL `/tmp/patch_round8_rtl8821ae.py` 执行 |
| 内核编译 | `./build.sh k738` 21:27 结束（BUILD_EXIT=0，0 error，1 warning）：`.config` 里 `RTL8821AE=y/RTLWIFI=y/RTLWIFI_PCI=y/RTLBTCOEXIST=y`，无 `BCMDHD`；`rtl8821ae/*.o` 10 个；`System.map` 141 个 rtl8821ae 符号（`rtl_pci_probe`、`rtl8821ae_hal_ops` 等）；DTB 含 `wifi_disable1/2`、`wl_reg_on`、`pcie20m2-pins`；`Image`/`vmlinux`/`boot.img` 21:25~21:26 |
| rootfs | `./build.sh rootfs` 21:29:07 成功（ROOTFS_EXIT=0），`debugfs` 确认 `/usr/lib/firmware/rtlwifi/` 三个固件在位（rootfs.ext2 843,055,104 B） |
| 整包 | `./build.sh updateimg-linux` 21:31:34 成功（UPD_EXIT=0）：`output/linux-updateimg/update.img` = **873,544,266 B**（md5 `2f2d1e8907fa781fb823271f542ad2d4`；包内 boot.img 0x1645e00=23,354,880、system.img 0x32400000=843,000,000） |
| 桌面副本 | 已复制为 `C:/Users/Administrator/Desktop/update_rtl8821ae.img`（873,544,266 B，21:33），供 RKDevTool 选择烧录；原 `Desktop\update.img` 未动 |
| 备注 | 旧 bcmdhd 目录、rfkill-bt/wlan、bcmdhd 固件、`S45wifibt` 均保留未删；RTL8821AE 无 BT，后续蓝牙方案待确认 |

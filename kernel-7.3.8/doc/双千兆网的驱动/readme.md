# 双千兆网驱动移植记录（kernel-7.3.8）

> 平台：RK3568（ztl-YM568 / ALIENTEK ATK-RK3568 参考原理图）双路 RGMII 千兆网
> 主线内核：`~/ztl/kernel-7.3.8`；参考工程：`~/ztl/kernel-5.10`（`ztl-YM568-linux.dts`）
> 原理图：`~/ztl/原理图/ATOMPI-CA1_V1.1.1.pdf`（15/16 页 NET0/NET1，10/12/14 页 VCCIO 域）
> 更新：2026-12-31（第 13 次：**YT8531 `.read_status` 补丁已编译烧录并实测验证通过**——eth1/eth0 均打印 `link up, ssr 0x7c20 (auto-downgraded)` → `Link is Up - 100Mbps/Full`、`eth0` 触发上游 `Downshift occurred from negotiated speed 1Gbps to actual speed 100Mbps, check cabling!`，`eth1` RX/TX 正常增长、`eth0` 拿 192.168.3.6 也通 → 不再把 100M 降级链路误报成 1G；两路都降级说明当前网线/路由器口都只支持 100M，待换 4 对全通千兆线复测 `speed=1000`，见 §8.20 七；第 12 次：**驱动补丁已改**——`drivers/net/phy/motorcomm.c` 给 YT8531 新增 `yt8531_read_status()` 并在表项挂 `.read_status`，读 PHY specific status（reg 0x11）的 link/speed/duplex/DOWNGRADE 位报告真实速度，解决 `genphy_read_status` 把 100M 降级链路误报成 1G 的问题；改动明细、回滚、编译验证见 §8.20，§8.3 已登记，待重编译烧录验证；第 11 次：**根因找到——链路物理上只支持 100M**。旧固件 5.10 上强制广播 1000M 后实测：对端路由器 `reg10=0x0C00`（广播 1000F/H）、PHY 自动降级 `reg11=0x7C20`（speed=100M、bit5 `DOWNGRADE=1`）、`0x14=0x082C`（降级使能）；7.3.8 的 YT8531 驱动条目**没有 `.read_status`**，走 `genphy_read_status` 按对端广告位误报 `Link is Up - 1Gbps/Full`，于是 MAC 按 1G 配（`MAC_CONFIG=0x08072203`、125M 时钟）而 PHY 实际 100M 降级 → 之前看到的所有“1G 链路 Up 但 RX/TX 双零”都由此而来；换一根 4 对全通的 Cat5e/Cat6 网线/端口即可。驱动侧待补 `.read_status`（读 reg 0x11），见 §8.19；第 10 次：COM4 串口在 7.3.8 上实测——**100M 通、1G 双向全断**（不只有 RX=0，TX 在对端也看不到）；PHY/MAC 延时、反相、LM/PHY 回环全无效；三方核对源码与旧 5.10 基线，`RXQ_CTRL0=0` 与 LM 回环两条旧判据被推翻，IO 域 DTS 已齐；下一步：旧固件强制 1G 二分 + DTS `clock_in_out="output"` 对照，见 §8.18；第 9 次：时钟/引脚复用正常、MAC 内部回环（LM=1）下 RX 仍 0 → 锁定 MAC 内部 RX，唯一异常 `GMAC_RXQ_CTRL0=0`，给出 RE=0 写 0xA0 + HW_FEATURE + 5.10 基线验证，见 §8.17；第 8 次：PC 无板子 ARP、`RXQ_CTRL0` 直写不生效，给出 MAC 内部回环（LM bit12）+ clk_summary + pinmux 判定方案，见 §8.16；第 7 次：MMC 判读 RX 全 0（帧没到 MAC）、TX 正常、`GMAC_RXQ_CTRL0=0` 异常，给出 A/B/C/D 在线实验（devmem 手工使能 RXQ0 + 扫 tx/rx_delay + 5.10 基线），见 §8.15；第 6 次：`rgmii-id` 生效验证（CON0=0、CON1=0x13、MAC_CONFIG=0x08072203）但 RX 仍 0，见 §8.14；第 5 次：定位 RX 不通根因——主线 motorcomm 在 `rgmii` 下清了 YT8531 默认 2ns RXC 延时，改 `phy-mode = "rgmii-id"`，见 §8.13；第 4 次：文首新增「驱动流程总览」流程图与流程-文件对照；第 3 次：开启 7.3.8 网卡内核配置并同步 4 份 defconfig）

---

## 驱动流程总览（先看这里）

> 源码路径均相对 `kernel-7.3.8/`（参考工程另注明）。整体脉络：
> **设备树 → pinctrl/时钟/电源 → platform 匹配 → dwmac-rk → stmmac → MDIO/PHY → netdev → 链路 → 收发**。
> 图 1 是初始化流程，图 2 是运行时收发，表 1 把每一步对应到入口函数与源码文件。

### 图 1：驱动初始化流程（上电 → eth0 / eth1 可通信）

```text
上电 / 内核启动
  |
  v
[1] 设备树描述硬件（DTS -> dtb）：两路 GMAC + MDIO + PHY@1 + 125MHz 输入时钟 + 复位 GPIO
    文件: arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts    板级: &gmac0/&gmac1/&mdio0/&mdio1/phy@1/gmac0_clkin/gmac1_clkin
          arch/arm64/boot/dts/rockchip/rk3568.dtsi           gmac0@fe2a0000 + mdio0
          arch/arm64/boot/dts/rockchip/rk356x-base.dtsi      gmac1@fe010000 + mdio1
          arch/arm64/boot/dts/rockchip/rk3568-pinctrl.dtsi   gmac0_* / gmac1m1_* 引脚组
  |
  v
[2] 基础资源就绪：pinctrl 复用、时钟树、RK809 电源与 IO 域
    文件: drivers/base/pinctrl.c + drivers/pinctrl/core.c + drivers/pinctrl/pinctrl-rockchip.c   pinctrl-0 引脚复用
          drivers/clk/clk-fixed-rate.c                            gmac0_clkin / gmac1_clkin = 125MHz 固定时钟
          drivers/clk/rockchip/clk-rk3568.c                     mux_gmac0_p / SCLK_GMAC0 / SCLK_GMAC0_RX_TX
          drivers/clk/clk-conf.c + drivers/clk/clk.c            assigned-clocks / assigned-clock-parents / rates
          drivers/mfd/rk8xx-core.c + drivers/regulator/rk808-regulator.c   vcc_1v8 / vcc_3v3
          drivers/soc/rockchip/io-domain.c                      vccio4=1.8V, vccio6=1.8V, vccio5=3.3V -> GRF
  |
  v
[3] platform 总线匹配：compatible = "rockchip,rk3568-gmac" -> rk_gmac_probe()
    文件: drivers/of/platform.c + drivers/base/platform.c       of_platform_populate -> platform_device -> 驱动 match
          stmmac/dwmac-rk.c                                     rk_gmac_probe / rk_gmac_setup / rk_gmac_clk_init
          stmmac/stmmac_platform.c                              stmmac_get_platform_resources / devm_stmmac_probe_config_dt
          drivers/mfd/syscon.c                                  GRF syscon（RGMII 延时寄存器）
  |
  v
[4] stmmac 控制器初始化：devm_stmmac_pltfr_probe() -> stmmac_dvr_probe()
    文件: stmmac/stmmac_main.c       stmmac_dvr_probe / stmmac_hw_init
          stmmac/dwmac4_core.c       DWMAC4 MAC 硬件操作表 (hw->mac)
          stmmac/hwif.c              寄存器读写 / 硬件功能表
  |
  v
[5] MDIO 总线与 PHY 发现：stmmac_mdio_register() -> of_mdiobus_register()
    文件: stmmac/stmmac_mdio.c        stmmac_mdio_register（注册 mdio0 / mdio1）
          drivers/net/mdio/of_mdio.c   __of_mdiobus_register（解析 mdio 子节点 reg = <1>）
          drivers/net/mdio/fwnode_mdio.c  fwnode_mdiobus_register_phy
          drivers/net/phy/mdio_bus.c   __mdiobus_register
          drivers/net/phy/phy_device.c get_phy_device（经 MDIO 读 PHY ID 0x4f51e91b）/ phy_device_register
          drivers/net/phy/mdio_device.c 读取 reset-gpios / reset-assert-us / reset-deassert-us
  |
  v
[6] PHY 驱动匹配：phy_probe() -> Motorcomm YT8531C
    文件: drivers/net/phy/motorcomm.c  yt8531_phy_driver / yt8531_config_init（PHY_ID_YT8531 = 0x4f51e91b）
          drivers/net/phy/phy_device.c  phy_probe -> phy_device_reset（释放复位）-> phy_init_hw
          drivers/net/phy/mdio_device.c mdio_device_reset（GPIO2_D3 / GPIO2_D1，20ms / 100ms）
          drivers/gpio/gpio-rockchip.c  复位 GPIO 输出
  |
  v
[7] phylink 实例 + 注册 netdev：eth0 / eth1 出现（probe 末尾）
    文件: stmmac/stmmac_main.c       stmmac_phylink_setup -> phylink_create；register_netdev
          drivers/net/phy/phylink.c   phylink_create（回调 stmmac_phylink_mac_ops）
          net/core/dev.c              register_netdev
  |
  v
[8] 打开网口：ip link set eth0 up -> stmmac_open()
    顺序: stmmac_setup_dma_desc -> pm_runtime_resume_and_get -> stmmac_init_phy
          -> stmmac_hw_setup -> phylink_start -> stmmac_request_irq
    文件: stmmac/stmmac_main.c       stmmac_open / stmmac_init_phy / stmmac_hw_setup
          drivers/net/phy/phylink.c   phylink_fwnode_phy_connect -> phy_attach_direct；phylink_start
          drivers/net/phy/phy_device.c phy_attach_direct / phy_init_hw
          drivers/net/phy/phy.c        phy_start / phy_start_aneg / phy_start_machine
          stmmac/dwmac4_dma.c         DMA 软复位 / 通道使能
          stmmac/dwmac4_core.c        MAC 初始化
  |
  v
[9] 链路建立（1000M Full）并进入运行态（见图 2）
    文件: drivers/net/phy/phy.c        phy_state_machine（轮询 / 中断）
          drivers/net/phy/phylink.c   链路解析 -> mac_link_up -> netif_carrier_on
          stmmac/stmmac_main.c        stmmac_mac_link_up（配置 MAC 速率 / 双工）
          stmmac/dwmac4_core.c        写 MAC 配置寄存器
```

> 上图中 `stmmac/` 是 `drivers/net/ethernet/stmicro/stmmac/` 的缩写。

### 图 2：运行时收发数据路径

```text
发送 TX:
  用户态 write()/send()                                   net/socket.c
    -> 协议栈                                              net/ipv4/tcp_output.c / udp.c / ip_output.c
    -> dev_queue_xmit() -> ndo_start_xmit                 net/core/dev.c
    -> stmmac_xmit()                                       stmmac/stmmac_main.c
    -> 填 TX 描述符 / 启动 DMA / 写寄存器                   dwmac4_descs.c / dwmac4_dma.c / hwif.c
    -> GMAC -> RGMII(TXCLK/TXD/TXEN) -> YT8531C -> 网线

接收 RX:
  网线 -> YT8531C -> RGMII(RXCLK/RXD/RXDV) -> GMAC
    -> 中断: stmmac_interrupt() -> stmmac_dma_interrupt()   stmmac/stmmac_main.c
    -> NAPI: net/core/dev.c -> stmmac_napi_poll_rx / rxtx   stmmac/stmmac_main.c
    -> stmmac_rx(): 读 RX 描述符 -> 构造 skb                stmmac/stmmac_main.c + dwmac4_descs.c
    -> netif_receive_skb() / napi_gro_receive()            net/core/dev.c
    -> ip_rcv() -> 上层协议 / socket                       net/ipv4/ip_input.c + net/socket.c

控制/调试:
  ip link / ethtool -> net/ethtool/ioctl.c -> stmmac_ethtool_ops   stmmac/stmmac_ethtool.c
  PHY 寄存器读写 / 自检                                     drivers/net/phy/mdio_bus.c、phy_device.c、stmmac_selftests.c
```

### 表 1：流程步骤 ↔ 入口函数 ↔ 文件（均在 `kernel-7.3.8/` 下）

| # | 流程 | 入口 / 关键函数 | 文件 | 作用 |
|---|---|---|---|---|
| 1 | 设备树 | `gmac0`/`gmac1`、`mdio0`/`mdio1`、`ethernet-phy@1`、`gmac0_clkin`/`gmac1_clkin` 节点 | `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`、`rk3568.dtsi`、`rk356x-base.dtsi`、`rk3568-pinctrl.dtsi` | 描述两路 GMAC、引脚、PHY 地址、复位、时钟 |
| 2 | 平台设备创建 | `of_platform_default_populate_init()` → `of_platform_populate()` | `drivers/of/platform.c`、`drivers/base/platform.c` | dtb 节点转成 platform_device，按 compatible 匹配驱动 |
| 3 | 引脚复用 | `pinctrl_bind_pins()` → `pinctrl_select_state()` → `rockchip_set_mux()` | `drivers/base/pinctrl.c`、`drivers/pinctrl/core.c`、`drivers/pinctrl/pinctrl-rockchip.c` | 应用 `pinctrl-0`，把 `gmac0_*` / `gmac1m1_*` 切到 RGMII/MDIO/CLKINOUT |
| 4 | 时钟 | `of_clk_set_defaults()`、`clk_set_parent()`、`mux_gmac0_p` / `SCLK_GMAC0` | `drivers/clk/clk-conf.c`、`drivers/clk/clk.c`、`drivers/clk/clk-fixed-rate.c`、`drivers/clk/rockchip/clk-rk3568.c` | `gmac*_clkin` 125MHz 固定时钟；`SCLK_GMACx` 选 PHY 输入；`assigned-clock*` 生效 |
| 5 | 电源 / IO 域 | RK809 regulator probe、`rockchip_iodomain_probe()` → `rk3568_iodomain_write()` | `drivers/mfd/rk8xx-core.c`、`drivers/regulator/rk808-regulator.c`、`drivers/regulator/core.c`、`drivers/soc/rockchip/io-domain.c` | 输出 `vcc_1v8`/`vcc_3v3`；把 `vccio4/5/6` 电压写入 GRF，保证 1.8V / 3.3V IO 域正确（需 `CONFIG_ROCKCHIP_IODOMAIN`） |
| 6 | Rockchip glue | `rk_gmac_probe()` → `rk_gmac_setup()` / `rk_gmac_clk_init()` / `rk3568_set_to_rgmii()` → `devm_stmmac_pltfr_probe()` | `stmmac/dwmac-rk.c`、`stmmac/stmmac_platform.c` | 匹配 `rockchip,rk3568-gmac`；解析 DT 资源；配 GRF 的 RGMII 延时、`clock_in_out="input"` |
| 7 | stmmac probe | `stmmac_dvr_probe()` → `stmmac_hw_init()` | `stmmac/stmmac_main.c`、`stmmac/stmmac_platform.c`、`stmmac/dwmac4_core.c`、`stmmac/hwif.c` | 分配 netdev、初始化 DWMAC4 操作表、DMA/队列能力、时钟与复位 |
| 8 | MDIO / PHY 发现 | `stmmac_mdio_register()` → `of_mdiobus_register()` → `__of_mdiobus_register()` → `fwnode_mdiobus_register_phy()` → `get_phy_device()` → `phy_device_register()` | `stmmac/stmmac_mdio.c`、`drivers/net/mdio/of_mdio.c`、`drivers/net/mdio/fwnode_mdio.c`、`drivers/net/phy/mdio_bus.c`、`drivers/net/phy/phy_device.c`、`drivers/net/phy/mdio_device.c` | 注册 `mdio0`/`mdio1`；按 `reg = <1>` 建 PHY 设备；读 PHY ID；取得复位 GPIO 与时序 |
| 9 | PHY 驱动 | `phy_probe()` → `phy_device_reset()` → `yt8531_config_init()` | `drivers/net/phy/motorcomm.c`、`drivers/net/phy/phy_device.c`、`drivers/gpio/gpio-rockchip.c` | 匹配 YT8531C；释放复位（GPIO2_D3/GPIO2_D1）；YT8531 初始化 |
| 10 | phylink / netdev | `stmmac_phylink_setup()` → `phylink_create()`；`register_netdev()` | `stmmac/stmmac_main.c`、`drivers/net/phy/phylink.c`、`net/core/dev.c` | 创建 phylink 实例；注册 `eth0` / `eth1` |
| 11 | 网口 up | `stmmac_open()` → `stmmac_init_phy()` → `stmmac_hw_setup()` → `phylink_start()` → `stmmac_request_irq()` | `stmmac/stmmac_main.c`、`drivers/net/phy/phylink.c`、`drivers/net/phy/phy_device.c`、`drivers/net/phy/phy.c`、`stmmac/dwmac4_dma.c`、`stmmac/dwmac4_core.c` | 连接 PHY、初始化 MAC/DMA、启动 PHY 状态机与 NAPI/中断 |
| 12 | 链路建立 | `phy_state_machine()` → `phylink` 解析 → `stmmac_mac_link_up()` | `drivers/net/phy/phy.c`、`drivers/net/phy/phylink.c`、`stmmac/stmmac_main.c`、`stmmac/dwmac4_core.c` | 自协商 1000M Full；配置 MAC 速率/双工；`netif_carrier_on()` |
| 13 | TX | `dev_queue_xmit()` → `stmmac_xmit()` → `dwmac4_set_tx_owner()` → DMA | `net/socket.c`、`net/ipv4/*`、`net/core/dev.c`、`stmmac/stmmac_main.c`、`stmmac/dwmac4_descs.c`、`stmmac/dwmac4_lib.c`、`stmmac/dwmac4_dma.c`、`stmmac/hwif.c` | 协议栈 skb 经 TX 描述符/DMA 发给 MAC |
| 14 | RX | `stmmac_interrupt()` → NAPI (`stmmac_napi_poll_rx`/`rxtx`) → `stmmac_rx()` → `netif_receive_skb()` | `stmmac/stmmac_main.c`、`net/core/dev.c`、`net/ipv4/ip_input.c`、`stmmac/dwmac4_descs.c` | 中断收包、NAPI 轮询、上交协议栈 |
| 15 | 控制 / 调试 | `ethtool` ioctl、`ip`；寄存器/自检 | `net/ethtool/ioctl.c`、`stmmac/stmmac_ethtool.c`、`stmmac/stmmac_selftests.c`、`net/ipv4/devinet.c` | 查询速率/链路、自检、配置 IP |

---

## 0. 当前进度

| 步骤 | 内容 | 状态 |
|---|---|---|
| 1 | 核对两路网口 IO、供电/IO 域，写 IO 表 | ✅ 本文 §2 |
| 2 | 列出参考内核（5.10）网口驱动文件及作用 | ✅ 本文 §4 |
| 3 | 确定 PHY 型号与 PHY 地址 | ✅ 本文 §5 |
| 4 | 检查时钟配置（PHY 125M → MAC、DT 时钟树） | ✅ 本文 §6 |
| 5 | 检查电源配置（IO 域、PHY 供电、复位 GPIO） | ✅ 本文 §7 |
| 6 | 移植 7.3.8 设备树（DTS 已改，非 C 改动见 §8） | ✅ 三轮修完：PHY 复位（§8.6）、CLKOUT125（§8.7）后 DMA 复位/`hw_setup` 通过，两路均已 link up 1Gbps/Full（§8.8） |
| 7 | 开 7.3.8 网卡内核配置（`.config` + defconfig + A/B/C 同步） | ✅ 本文 §8.5 |
| 8 | 编译烧录、实测 ping/iperf | ✅ 根因确认（§8.19）：**物理链路只能 100M**（强制广告 1000M 后 `reg11=0x7C20` speed=100M + `DOWNGRADE=1`，对端 `reg10=0x0C00`）；7.3.8 YT8531 无 `.read_status`，`genphy_read_status` 误报 1G → MAC/PHY 速率错配 → 1G 下双向全零；驱动侧已补 `yt8531_read_status()` 读 reg 0x11（§8.20，待重编译烧录验证）；换 4 对全通网线/口即可跑千兆 |
| 9 | 上板调试：PHY 复位（§8.6）、CLKOUT125（§8.7）、link up（§8.8） | ✅ 第三次烧录：DMA 复位失败消失，eth0/eth1 均能 1Gbps/Full link up；剩收发验证 |

---

## 1. 硬件概况

> **Linux 网口名与物理口对应（2026-12-30 实测确认，别再按序号猜）**：
> - 原理图 **NET0 / J3 / U12 / `&gmac0`（`fe2a0000`，MDIO `stmmac-0`）** → Linux **`eth1`**
> - 原理图 **NET1 / J4 / U15 / `&gmac1`（`fe010000`，MDIO `stmmac-1`）** → Linux **`eth0`**
>
> 驱动 probe 顺序是 `fe010000`（gmac1）先注册成 `eth0`、`fe2a0000`（gmac0）后注册成 `eth1`，与原理图 NET0/NET1 正好反着。下文按「网口 0 = 原理图 NET0 = `&gmac0` = eth1」「网口 1 = 原理图 NET1 = `&gmac1` = eth0」叙述；测试时以 `dmesg` 里的 `fe010000.ethernet eth0` / `fe2a0000.ethernet eth1` 为准。若想固定成 `eth0`=NET0，可在根节点加 `aliases { ethernet0 = &gmac0; ethernet1 = &gmac1; };`（本次未加，避免和当前测试结果对不上）。

| 项 | 网口 0（NET0：`&gmac0` / U12 / J3 —— Linux **eth1**） | 网口 1（NET1：`&gmac1` / U15 / J4 —— Linux **eth0**） | 依据 |
|---|---|---|---|
| SoC 控制器 | GMAC0 `ethernet@fe2a0000`（DWMAC 4.20a） | GMAC1 `ethernet@fe010000` | `rk3568.dtsi` / `rk356x-base.dtsi`；Linux 下分别枚举为 `eth1` / `eth0` |
| PHY 芯片 | U12 **YT8531C**（Motorcomm，PHY ID `0x4f51e91b`） | U15 **YT8531C** | 原理图 15/16 页 |
| RJ45 | J3（带网络变压器，TX/RX 4 对差分） | J4 | 原理图 15/16 页 |
| PHY 地址 | **0x01**（硬件 strap 决定，见 §5） | **0x01**（硬件 strap 决定，见 §5） | 原理图及走线核对 |
| PHY 25MHz | 本地无源晶振 X2（25M，两侧 6pF） | 本地无源晶振 X3（25M） | 不占 SoC 时钟脚 |
| RGMII 125MHz 时钟 | PHY CLKOUT(35) → R145 100Ω → GMAC0_MCLKINOUT（GPIO2_C2） | PHY CLKOUT(35) → R171 100Ω → GMAC1_MCLKINOUT_M1（GPIO4_C1） | 原理图标注 `MAC <------ PHY`，故 `clock_in_out = "input"` |
| PHY 复位 | PHYRSTB(12) ← R142 0Ω ← `GMAC0_RSTn` = **GPIO2_D3** | PHYRSTB(12) ← R168 0Ω ← `GMAC1_RSTn` = **GPIO2_D1** | 原理图 14 页坐标对齐 |
| PHY 中断 | INT(31) → `GMAC0_INT/PMEB` = **GPIO2_D2** | INT(31) → `GMAC1_INT/PMEB` = **GPIO2_D0** | 原理图 14 页；本阶段未用，先轮询 |
| MDIO 总线 | 独立 `mdio0`（GMAC0 自带） | 独立 `mdio1`（GMAC1 自带） | 两颗 PHY 地址相同也不冲突 |

---

## 2. IO 表

### 2.1 供电与 IO 域

**两路 PHY 没有 GPIO 控制的供电使能脚**（不是 `vcc3v3_lcd0_n` 那种 load switch）。软件要保证的是 **IO 域电压、PHY 复位时序**以及 **IO 域驱动真正生效**（见 §7）。

| 电源/IO 域 | 电压 | 来源与路径 | 谁用 | 软件侧配置 |
|---|---|---|---|---|
| **VCCIO4** | **1.8V** | PMIC `vcc_1v8` → SoC VCCIO4 | GMAC0 的 RGMII/MDIO/CLKINOUT 引脚（GPIO2_A3~C4） | `vccio4-supply = <&vcc_1v8>`（已存在） |
| **VCCIO6** | **1.8V** | PMIC `vcc_1v8` → SoC VCCIO6 | GMAC1 的 RGMII/MDIO/CLKINOUT 引脚（GPIO4_A0~C1、GPIO3_D6/D7） | `vccio6-supply = <&vcc_1v8>`（已存在） |
| **VCCIO5** | **3.3V** | `VCC_3V3` → SoC VCCIO5 | 复位/中断 GPIO：GPIO2_D0~D3 | `vccio5-supply = <&vcc_3v3>`（已存在） |
| **VCCIO_PHY0 / VCCIO_PHY1** | **1.8V（默认）** | `VCC_1V8` → L12 / L16（120Ω@2A）→ VCCIO_PHYx；3.3V 选项 R144 / R170（510Ω）**DNP** | PHY 的 RGMII 侧 IO、MDC/MDIO、CLKOUT125 | 必须与 SoC 侧 VCCIO4 / VCCIO6 同电压；原理图默认 1.8V |
| **VCC3V3_PHY0 / VCC3V3_PHY1** | 3.3V | `VCC3V3_SYS` → L11 / L13（120Ω@2A，配 C261~C263 等去耦） | PHY AVDD33 / DVDD33 | 无 GPIO 开关，`vcc3v3_sys` 上电即有 |
| **VDD10_PHY0 / VDD10_PHY1** | 1.0V | YT8531C 内部 LDO 从 REG_OUT(30) 输出（C267/C270 10uF 等） | PHY AVDD10 / DVDD10 / DVDD_RG | 无外部电源、无 GPIO |

### 2.2 网口 0：GMAC0 ↔ PHY0（U12）↔ J3

引脚来自 7.3.8 `rk3568-pinctrl.dtsi` 的 `gmac0_*` 组（M0 引脚），PHY 脚号为 YT8531C：

| 信号（网络名） | SoC 引脚 | Pinmux | 7.3.8 pinctrl 组 | PHY 引脚 | 说明 |
|---|---|---|---|---|---|
| GMAC0_MDC | GPIO2_C3 | 2 | `gmac0_miim` | 13 MDC | MDIO 时钟 |
| GMAC0_MDIO | GPIO2_C4 | 2 | `gmac0_miim` | 14 MDIO | MDIO 数据 |
| GMAC0_TXD0 | GPIO2_B3 | 1 | `gmac0_tx_bus2` | 18 TXD0 | RGMII 发送 |
| GMAC0_TXD1 | GPIO2_B4 | 1 | `gmac0_tx_bus2` | 17 TXD1 | RGMII 发送 |
| GMAC0_TXD2 | GPIO2_A6 | 2 | `gmac0_rgmii_bus` | 16 TXD2 | RGMII 发送 |
| GMAC0_TXD3 | GPIO2_A7 | 2 | `gmac0_rgmii_bus` | 15 TXD3 | RGMII 发送 |
| GMAC0_TXEN | GPIO2_B5 | 1 | `gmac0_tx_bus2` | 19 TXCTL | 发送使能 |
| GMAC0_TXCLK | GPIO2_B0 | 2 | `gmac0_rgmii_clk` | 20 TXCLK | 由 PHY 提供 125M（input 模式） |
| GMAC0_RXD0 | GPIO2_B6 | 1 | `gmac0_rx_bus2` | 25 RXD0 | RGMII 接收 |
| GMAC0_RXD1 | GPIO2_B7 | 2 | `gmac0_rx_bus2` | 24 RXD1 | RGMII 接收 |
| GMAC0_RXD2 | GPIO2_A3 | 2 | `gmac0_rgmii_bus` | 23 RXD2 | RGMII 接收 |
| GMAC0_RXD3 | GPIO2_A4 | 2 | `gmac0_rgmii_bus` | 22 RXD3 | RGMII 接收（上电同时是 PHYAD0 strap） |
| GMAC0_RXDV_CRS | GPIO2_C0 | 2 | `gmac0_rx_bus2` | 26 RXCTL | 接收有效（同时是 PHYAD2 strap） |
| GMAC0_RXCLK | GPIO2_A5 | 2 | `gmac0_rgmii_clk` | 27 RXCLK | 接收时钟（同时是 PHYAD1 strap） |
| GMAC0_MCLKINOUT | GPIO2_C2 | 2 | `gmac0_clkinout` | 35 CLKOUT → R145 100Ω | PHY 输出的 125M 参考时钟，**input 模式** |
| **GMAC0_RSTn** | **GPIO2_D3** | GPIO | `gpio2 RK_PD3` | 12 PHYRSTB（经 R142 0Ω） | 复位，低有效；VCCIO5=3.3V |
| GMAC0_INT/PMEB | GPIO2_D2 | GPIO | `gpio2 RK_PD2`（未用） | 31 INT | 可选中断；主线可轮询不接 |

### 2.3 网口 1：GMAC1 ↔ PHY1（U15）↔ J4

引脚来自 7.3.8 `rk3568-pinctrl.dtsi` 的 `gmac1m1_*` 组（M1 引脚）：

| 信号（网络名） | SoC 引脚 | Pinmux | 7.3.8 pinctrl 组 | PHY 引脚 | 说明 |
|---|---|---|---|---|---|
| GMAC1_MDC_M1 | GPIO4_B6 | 3 | `gmac1m1_miim` | 13 MDC | MDIO 时钟 |
| GMAC1_MDIO_M1 | GPIO4_B7 | 3 | `gmac1m1_miim` | 14 MDIO | MDIO 数据 |
| GMAC1_TXD0_M1 | GPIO4_A4 | 3 | `gmac1m1_tx_bus2` | 18 TXD0 | RGMII 发送 |
| GMAC1_TXD1_M1 | GPIO4_A5 | 3 | `gmac1m1_tx_bus2` | 17 TXD1 | RGMII 发送 |
| GMAC1_TXD2_M1 | GPIO3_D6 | 3 | `gmac1m1_rgmii_bus` | 16 TXD2 | RGMII 发送；跨到 GPIO3 bank |
| GMAC1_TXD3_M1 | GPIO3_D7 | 3 | `gmac1m1_rgmii_bus` | 15 TXD3 | RGMII 发送；跨到 GPIO3 bank |
| GMAC1_TXEN_M1 | GPIO4_A6 | 3 | `gmac1m1_tx_bus2` | 19 TXCTL | 发送使能 |
| GMAC1_TXCLK_M1 | GPIO4_A0 | 3 | `gmac1m1_rgmii_clk` | 20 TXCLK | 由 PHY 提供 125M（input 模式） |
| GMAC1_RXD0_M1 | GPIO4_A7 | 3 | `gmac1m1_rx_bus2` | 25 RXD0 | RGMII 接收 |
| GMAC1_RXD1_M1 | GPIO4_B0 | 3 | `gmac1m1_rx_bus2` | 24 RXD1 | RGMII 接收 |
| GMAC1_RXD2_M1 | GPIO4_A1 | 3 | `gmac1m1_rgmii_bus` | 23 RXD2 | RGMII 接收 |
| GMAC1_RXD3_M1 | GPIO4_A2 | 3 | `gmac1m1_rgmii_bus` | 22 RXD3 | RGMII 接收（PHYAD0 strap） |
| GMAC1_RXDV_CRS_M1 | GPIO4_B1 | 3 | `gmac1m1_rx_bus2` | 26 RXCTL | 接收有效（PHYAD2 strap） |
| GMAC1_RXCLK_M1 | GPIO4_A3 | 3 | `gmac1m1_rgmii_clk` | 27 RXCLK | 接收时钟（PHYAD1 strap） |
| GMAC1_MCLKINOUT_M1 | GPIO4_C1 | 3 | `gmac1m1_clkinout` | 35 CLKOUT → R171 100Ω | PHY 输出的 125M 参考时钟，**input 模式** |
| **GMAC1_RSTn** | **GPIO2_D1** | GPIO | `gpio2 RK_PD1` | 12 PHYRSTB（经 R168 0Ω） | 复位，低有效；VCCIO5=3.3V |
| GMAC1_INT/PMEB | GPIO2_D0 | GPIO | `gpio2 RK_PD0`（未用） | 31 INT | 可选中断 |

> GMAC0 引脚在 VCCIO4（1.8V）域；GMAC1 的 GPIO4_A/B/C 与 GPIO3_D6/D7 在 VCCIO6（1.8V）域；复位/中断 GPIO2_D0~D3 在 VCCIO5（3.3V）域。

### 2.4 修改前 7.3.8 `rk3568-evb1-v10.dts` 的差异及处理结果

| # | 项目 | 修改前（Rockchip EVB 默认） | 处理结果（本次已改，见 §8） |
|---|---|---|---|
| 1 | 时钟方向 | `clock_in_out = "output"`，SCLK_GMAC 父时钟 `CLK_MACx_2TOP` | 改为 `"input"`；根节点加 `gmac0_clkin`/`gmac1_clkin` 固定时钟；`assigned-clock-parents` 第二项改为对应 clkin；pinctrl 加 `gmac0_clkinout`/`gmac1m1_clkinout` |
| 2 | PHY 地址 | `ethernet-phy@0` + `reg = <0x0>` | 改为 `ethernet-phy@1` + `reg = <0x1>`（按原理图 strap；5.10 参考 dts 是 0x0，存在矛盾，上板若 MDIO 在 1 扫不到再核对/改回 0x0） |
| 3 | phy-mode / 延时 | `phy-mode = "rgmii-id"`（PHY 内部延时） | 改为 `phy-mode = "rgmii"` + MAC 侧 `tx_delay/rx_delay`（GMAC0 0x3c/0x2f，GMAC1 0x4f/0x26，取自 5.10 参考工程实板值） |
| 4 | PHY 复位 | `reset-gpios` + `reset-assert-us=20000` + `reset-deassert-us=100000` | 保留，与原理图一致 |
| 5 | PHY 中断 | 未接 | 本阶段不接，轮询；后续需要再加 `interrupt-parent`/`interrupts` |
| 6 | 内核配置 | 无 STMMAC / DWMAC_ROCKCHIP / MOTORCOMM_PHY；`CONFIG_ROCKCHIP_IODOMAIN` 未开 | 本次只补 `CONFIG_ROCKCHIP_IODOMAIN=y`（电源配置必需）；网卡驱动配置留到 §9 第 1 步统一开 |

---

## 3. 数据来源与核对方法

- 原理图 NET0/NET1（PDF 第 15/16 页）：PHY 型号、地址标注、复位/中断网络、串阻、25M 晶振、供电滤波、strap 电阻。
- PDF 第 14 页（VO_Interface_2）与第 10/12 页（SoC 各 VCCIO 域符号）：GPIO2_D0~D3 与 `GMACx_RSTn`/`GMACx_INT/PMEB` 的坐标对齐，以及 VCCIO4/5/6 域归属。
- 本次地址核对：把原理图导出为 DXF，按第 15 页的走线坐标直接确认 R122/R124/R126（PHY0）与 R148/R150/R152（PHY1）各端接到的网络（见 §5）。
- 7.3.8 `arch/arm64/boot/dts/rockchip/rk3568-pinctrl.dtsi`：`gmac0_*`/`gmac1m1_*` 各组的 GPIO 号、pinmux 功能与驱动强度。
- 7.3.8 `drivers/clk/rockchip/clk-rk3568.c`：`mux_gmac0_p`/`mux_gmac1_p` 父时钟名（`clk_mac0_2top`/`gmac0_clkin`、`clk_mac1_2top`/`gmac1_clkin`）。
- 7.3.8 `drivers/net/ethernet/stmicro/stmmac/dwmac-rk.c`、`drivers/net/phy/motorcomm.c`：时钟方向、GRF 延时、YT8531 初始化行为。
- 5.10 参考：`ztl-YM568-linux.dts`、`rk3568-evb1-ddr4-v10.dtsi`、`rk3568-evb.dtsi`、`rk3568.dtsi` 及 5.10 的 `dwmac-rk.c`、`motorcomm.c`。

---

## 4. 参考内核（kernel-5.10）双千兆网驱动文件与作用

参考树：`~/ztl/kernel-5.10`。RK3568 两颗 GMAC 是 Synopsys DWMAC 4.20a，挂 Rockchip 平台 glue；PHY 是 Motorcomm YT8531C。

### 4.1 参考内核 `.config` 相关配置

| 配置 | 值 | 作用 |
|---|---|---|
| `CONFIG_NET_VENDOR_STMICRO` | y | 打开 STMicro/Synopsys 网卡厂商菜单 |
| `CONFIG_STMMAC_ETH` | y | stmmac 主驱动（会 select `MII`、`PHYLINK`、`PCS_XPCS`、`PAGE_POOL` 等） |
| `CONFIG_STMMAC_PLATFORM` | y | 平台设备（设备树）模式，非 PCI |
| `CONFIG_STMMAC_ETHTOOL` | y | ethtool 统计/自检接口 |
| `CONFIG_STMMAC_FULL` | y | 完整 stmmac 功能（非精简） |
| `CONFIG_DWMAC_GENERIC` | y | 通用 DWMAC 平台 glue（本板可不依赖） |
| `CONFIG_DWMAC_ROCKCHIP` | y | **Rockchip 平台 glue（RK3568 必需）** |
| `CONFIG_DWMAC_ROCKCHIP_TOOL` | y | Rockchip 扩展工具（loopback、RGMII delayline 扫描，调试用） |
| `CONFIG_PHYLIB` / `CONFIG_PHYLINK` | y | PHY 框架 |
| `CONFIG_FIXED_PHY` | y | 固定 PHY（兜底/无 PHY 场景） |
| `CONFIG_MOTORCOMM_PHY` | y | **Motorcomm PHY 驱动（YT8531C 必需）** |
| `CONFIG_REALTEK_PHY` / `CONFIG_ROCKCHIP_PHY` | y | 参考工程顺带打开的其他 PHY 驱动，本板不用 |
| `CONFIG_MDIO_DEVICE` / `CONFIG_MDIO_BUS` / `CONFIG_MDIO_DEVRES` | y | MDIO 总线/设备框架 |

### 4.2 Rockchip 平台 glue（`drivers/net/ethernet/stmicro/stmmac/`）

| 文件 | 作用 |
|---|---|
| `dwmac-rk.c` | **RK3568 集成千兆 MAC 的板级 glue**：匹配 `rockchip,rk3568-gmac`；解析 `clock_in_out`、`tx_delay`/`rx_delay`、`rockchip,grf` 等；写 GRF 的 GMAC0/1 CON0/CON1（接口选 RGMII、TX/RX 延时使能与延时值）；管理 `SCLK_GMACx`/`SCLK_GMACx_RX_TX` 时钟（10/100/1000M）；`rk3568_ops` 提供 RGMII/RMII 切换 |
| `dwmac-rk-tool.c` / `dwmac-rk-tool.h` | Rockchip 私有扩展：PHY/MAC loopback、RGMII delayline 扫描（调试用，量产可不开） |
| `dwmac-generic.c` | 通用 `snps,dwmac` 平台 glue，参考内核打开但 RK3568 实际走 `dwmac-rk.c` |
| `Kconfig` / `Makefile` | 配置项与编译入口 |

### 4.3 stmmac 核心与总线层（同目录）

| 文件 | 作用 |
|---|---|
| `stmmac_main.c` | 主驱动：probe、netdev 注册、收发队列、NAPI、DMA 描述符通用流程、电源管理、ethtool 入口 |
| `stmmac_platform.c` / `stmmac_platform.h` | 平台设备解析：读 DT、PHY 接口/时钟/复位等通用初始化，调用各厂商 glue 的 `setup`/`fix_mac_speed` |
| `stmmac_mdio.c` | MDIO/PHY 总线：注册 MDIO bus、按 DT 扫描/注册 PHY 地址、PHY 连接/复位处理 |
| `stmmac_ethtool.c` | ethtool 回调：统计、寄存器转储、自检、链路信息等 |
| `stmmac_ptp.c` / `stmmac_ptp.h` / `stmmac_hwtstamp.c` | PTP 硬件时间戳支持 |
| `stmmac_tc.c` | TC 卸载（本板未用） |
| `stmmac_selftests.c` | 内置自检（参考配置未开 `STMMAC_SELFTESTS`） |
| `stmmac_pcs.h` | PCS 寄存器/接口定义 |
| `stmmac_uio.c` | UIO 用户态调试接口（参考未开） |
| `stmmac.h` / `stmmac_pci.c` | 核心内部定义；PCI 版本（平台模式不编） |

### 4.4 DWMAC4 硬件层与描述符/队列（同目录）

| 文件 | 作用 |
|---|---|
| `dwmac4_core.c` / `dwmac4_dma.c` / `dwmac4_descs.c` / `dwmac4_lib.c` | DWMAC 4.x MAC 核心（DMA 模式、普通/增强描述符、MDIO、流控、校验和卸载、TSO 等）；RK3568 的 4.20a 用这组 |
| `dwmac4.h` / `dwmac4_descs.h` / `dwmac4_dma.h` | DWMAC4 寄存器/描述符/DMA 头文件 |
| `dwmac5.c` / `dwmac5.h` | DWMAC 5.x 扩展（4.20a 不含，按通用 `hwif` 兼容） |
| `dwmac_lib.c` / `dwmac_dma.h` / `dwmac100.h` / `dwmac1000.h` / `dwmac1000_core.c` / `dwmac1000_dma.c` / `dwmac100_core.c` / `dwmac100_dma.c` | 老代 DWMAC100/1000 实现与寄存器定义（stmmac 公共库） |
| `hwif.c` / `hwif.h` | 硬件操作抽象层（按 MAC 版本分派到 dwmac4/5/100 等 ops） |
| `descs.h` / `common.h` | 公共结构体、DMA 描述符辅助、公共宏 |
| `norm_desc.c` / `enh_desc.c` / `ring_mode.c` / `chain_mode.c` | 描述符格式与收发队列模式（普通/增强、ring/chain） |
| `mmc_core.c` / `mmc.h` | MAC 统计计数器（MMC 寄存器）读写 |

### 4.5 PHY 与 MDIO 子系统（`drivers/net/phy/`）

| 文件 | 作用 |
|---|---|
| `motorcomm.c` | **Motorcomm PHY 驱动**：支持 YT8511/8512/8521/8531/8531S/8821（`PHY_ID_YT8531 = 0x4f51e91b`），负责 YT8531 的 RGMII 延时、驱动强度、休眠等（`CONFIG_MOTORCOMM_PHY`） |
| `phy-core.c` / `phy.c` / `phy_device.c` | PHY 核心：phy_device 注册、probe、状态机（link 检测/自协商）、sysfs/ethtool 接口 |
| `mdio_bus.c` / `mdio_device.c` / `mdio_devres.c` / `mdio-boardinfo.c` | MDIO 总线驱动模型、设备注册/复位、devres 管理 |
| `linkmode.c` / `swphy.c` / `fixed_phy.c` | linkmode 工具、软件 PHY、fixed_phy 驱动 |
| `phylink.c` / `phy-c45.c` / `sfp-bus.c` / `sfp.c` | phylink、C45、SFP 光模块（本板未用） |
| `realtek.c` / `rockchip.c` / `rk630phy.c` | Realtek / Rockchip 自家 PHY 驱动（参考配置打开，本板是 YT8531C，用不到） |
| `phy_led_triggers.c` / `mii_timestamper.c` | PHY LED 触发器、MII 时间戳接口 |
| `Kconfig` / `Makefile` | 配置项与编译入口 |

### 4.6 设备树绑定与 SoC 基础设施（参考核对用）

| 文件 | 作用 |
|---|---|
| `Documentation/devicetree/bindings/net/rockchip-dwmac.yaml` | Rockchip DWMAC 绑定说明（`clock_in_out`、`tx_delay`/`rx_delay`、时钟示例） |
| `Documentation/devicetree/bindings/net/snps,dwmac.yaml` | Synopsys DWMAC 通用绑定 |
| `Documentation/devicetree/bindings/net/ethernet-phy.yaml` | PHY 节点通用属性（reg、reset-gpios、reset-assert-us 等） |
| `drivers/pinctrl/pinctrl-rockchip.c` 及 `rk3568-pinctrl.dtsi` | 引脚复用与电气配置（`gmac0_*`/`gmac1m1_*` 组） |
| `drivers/clk/rockchip/`（RK3568 时钟） | 提供 `SCLK_GMAC0/1`、`SCLK_GMAC0/1_RX_TX`、`CLK_MACx_REFOUT`、`clk_macx_2top` 等 |
| `drivers/net/ethernet/stmicro/stmmac/Kconfig` | 配置项说明 |

### 4.7 对照：7.3.8 主线已有对应

- `drivers/net/ethernet/stmicro/stmmac/dwmac-rk.c`：已支持 `rockchip,rk3568-gmac`（`rk3568_ops`），同样解析 `clock_in_out`、`tx_delay/rx_delay`、`rockchip,grf`；
- `stmmac_main.c`、`stmmac_mdio.c`、`dwmac4_core.c` 等主线均有；
- `drivers/net/phy/motorcomm.c`：已支持 YT8531（`PHY_ID_YT8531 0x4f51e91b`）；
- 7.3.8 没有 `dwmac-rk-tool.c`，主线用不到，不移植；
- **当前 7.3.8 `.config` 没有开启任何 STMMAC/DWMAC_ROCKCHIP/MOTORCOMM_PHY 项**，留到 §9 统一开启。

---

## 5. 确定 PHY（型号与地址）

### 5.1 型号

- 网口 0：U12 = **YT8531C**；网口 1：U15 = **YT8531C**（原理图 15/16 页，封装 40pin+E-PAD）。
- 7.3.8 主线 `drivers/net/phy/motorcomm.c` 已支持 `PHY_ID_YT8531 = 0x4f51e91b`，无需新增 PHY 驱动。

### 5.2 地址（硬件 strap 核对）

YT8531C 上电时 PHYAD[2:0] 复用为 RGMII 接收脚；按原理图第 15 页符号与走线：

| PHY | PHYAD 脚（复用） | 上/下拉电阻 | 接到 | 电平 | 地址位 |
|---|---|---|---|---|---|
| PHY0（U12） | RXD3 / PHYAD0（脚 22） | R122 4.7K | VCCIO_PHY0 | 1 | bit0 |
| PHY0（U12） | RXCLK / PHYAD1（脚 27） | R124 4.7K | GND | 0 | bit1 |
| PHY0（U12） | RXCTL(RXDV) / PHYAD2（脚 26） | R126 4.7K | GND | 0 | bit2 |
| PHY1（U15） | RXD3 / PHYAD0（脚 22） | R148 4.7K | VCCIO_PHY1 | 1 | bit0 |
| PHY1（U15） | RXCLK / PHYAD1（脚 27） | R150 4.7K | GND | 0 | bit1 |
| PHY1（U15） | RXCTL(RXDV) / PHYAD2（脚 26） | R152 4.7K | GND | 0 | bit2 |

- 两颗 PHY 的 PHYAD[2:0] 都是 `0b001` → **PHY 地址 = 0x01**。
- 原理图第 15/16 页也直接标注了 `PHY Address:0x01 (default)`，与走线核对一致。
- **注意矛盾点**：5.10 参考工程（`rk3568-evb1-ddr4-v10.dtsi`，ztl-YM568 继承）两颗 PHY 写的是 `phy@0 { reg = <0x0>; }`。这与原理图 strap 不一致；主线 7.3.8 的 `of_mdiobus_register()` 对 DT 中写明的 PHY 只注册指定地址（`mdio->phy_mask = ~0`），若地址写错会直接报 `MDIO device at address 1 is missing` 并连不上 PHY。
- 因此 **7.3.8 设备树按原理图写 `reg = <0x1>`**（`ethernet-phy@1`）。上板若 MDIO 在地址 1 扫不到（例如实际板子贴片与原理图不同、或 PHY 处于复位/供电异常），再核对实测并考虑改回 `0x0`。
- 两颗 PHY 分别在独立的 `mdio0`、`mdio1` 总线上，都是 0x1 不冲突。

---

## 6. 时钟配置检查

### 6.1 硬件时钟路径

| 项 | 网口 0 | 网口 1 |
|---|---|---|
| PHY 基准时钟 | X2 25MHz 本地无源晶振（XTAL_IN/XTAL_OUT，脚 36/37，两侧 6pF） | X3 25MHz 本地无源晶振 |
| PHY 输出 125M | CLKOUT（脚 35）→ R145 100Ω → `GMAC0_MCLKINOUT`（SoC **GPIO2_C2**） | CLKOUT（脚 35）→ R171 100Ω → `GMAC1_MCLKINOUT_M1`（SoC **GPIO4_C1**） |
| 方向 | 原理图标注 `MAC <------ PHY`，**PHY 给 MAC 提供 125M** | 同左 |
| RGMII 收发时钟 | TXCLK（SoC 输入，GPIO2_B0）/ RXCLK（SoC 输入，GPIO2_A5） | TXCLK_M1（GPIO4_A0）/ RXCLK_M1（GPIO4_A3） |
| SoC 侧参考时钟选择 | `SCLK_GMAC0` 需选外部输入 `gmac0_clkin` | `SCLK_GMAC1` 需选外部输入 `gmac1_clkin` |

### 6.2 主线 7.3.8 时钟树与 DT 对应

RK3568 CRU（`drivers/clk/rockchip/clk-rk3568.c`）里：

- `mux_gmac0_p = { "clk_mac0_2top", "gmac0_clkin" }`，`SCLK_GMAC0`（`clk_gmac0`）mux 在这两个父时钟之间选；
- `mux_gmac1_p = { "clk_mac1_2top", "gmac1_clkin" }`；
- `SCLK_GMAC0_RX_TX`（`clk_gmac0_rgmii_speed`）的父时钟为 `SCLK_GMAC0`（经 div5/div50/div2/div20 等分频）。

EVB 默认是 MAC 输出时钟模式：`SCLK_GMAC0` 父时钟 `clk_mac0_2top`（来自 SoC PLL 的 125M），靠 SoC 输出时钟。实板是 PHY 送时钟，所以本次 DT 对应改为：

1. 根节点新增两个 `fixed-clock`：`gmac0_clkin`、`gmac1_clkin`（125MHz，`clock-output-names` 必须与 CRU mux 父名严格一致）；
2. `&gmac0` / `&gmac1`：
   - `assigned-clocks = <&cru SCLK_GMAC0_RX_TX>, <&cru SCLK_GMAC0>;` 不变；
   - `assigned-clock-parents = <&cru SCLK_GMAC0_RGMII_SPEED>, <&gmac0_clkin>;`（第二项从原来的默认 2top 改为外部固定时钟；GMAC1 同理）；
   - `assigned-clock-rates = <0>, <125000000>;` 保留（固定时钟本身就是 125M，设置为同值无副作用）；
   - `clock_in_out = "input";`（驱动 `rk_gmac_clk_init()` 读到 input 会打印 `clock input from PHY`，不再按 output 去改 SoC 时钟频率）；
   - pinctrl 的 `pinctrl-0` 末尾补 `&gmac0_clkinout` / `&gmac1m1_clkinout`，把 GPIO2_C2（func 2）/ GPIO4_C1（func 3）复用为 MCLKINOUT；
3. 时钟引脚无冲突：核对 `rk3568-evb1-v10.dts` 里没有其它节点占用 GPIO2_C2、GPIO4_C1。

### 6.3 RGMII 延时与时钟方向的配合

- 7.3.8 `dwmac-rk.c` 的 `rk3568_set_to_rgmii()` 在 `rk_gmac_powerup()` 的 switch 里调用，负责写 GRF：
  - `tx_delay` / `rx_delay` 写入 `RK3568_GRF_GMACx_CON0`（bit14:8 = RX，bit6:0 = TX，7 位，范围 0x00~0x7f，约 25ps/档、满量程约 3.2ns）；
  - 并使能 `RK3568_GRF_GMACx_CON1` 的 `RXCLK_DLY_ENABLE | TXCLK_DLY_ENABLE`。
- **7.3.8 实际行为（2026-12-30 复核代码）**：`case PHY_INTERFACE_MODE_RGMII_ID:` 也会调用 `rk3568_set_to_rgmii(bsp_priv, 0, 0)`（GRF 延时使能、延时值写 0），并不是“不调用”；`RGMII_RXID` 传 `(tx_delay,0)`，`RGMII_TXID` 传 `(0,rx_delay)`。所以四种模式只有 phy 侧延时由 PHY 驱动决定，MAC 侧延时由传入的数值决定。
- 本次把 `phy-mode` 从 `rgmii-id` 改成 **`"rgmii"`**，配合 `tx_delay`/`rx_delay`；PHY 侧主线 `motorcomm.c` 的 `ytphy_rgmii_clk_delay_config()` 在 `rgmii` 下会清 `YT8521_CCR_RXC_DLY_EN`、并把 `0xA003` 的 RX/TX 延时字段写 0（PHY 不加内部延时），与 SoC 侧 GRF 延时配套；`rgmii-id` 下 PHY 会加默认 1.95ns RX+TX 内部延时，同时 MAC 侧延时值被驱动写成 0。
- 延时只在 `rk_gmac_powerup()` 写一次，`rk_set_clk_tx_rate()`/`rk_set_clk_mac_speed()` 切速率时只改 `clk_mac_speed` 频率（125M/25M/2.5M），**不会改 GRF 延时值**；因此 10M/100M/1000M 共用同一组 tx_delay/rx_delay。
- **100M 与 1000M 的差别**：100M 时 RGMII 时钟 25MHz、每个数据窗口约 40ns，1~2ns 的延时偏差几乎不影响采样（所以 100M 能通不能说明延时正确）；1000M 时时钟 125MHz、DDR 每 4ns 一个数据，时钟沿必须落在 4ns 窗口中央（约 2ns 处），rx_delay/tx_delay 偏几百 ps 就可能整包收不到。`rx_delay` 错 → MAC 采不到 PHY 来的 RXD（表现为 TX 涨、RX 不涨、ARP incomplete、DHCP 无应答）；`tx_delay` 错 → PHY 采坏 MAC 发的 TXD（同样表现为 TX 计数涨但路由器不回、RX 不涨），两者症状相同，不能只调 RX。
- 延时值采用 5.10 参考工程实板值（与 `kernel-zhengdianyuanzi` 设备树一致）：GMAC0 `tx=0x3c/rx=0x2f`，GMAC1 `tx=0x4f/rx=0x26`。
- **2026-12-30 22:15 最终结论（见 §8.13）**：`phy-mode` 已从 `rgmii` 改为 **`"rgmii-id"`**。原因：7.3.8 主线 `ytphy_rgmii_clk_delay_config()` 在 `rgmii` 下会清 `0xA001` bit8（YT8531 上电默认 RXC 2ns 延时）并把 `0xA003` RX/TX 延时写 0，而 5.10 厂商驱动从不碰这两个寄存器、靠的是 PHY 默认 2ns；主线清掉后 RX 只剩 MAC 侧 1.18ns，1G 下采样窗口不够，这就是 5.10 能跑而 7.3.8 不通的真正差异。改 `rgmii-id` 后 PHY 内部 1.95ns RX+TX、MAC GRF 延时写 0。

### 6.4 需要留意的 C 代码差异（本次未改，必要时由你改）

对照能正常工作的正点原子 5.10 内核（`I://home//user//ztl//kernel-zhengdianyuanzi`，`5.10.226`，`ztl-YM568-linux.dts` + `rk3568-pinctrl.dtsi`）后确认：**两版设备树的以太网配置完全一致**（`phy-mode="rgmii"`、`tx_delay/rx_delay` 0x3c/0x2f 与 0x4f/0x26、reset GPIO/时序、`clock_in_out="input"`、gmac*_clkin 125M、pinctrl 六个组、vccio4/vccio6=1.8V 均相同，pinctrl 组逐字节相同）。差异集中在 7.3.8 主线 **`drivers/net/phy/motorcomm.c` 的 `yt8531_config_init()` 少了 5.10 厂商驱动的初始化**：

1. `ytphy_write_ext(phydev, 0xa012, 0xd0)`：5.10 在 config_init 里整字写 `0xd0`（bit7=1、bit6 SYNCE_ENABLE、bit4 125M）；7.3.8 是 `yt8531_probe()` 里按掩码只写 bit6/4/3:1，bit7 不动，且没有在 config_init 重写；
2. **`yt8531_rxclk_duty_init()`**（5.10 第 678 行，7.3.8 完全没有）：
   - `0xA040=0xFFFF`、`0xA041=0xFF`；
   - `0xA039=0xBF00`；
   - `0xA03A~0xA03F`：`rgmii` 写 `0x9696`（nodelay duty），`rgmii-id`/`rgmii-rxid` 写 `0x4040`（fixed delay duty）；
   这是 YT8531 RGMII RX 时钟占空比/延时的厂商配置，**疑似千兆 RX 零收包的首要嫌疑**；
3. `0xA010` 驱动强度：5.10 整字写 **`0xdbcf`**（RXC DS=6、PHY_CLK_OUT DS=3、RXD0 DS=4，1.8V IO；3.3V 时注释为 `0xdacf`）；7.3.8 `yt8531_set_ds()` 只把 RXC/RXD 设为默认 `ds=3`，且**不设置 CLK_OUT 驱动强度**。补写 `0xdbcf` 必须放在 `yt8531_set_ds()` **之后**，否则会被它覆盖 RXC/RXD 字段；
4. 100M BGS 电压微调：`0x57` 的 bit11:8 从 `0x9` 改 `0x7`（`0x294c→0x274c`）。

结论：5.10 内核既然能在本板跑通，设备树延时值本身不是差异点；**优先把上述 4 项补到 7.3.8 `motorcomm.c`**（属 C 代码，按约定由你改，改完告诉我记录到 §8.3）。若补完后 1G 仍 RX 不通，再回头考虑 DTS 延时/`rgmii-id` 对照（见 §8.11）。

> **22:15 更新（§8.13）**：4 项补完后仍不通。进一步对照 5.10 源码发现还有一条决定性差异：**5.10 的 `yt8531_config_init()` 从不调用 `ytphy_rgmii_clk_delay_config()`**，即从不写 `0xA001` bit8 与 `0xA003`，靠的是 YT8531 上电默认的 2ns RXC delay；而 7.3.8 在 `rgmii` 下会清掉 `0xA001` bit8 并把 `0xA003` 延时写 0，导致 RX 只剩 MAC 1.18ns 采不到数据。已把 `phy-mode` 改为 `"rgmii-id"`（PHY 内部 1.95ns RX+TX），上面 4 项保留（`rxclk_duty_init()` 在 `rgmii-id` 下自动用 `0x4040`）。

---

## 7. 电源配置检查

### 7.1 SoC IO 域

- 现状：`&pmu_io_domains`（`rk3568-evb1-v10.dts` 第 653 行附近）已配置：
  - `vccio4-supply = <&vcc_1v8>`（1.8V，GMAC0 引脚）
  - `vccio5-supply = <&vcc_3v3>`（3.3V，复位/中断 GPIO）
  - `vccio6-supply = <&vcc_1v8>`（1.8V，GMAC1 引脚）
- 电源轨本身：`vcc_1v8` 是 RK809 DCDC_REG5，`regulator-always-on` + `regulator-boot-on`；`vcc_3v3` 是 SWITCH_REG1，`always-on` + `boot-on`；`vcc3v3_sys` 是 `regulator-fixed` 且 `always-on`。不存在被 regulator late cleanup 关掉的问题。
- **发现并修复的遗漏**：原 `.config` 里 `# CONFIG_ROCKCHIP_IODOMAIN is not set`。如果没有这个驱动，`&pmu_io_domains` 的 supply 不会被消费，IO 域电压切换位不会按 DT 配置（只能依赖 U-Boot/复位默认值），对 1.8V IO 的 GMAC 有风险。本次已在以下 5 个文件加上 `CONFIG_ROCKCHIP_IODOMAIN=y`：
  - `.config`
  - `arch/arm64/configs/rk3568_minimal_defconfig`
  - `arch/arm64/configs/屏幕配置方案/A/rk3568_minimal_defconfig`
  - `arch/arm64/configs/屏幕配置方案/B/rk3568_minimal_defconfig`
  - `arch/arm64/configs/屏幕配置方案/C/rk3568_minimal_defconfig`

### 7.2 PHY 供电

| 电源 | 来源 | 是否 GPIO 控制 | 结论 |
|---|---|---|---|
| VCCIO_PHY0 / VCCIO_PHY1（1.8V） | `vcc_1v8` 经 L12 / L16 磁珠（R144/R170 3.3V 选项 DNP） | 否 | 与 SoC VCCIO4/VCCIO6 1.8V 匹配，软件不用管 |
| VCC3V3_PHY0 / VCC3V3_PHY1（3.3V） | `vcc3v3_sys` 经 L11 / L13 磁珠 | 否 | 上电即有，软件不用管 |
| VDD10_PHY0 / VDD10_PHY1（1.0V） | YT8531C 内部 LDO（REG_OUT 脚 30 输出） | 否 | 无外部控制 |

- 两路 GMAC 节点不需要 `phy-supply`：主线 `dwmac-rk.c` 里 `devm_regulator_get(dev, "phy")` 没有对应 supply 时返回 dummy regulator，不会报错；且硬件上无 GPIO 开关。若后续改板加入 load switch，再补 `regulator-fixed` + `phy-supply` 即可（非 C 改动）。
- 复位引脚电平域：GPIO2_D3 / GPIO2_D1 在 VCCIO5（3.3V），与 DTS `vccio5-supply = <&vcc_3v3>` 一致；YT8531C 的 PHYRSTB 是 3.3V 域 IO，电平匹配。
- 复位时序：保留 `reset-assert-us = <20000>`、`reset-deassert-us = <100000>`，由 MDIO/PHY core 在 probe 时拉低/释放。

---

## 8. 设备树移植改动（本次已完成）

修改文件：`arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`
备份文件：`arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts.bak-ztl-eth`

### 8.1 具体改动

| 位置 | 改动 |
|---|---|
| 根节点 `/`（`chosen` 后） | 新增 `gmac0_clkin: external-gmac0-clock`、`gmac1_clkin: external-gmac1-clock`，`compatible = "fixed-clock"`，`clock-frequency = <125000000>`，`clock-output-names = "gmac0_clkin"` / `"gmac1_clkin"`，`#clock-cells = <0>` |
| `&gmac0` | `assigned-clock-parents` 由 `<&cru SCLK_GMAC0_RGMII_SPEED>` 改为 `<&cru SCLK_GMAC0_RGMII_SPEED>, <&gmac0_clkin>`；`clock_in_out` 由 `"output"` 改为 `"input"`；`phy-mode` 由 `"rgmii-id"` 改为 `"rgmii"`；`pinctrl-0` 追加 `&gmac0_clkinout`；新增 `tx_delay = <0x3c>; rx_delay = <0x2f>;`；新增 `snps,reset-gpio = <&gpio2 RK_PD3 GPIO_ACTIVE_LOW>`、`snps,reset-active-low`、`snps,reset-delays-us = <0 20000 100000>`（2026-12-30 补，见 §8.6） |
| `&gmac1` | `assigned-clock-parents` 改为 `<&cru SCLK_GMAC1_RGMII_SPEED>, <&gmac1_clkin>`；`clock_in_out = "input"`；`phy-mode = "rgmii"`；`pinctrl-0` 追加 `&gmac1m1_clkinout`；新增 `tx_delay = <0x4f>; rx_delay = <0x26>;`；新增 `snps,reset-gpio = <&gpio2 RK_PD1 GPIO_ACTIVE_LOW>`、`snps,reset-active-low`、`snps,reset-delays-us = <0 20000 100000>`（2026-12-30 补，见 §8.6） |
| `&mdio0` / `&mdio1` | 子节点 `ethernet-phy@0` → `ethernet-phy@1`，`reg = <0x0>` → `reg = <0x1>`；`reset-assert-us`、`reset-deassert-us`、`reset-gpios` 已删除（复位上移到 `&gmac0`/`&gmac1` 的 `snps,reset-gpio`，避免同一 GPIO 被 stmmac 与 mdio_device 争用，见 §8.6）；新增 `motorcomm,clk-out-frequency-hz = <125000000>`，防止 motorcomm 驱动默认关闭 PHY CLKOUT125（见 §8.7） |

其余未动：引脚 pinctrl 组（`gmac0_miim/...`、`gmac1m1_*`）、`status = "okay"`、`aliases` 的 `ethernet0/1`、复位 GPIO 等均沿用原 DTS。

### 8.2 非 C 代码改动清单（本次全部改动）

| 文件 | 改动 | 原因 |
|---|---|---|
| `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` | 见 §8.1（时钟、phy-mode/延时、PHY 地址、pinctrl）；另：22:15 将 `&gmac0`/`&gmac1` 的 `phy-mode` 由 `"rgmii"` 改为 **`"rgmii-id"`**（§8.13） | 实板 PHY 时钟方向、延时方案、PHY 地址；主线 `rgmii` 会清掉 YT8531 默认 2ns RXC 延时，改 `rgmii-id` 由 PHY 提供 1.95ns RX+TX |
| `.config` | `# CONFIG_ROCKCHIP_IODOMAIN is not set` → `CONFIG_ROCKCHIP_IODOMAIN=y` | 让 `pmu_io_domains` 生效 |
| `arch/arm64/configs/rk3568_minimal_defconfig` | 加 `CONFIG_ROCKCHIP_IODOMAIN=y` | 同步 defconfig |
| `arch/arm64/configs/屏幕配置方案/A/rk3568_minimal_defconfig` | 加 `CONFIG_ROCKCHIP_IODOMAIN=y` | 同步 A 路线 |
| `arch/arm64/configs/屏幕配置方案/B/rk3568_minimal_defconfig` | 加 `CONFIG_ROCKCHIP_IODOMAIN=y` | 同步 B 路线 |
| `arch/arm64/configs/屏幕配置方案/C/rk3568_minimal_defconfig` | 加 `CONFIG_ROCKCHIP_IODOMAIN=y` | 同步 C 路线 |

### 8.3 C 代码改动

| 日期 | 文件 | 改动 | 原因/依据 |
|---|---|---|---|
| 2026-12-30 22:00 | `drivers/net/phy/motorcomm.c` | `yt8531_config_init()` 补齐正点原子 5.10 厂商驱动的 4 项 YT8531 初始化：① 新增 `yt8531_rxclk_duty_init()`（`0xa040=0xffff`、`0xa041=0xff`、`0xa039=0xbf00`、`0xa03a~0xa03f=0x9696`，`rgmii-id/rxid` 用 `0x4040`），在 `rgmii_clk_delay_config_with_lock()` 之后调用；② `0xa012 = 0xd0` 整字写；③ `yt8531_set_ds()` 之后写 `0xa010 = 0xdbcf`（RXC=6 / PHY_CLK_OUT=3 / RXD0=4，1.8V 档）；④ 读改写 `0x57` bit11:8 = 0x7（100M BGS 0x294c→0x274c）。全部用 `ytphy_*_with_lock()`（7.3.8 的 `ytphy_write_ext()` 内部不加锁）。 | §8.11 对照工作内核 `kernel-zhengdianyuanzi`：DTS 完全一致，唯一差异是 7.3.8 主线缺这 4 项寄存器配置；症状为 1G link up 但 RX 不涨（TX 涨、ARP incomplete、DHCP 无 lease）。 |
| 2026-12-31 22:20 | `drivers/net/phy/motorcomm.c` | 新增 `yt8531_read_status()`（≈2040 行，`yt8531_link_change_notify()` 之后）：先 `genphy_read_status()` 保留 lp_advertising/pause，再读 `YTPHY_SPECIFIC_STATUS_REG`(0x11)，按 `YTPHY_SSR_LINK`/`YTPHY_SSR_SPEED_MASK`/`YTPHY_SSR_DUPLEX`/`YTPHY_SSR_DOWNGRADE` 覆盖 `phydev->link/speed/duplex`，link 状态变化时打印 `link up, ssr 0x....`（降级附 `(auto-downgraded)`）；YT8531 表项加 `.read_status = yt8531_read_status`（≈3255 行）。YT8531S 表项未动。可回滚：删上述一行即退回 `genphy_read_status`。 | §8.19 根因：物理链路只能 100M（PHY 尝试 1000M 失败自动降级，reg 0x11=0x7C20 bit5 DOWNGRADE=1），但 YT8531 无 `.read_status` → `genphy_read_status()` 按对端 reg10 的 1000 广告位误报 `SPEED_1000` → MAC 配 1G/125M 而 PHY 实跑 100M → 双向零流量。详见 §8.20。 |

- 改动范围：`yt8531_config_init()`（YT8531，对应本板 U12/U15）4 项初始化 + `yt8531_read_status()` 新增及表项挂接；`yt8521_config_init()` 里给 YT8531S 的 `yt8531_set_ds()` 路径未动（本板不涉及）。
- 除上述两项外未改任何其它 C 代码；`yt8531_probe()` 仍按 DTS `motorcomm,clk-out-frequency-hz = <125000000>` 打开 CLKOUT125（§8.7）。

### 8.5 内核配置改动（本次已完成）

此前 `.config` 为 `# CONFIG_NET is not set`，网络子系统整体关闭。本次在以下 5 个文件写入同一组配置（A/B/C 与主 defconfig 仅 `DRM_PANEL_ZTL_ILI9881C` 一行原有差异）：

| 文件 | 改动 |
|---|---|
| `.config` | 关闭的 `# CONFIG_NET is not set` 改为 `CONFIG_NET=y`；`# Networking support` 段补 `PACKET/UNIX/INET`；Device Drivers 段（Input 之前）新增 `Network device support` 块（见下方清单） |
| `arch/arm64/configs/rk3568_minimal_defconfig` | 末尾追加同一清单（带一行注释 `# Dual GbE: GMAC0/GMAC1 + YT8531C`） |
| `arch/arm64/configs/屏幕配置方案/A/rk3568_minimal_defconfig` | 同上 |
| `arch/arm64/configs/屏幕配置方案/B/rk3568_minimal_defconfig` | 同上 |
| `arch/arm64/configs/屏幕配置方案/C/rk3568_minimal_defconfig` | 同上 |

写入的符号（均为 `=y`，内建不进模块）：

```make
# 协议栈（udhcpc 用 AF_PACKET，IP 用 INET，busybox/守护进程常用 AF_UNIX）
CONFIG_NET=y
CONFIG_PACKET=y
CONFIG_UNIX=y
CONFIG_INET=y

# 设备与总线
CONFIG_NETDEVICES=y
CONFIG_ETHERNET=y
CONFIG_NET_VENDOR_STMICRO=y

# DWMAC / Rockchip GMAC glue
CONFIG_STMMAC_ETH=y
CONFIG_STMMAC_PLATFORM=y
CONFIG_DWMAC_GENERIC=y
CONFIG_DWMAC_ROCKCHIP=y

# PHY
CONFIG_PHYLIB=y
CONFIG_FIXED_PHY=y
CONFIG_MOTORCOMM_PHY=y
```

- 其余符号由 Kconfig `select`/`def_tristate` 自动带出，**不需要也不能**手写进 defconfig：`MII`、`PCS_XPCS`、`PAGE_POOL`、`PHYLINK`、`PHYLink → PHYLIB/SWPHY`、`OF_MDIO`、`FWNODE_MDIO`、`NET_DEVLINK`、`ETHTOOL_NETLINK`（`default y`，同时 select `DIMLIB`）、`CRC32`、`RESET_CONTROLLER`、`MFD_SYSCON`、`NLATTR`、`GENERIC_NET_UTILS`、`BPF`（hidden）。`PTP_1588_CLOCK_OPTIONAL=y` 原本已开（PTP 时钟本体未开，不影响的普通以太网）。
- **7.3.8 中不存在、不要照抄 5.10 旧文档写的符号**：`CONFIG_MDIO_BUS`、`CONFIG_MDIO_DEVICE`（已并入 PHYLIB）、`CONFIG_STMMAC_ETHTOOL`（ethtool 支持已内建在 stmmac 主驱动，无独立 Kconfig 项）。
- 说明：`./build.sh k738` 会从 `arch/arm64/configs/rk3568_minimal_defconfig` 重新生成 `.config` 再编译（见屏幕移植 readme §3.1），所以 **defconfig 才是最终生效的一份**；`.config` 已同步改好可直接用。若想核对自动带出的完整结果，在 Ubuntu 下执行：
  ```bash
  make ARCH=arm64 O=build-k738 rk3568_minimal_defconfig
  make ARCH=arm64 O=build-k738 olddefconfig
  grep -E "STMMAC|DWMAC|MOTORCOMM|PHYLIB|PCS_XPCS|NET_DEVLINK|PAGE_POOL|ETHTOOL_NETLINK|FIXED_PHY|OF_MDIO|MII=" build-k738/.config
  ```
- 备注：内核根目录另有一个 2026-12-27 的旧 `defconfig`（34 行，缺 IODOMAIN/HDMI/CMA 等），不参与 `build.sh k738` 构建，本次未动；建议删除或忽略，避免误用。

### 8.4 上板验证要点（编译烧录后）

1. `dmesg | grep -E "stmmac|dwmac|gmac|YT8531|MDIO|eth0|eth1"`：
   - 期望看到 `clock input from PHY`、`TX delay(0x3c)`/`RX delay(0x2f)`、`TX delay(0x4f)`/`RX delay(0x26)`；
   - PHY 能 attach 上 `YT8531 Gigabit Ethernet`，地址 1；若报 `MDIO device at address 1 is missing` 先量 PHY 供电/复位，再确认 strap 地址（见 §5）。
2. `dmesg | grep -i "io-domain\|vccio"` 确认 IO 域驱动已 probe；`cat /sys/kernel/debug/clk/clk_summary | grep -i gmac` 确认 `clk_gmac0`/`clk_gmac1` 父时钟为 `gmac0_clkin`/`gmac1_clkin` 且频率 125000000。
3. `ip link` 出现 `eth0`、`eth1`；`ip link set eth0 up` 后接千兆交换机，`ethtool eth0` 应显示 `1000Mb/s Full`、`Link detected: yes`；两路分别 ping、iperf3 验证。
4. `cat /sys/kernel/debug/dwmac*` 或 `ethtool -d eth0` 可辅助看 MAC 统计/寄存器（如有）。

### 8.6 首轮上板日志与修复（2026-12-30）

首轮 `./build.sh k738` 编译烧录后的 `dmesg | grep -E "stmmac|dwmac|gmac|YT8531|MDIO|eth0|eth1"` 结果（节选）：

```text
rk_gmac-dwmac fe010000.ethernet: clock input from PHY
rk_gmac-dwmac fe010000.ethernet: init for RGMII
rk_gmac-dwmac fe010000.ethernet: TX delay(0x4f) / RX delay(0x26)
mdio_bus stmmac-1: MDIO device at address 1 is missing.
rk_gmac-dwmac fe2a0000.ethernet: clock input from PHY
rk_gmac-dwmac fe2a0000.ethernet: TX delay(0x3c) / RX delay(0x2f)
mdio_bus stmmac-0: MDIO device at address 1 is missing.
rk_gmac-dwmac fe010000.ethernet eth0: cannot attach to PHY (error: -ENODEV)
rk_gmac-dwmac fe2a0000.ethernet eth1: cannot attach to PHY (error: -ENODEV)
```

**判断**：MAC 侧设备树、时钟方向、延时都被正确解析，两路都卡在 MDIO 枚举地址 1，即 PHY 没有应答。原因不是地址（原理图 R122 上拉 / R124、R126 下拉已确认 0x01），而是 **PHY 复位在枚举前没有被释放**：

- 原理图：`YT8531C PHYRSTB(12)` — `C274 100nF` 到 GND — `R142 0R` — `GMAC0_RSTn`(GPIO2_D3)；GMAC1 同理（GPIO2_D1）。板上没有复位上拉。
- 7.3.8 原 DTS 把复位放在 PHY 子节点 `reset-gpios`，主线由 `drivers/net/phy/mdio_device.c` 在 PHY **枚举成功之后**才 request/deassert；枚举前该 GPIO 没人驱动，PHY 处于复位、MDIO 不应答，CLKOUT125 也不输出；此时寄存器仍能读到 MAC ID，说明 CSR/APB 访问不依赖外部 125M 时钟。
- 5.10 参考工程（evb1-ddr4 dtsi）用的是 MAC 节点上的 `snps,reset-gpio`，由 `stmmac_mdio_reset()`（`drivers/net/ethernet/stmicro/stmmac/stmmac_mdio.c`）在注册 MDIO 总线、扫描 PHY **之前**先拉低 20ms 再释放并等待 100ms。7.3.8 的 `stmmac_mdio_reset()` 同样支持这组属性，且 `stmmac_platform.c` 在存在 `mdio` 子节点时会把 `needs_reset = true`。

**修复（只改 DTS）**：

| 节点 | 改动 |
|---|---|
| `&gmac0` | 增加 `snps,reset-gpio = <&gpio2 RK_PD3 GPIO_ACTIVE_LOW>;` `snps,reset-active-low;` `snps,reset-delays-us = <0 20000 100000>;` |
| `&gmac1` | 增加 `snps,reset-gpio = <&gpio2 RK_PD1 GPIO_ACTIVE_LOW>;` `snps,reset-active-low;` `snps,reset-delays-us = <0 20000 100000>;` |
| `&mdio0` / `&mdio1` | 删除 PHY 子节点的 `reset-gpios` / `reset-assert-us` / `reset-deassert-us`（否则 stmmac 已占用该 GPIO，mdio_device probe 时 request 会返回 `-EBUSY`，PHY 仍 attach 不上） |

`reg = <0x1>` 保持不变（原理图明确标注 `PHY Address:0x01 (default)`）。

**二次烧录验证顺序**：

1. `dmesg | grep -E "stmmac|dwmac|gmac|YT8531|MDIO|eth0|eth1"`：期望看到 `MDIO device at address 1 is missing` 消失、PHY attach 成功（`YT8531 Gigabit Ethernet`）。
2. 若仍报 `address 1 missing`：在 U-Boot/内核命令行下确认 `GMAC0_MDC/MDIO` 引脚电平与 PHY 供电（VCC3V3_PHY/VCCIO_PHY）；并把 `reg` 临时改 `<0x0>` 做一次对照（5.10 参考 dts 为 0x0，但本板原理图 strap 为 0x1）。
3. PHY attach 成功但链路不 up：按 §6.4/§8.4 检查 `ethtool eth0` 速率、延时与 `motorcomm.c` 差异。

### 8.7 第二轮：PHY 识别成功但 DMA 复位失败（2026-12-30 晚）

加上 §8.6 的 `snps,reset-gpio` 后重新编译烧录，日志（节选）：

```text
rk_gmac-dwmac fe010000.ethernet eth0: PHY [stmmac-1:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
rk_gmac-dwmac fe010000.ethernet eth0: Failed to reset the dma
rk_gmac-dwmac fe010000.ethernet eth0: stmmac_hw_setup: DMA engine initialization failed
rk_gmac-dwmac fe010000.ethernet eth0: __stmmac_open: Hw setup failed
rk_gmac-dwmac fe2a0000.ethernet eth1: PHY [stmmac-0:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
rk_gmac-dwmac fe2a0000.ethernet eth1: Failed to reset the dma
...
```

两路 PHY 已按地址 1 识别并绑定 `YT8531 Gigabit Ethernet` 驱动（§8.6 修复有效）；新问题出现在 `stmmac_hw_setup()` → `stmmac_init_dma_engine()` → `stmmac_reset()` → `dwmac4_dma_reset()`（`drivers/net/ethernet/stmicro/stmmac/dwmac4_lib.c`）：写 `DMA_BUS_MODE.SFT_RESET` 后轮询 1s 超时，SWR 位一直不清零。

**根因**：MAC 的 125MHz 参考时钟（`SCLK_GMAC0/1` 父时钟 `gmac0_clkin`/`gmac1_clkin`）来自 PHY 的 `CLKOUT125(35)`，而主线 `drivers/net/phy/motorcomm.c` 的 `yt8531_probe()` 中：

```c
if (device_property_read_u32(dev, "motorcomm,clk-out-frequency-hz", &freq))
        freq = YTPHY_DTS_OUTPUT_CLK_DIS;   /* 默认 0 = 关闭 */
...
case YTPHY_DTS_OUTPUT_CLK_DIS:
        mask = YT8531_SCR_SYNCE_ENABLE;
        val = 0;                            /* 清掉 SYNCE_ENABLE，关掉 CLKOUT */
```

硬件上电默认是输出 125MHz（`YT8531_SCR_*` 注释：1b1 output 125m clock *default*），但驱动 probe 时因为 DTS 没写该属性，主动把 `0xA012` 的 `SYNCE_ENABLE` 清 0 关掉了 CLKOUT → MAC 失去核心时钟 → DMA 软复位永远不完成（CSR 寄存器仍能读写，所以 PHY 枚举和 MAC ID 打印正常，只有需要 125M 的 DMA 复位/收发失败）。

**修复（只改 DTS）**：`&mdio0` / `&mdio1` 的 PHY 子节点各加一行：

```dts
motorcomm,clk-out-frequency-hz = <125000000>;
```

（驱动 `yt8531_probe()` 看到 125000000 会写 `SYNCE_ENABLE | CLK_FRE_SEL_125M | CLK_SRC_PLL_125M`，保持 CLKOUT125 输出。）

**第三次烧录验证**（结果见 §8.8）：

1. `dmesg | grep -E "stmmac|dwmac|gmac|YT8531|MDIO|eth0|eth1"`：期望 `Failed to reset the dma` 消失，`PHY [stmmac-x:01] driver [YT8531 Gigabit Ethernet]` 后无报错。
2. `cat /sys/kernel/debug/clk/clk_summary | grep -i gmac`（若开了 debugfs）：确认 `clk_gmac0`/`clk_gmac1` 父时钟为 `gmac0_clkin`/`gmac1_clkin`、频率 125000000。
3. `ip link set eth0 up`、`ip link set eth1 up`，看 `ethtool eth0`/`ethtool eth1` 的 `Speed`、`Duplex`、`Link detected`；接千兆对端后 `ping`/`iperf3`。
4. 若 link up 但丢包/不通：重点查 §6.3 的 RGMII 延时（`tx_delay/rx_delay` 当前取 5.10 参考值 0x3c/0x2f、0x4f/0x26）与 `motorcomm.c` 的 §6.4 差异。

### 8.8 第三轮：DMA 复位通过，两路 1Gbps/Full link up（2026-12-30 晚）

第三次烧录（DTS 已含 §8.6 `snps,reset-gpio` + §8.7 `motorcomm,clk-out-frequency-hz = <125000000>`）后的完整过滤日志（21:22 再次采集）：

```text
[    0.236] rk_gmac-dwmac fe010000.ethernet: clock input from PHY / TX delay(0x4f) / RX delay(0x26) / init for RGMII
[    0.434] rk_gmac-dwmac fe2a0000.ethernet: clock input from PHY / TX delay(0x3c) / RX delay(0x2f) / init for RGMII
[    3.811] rk_gmac-dwmac fe010000.ethernet eth0: PHY [stmmac-1:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
[    3.951] dwmac4: Master AXI performs any burst length
[    3.983] rk_gmac-dwmac fe010000.ethernet eth0: No Safety Features support found
[    4.047] rk_gmac-dwmac fe010000.ethernet eth0: IEEE 1588-2008 Advanced Timestamp supported / registered PTP clock
[    4.047] rk_gmac-dwmac fe010000.ethernet eth0: configuring for phy/rgmii link mode
[    4.099] rk_gmac-dwmac fe2a0000.ethernet eth1: PHY [stmmac-0:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
[    4.239] dwmac4: Master AXI performs any burst length
[    4.271] rk_gmac-dwmac fe2a0000.ethernet eth1: No Safety Features support found
[    4.335] rk_gmac-dwmac fe2a0000.ethernet eth1: IEEE 1588-2008 Advanced Timestamp supported / registered PTP clock
[    4.339] rk_gmac-dwmac fe2a0000.ethernet eth1: configuring for phy/rgmii link mode
[   19.503] rk_gmac-dwmac fe010000.ethernet eth0: Link is Up - 1Gbps/Full - flow control off
[   70.711] rk_gmac-dwmac fe010000.ethernet eth0: Link is Down
[   88.975] rk_gmac-dwmac fe2a0000.ethernet eth1: Link is Up - 1Gbps/Full - flow control off
```

- `PHY [stmmac-1:01]` 对应 `fe010000`（即 `&gmac1` / mdio1 / 物理 NET1=J4），在 Linux 里编号为 **eth0**；`PHY [stmmac-0:01]` 对应 `fe2a0000`（`&gmac0` / mdio0 / 物理 NET0=J3），编号为 **eth1**。
- 两次 `Register MEM_TYPE_PAGE_POOL RxQ-0`、`configuring for phy/rgmii link mode` 是开机时 rootfs 自动 `ifconfig up` 触发 `stmmac_open()`，全程无报错；`Master AXI performs any burst length`、`No Safety Features support found`、PTP clock 均为主线上电正常打印，不是错误。

`ifconfig`（eth0 link up 时 / eth0 link down、eth1 link up 时）：

```text
eth0      Link encap:Ethernet  HWaddr EE:51:8C:96:CE:FE
          inet6 addr: fe80::e984:41d2:ebdf:c99d/64 Scope:Link
          UP BROADCAST RUNNING MULTICAST  MTU:1500  Metric:1
          RX packets:0 errors:0 dropped:0 overruns:0 frame:0
          TX packets:9 errors:0 dropped:0 overruns:0 carrier:0
          Interrupt:21
eth1      Link encap:Ethernet  HWaddr EA:51:8C:96:CE:FE
          UP BROADCAST MULTICAST  MTU:1500  Metric:1
          RX packets:0 ... TX packets:0 ... Interrupt:23
```

（随后拔插测试 eth0 Link Down、eth1 Link Up，eth1 TX 变为 10；eth0 在 link down 后 TX 13/dropped 2，RX 仍为 0。）

**结论**：

1. §8.7 的 CLKOUT125 修复有效：`Failed to reset the dma`、`stmmac_hw_setup: DMA engine initialization failed`、`__stmmac_open: Hw setup failed` 全部消失，`stmmac_open()` 走到 `phylink_start()`，PHY 自协商成功。
2. 两路 PHY 都能与对端协商到 `1Gbps/Full`（eth0 一次、eth1 一次，逐口拔插测试）；`eth0` 的 `Link is Down` 是拔线导致，不是驱动掉链。
3. 设备树/时钟/复位/MAC 侧路径已通，**目前只剩数据收发验证**。`ifconfig` 里两路都只有 IPv6 link-local、**没有 IPv4 地址**，`TX 9/10` 是内核给 link-local 发的 DAD/MLD/RS 组播，对端未回包时 `RX 0` 是正常现象，不能据此判定 RX 不通；但若对端是交换机/已配置主机，长时间 RX 仍为 0 则要查 RGMII RX 延时（见下）。
4. 两路 MAC 地址为 `EE:51:8C:96:CE:FE` / `EA:51:8C:96:CE:FE`（本地管理位 bit1=1，仅首字节不同），像是未写 `local-mac-address`/vendor storage 时运行时生成的随机 MAC，每次启动可能变化；批量测试可先不管，量产前建议在 DTS 或 vendor storage 固定。

**下一步：静态 IP 收发验证**

```sh
# 板端（eth0 接对端，对端配同网段 IP，例如 192.168.50.1/24）
ifconfig eth0 192.168.50.10 netmask 255.255.255.0 up
ping -c 5 192.168.50.1
cat /sys/class/net/eth0/statistics/rx_packets /sys/class/net/eth0/statistics/tx_packets
```

- 也可以两块板/两个口直连：`eth0 192.168.50.10` ↔ `eth1 192.168.50.11`，互相 ping，一次验证 TX+RX。
- 期望：`ping` 通、`RX packets` 随请求增长、无 `rx_errors/rx_crc_errors/rx_length_errors`。

**如果 ping 不通 / TX 增长但 RX 不增长**（按顺序排查）：

1. 对端确认已配 IP、网线/交换机千兆口正常；`ip -s link show eth0` 看 `RX errors/dropped` 是否增长。
2. 若 `tx` 正常增长、对端抓不到包或对端回包板端 `RX=0`：优先怀疑 **RGMII RX 延时**，当前 `tx_delay/rx_delay` 沿用 5.10 参考值（GMAC0 `0x3c/0x2f`、GMAC1 `0x4f/0x26`）；可把 `phy-mode` 临时改 `"rgmii-id"`（由 YT8531 内部延时替代 MAC 延时，同时把 `tx_delay/rx_delay` 设 0 或保留对照）做 A/B 测试，或微调 `rx_delay`。
3. 若对端也收不到：查 `motorcomm.c` 相对 5.10 的初始化差异（§6.4：`0xa012=0xd0`、`0xa010=0xdbcf`、100M BGS 微调），这部分属 C 代码，由你决定是否移植。
4. 说明：`ethtool`/`iperf3` 需 rootfs 带对应工具；没有 `ethtool` 时用 `ifconfig`/`ip -s link`/`dmesg` 判断链路与计数即可。

### 8.9 静态 IP 测试的两个坑（2026-12-30 21:30）

板端操作：

```sh
ifconfig eth1 192.168.50.10 netmask 255.255.255.0 up
ping -c 5 192.168.50.1            # 100% packet loss
# 期间日志：
#   fe2a0000.ethernet eth1: Link is Up - 100Mbps/Full - flow control rx/tx
#   fe010000.ethernet eth0: Link is Up - 100Mbps/Full - flow control rx/tx
ifconfig eth0 192.168.50.11 netmask 255.255.255.0 up
```

**坑 1：同一块板子的 eth0 / eth1 互为对端时，不能用 `ping` 对方 IP 来测线路。**

- eth0 配 `192.168.50.11`、eth1 配 `192.168.50.10` 后，`ping 192.168.50.10`（或反过来）目标地址是本机地址，内核走 `local` 路由表经 **loopback** 本地回环应答，报文不会从另一个网口发出去，即使 `ping -I eth0` 也不行（本机 IP 仍是 local 路由）。所以这样 ping「通」也证明不了网线/PHY 收发；实际测试中 `ping 192.168.50.1` 失败只是因为 .1 这个地址根本不存在/没有主机应答。
- `ifconfig` 里 `RX 3~7 / TX 12~16` 的小计数是 IPv6 DAD/MLD/RS、ARP 广播等背景流量，不是互 ping 流量；`eth1` 的 `TX dropped:2` 出现在链路重新协商/100M link up 前后。
- 另外两个口配在同一网段 `192.168.50.0/24` 时，即使接了外部主机，路由/ARP 也会二义（ARP flux，可能从错误的接口回 ARP）；测试时建议两口配不同网段并加 `ping -I <iface>`。

**正确的两种测法**：

1. **外部对端（推荐）**：网线接 PC/另一块板，对端配同网段静态 IP。
   - 测 eth1（J3/NET0）：PC 配 `192.168.50.1/24` ←直连→ J3，板 `ifconfig eth1 192.168.50.10/24 up`，板 `ping -I eth1 -c 5 192.168.50.1`；反向 PC `ping 192.168.50.10`。
   - 测 eth0（J4/NET1）：另接一个口/交换机，PC 该口配 `192.168.60.1/24`，板 `ifconfig eth0 192.168.60.11/24 up`，`ping -I eth0 -c 5 192.168.60.1`。
   - PC 是 Windows 时注意关闭该网卡防火墙（ICMP 回显）并确认已配静态 IP；对端存在但不同网段/防火墙拦 ICMP 时也会表现为 100% loss。
2. **同一块板两端口直连 + 网络命名空间**（需 rootfs 有 `ip`（iproute2）且内核开了 `CONFIG_NET_NS`；`ifconfig` + busybox 环境通常没有 `ip netns`）：
   ```sh
   ip netns add ns1
   ip link set eth1 netns ns1
   ip netns exec ns1 ip addr add 192.168.50.10/24 dev eth1
   ip netns exec ns1 ip link set eth1 up
   ifconfig eth0 192.168.50.11 netmask 255.255.255.0 up
   ping -I eth0 -c 5 192.168.50.10     # 此时 .10 不在本 ns，才会真正走 eth0→网线→eth1
   ```
   没有 `ip netns` 时用方案 1。

**坑 2：当前两口都协商成 100Mbps/Full，不是最初的 1Gbps/Full。**

- 日志 `Link is Up - 100Mbps/Full - flow control rx/tx` 是 PHY 自协商结果，驱动没报错；`flow control rx/tx` 表示 pause 能力协商正常，不影响 ping。
- 若两口是网线直连却只有 100M，通常是网线只有 4 芯/线序不对/接触不良（千兆必须 8 芯全通）；若接的是百兆交换机/路由器口，也只会有 100M。换一根 8 芯超五类/六类线或接千兆交换机/千兆网卡后再看是否回到 1Gbps，再跑 iperf3。

### 8.10 接路由器（网关 192.168.3.1）首测：ARP incomplete（2026-12-30 21:39）

现场操作（eth1 接路由器 LAN 口，PC 同路由器下，网关 `192.168.3.1`）：

```text
# ifconfig eth0 down; ifconfig eth1 192.168.3.200 netmask 255.255.255.0 up
# route add default gw 192.168.3.1  -> File exists（rootfs/之前已有默认路由）
# ping -c 5 192.168.3.1            -> 100% packet loss
# cat /proc/net/arp
192.168.3.1  0x1  0x0  00:00:00:00:00:00  *  eth1   # incomplete，没收到网关 ARP 应答
```

同时 `dmesg`：
- `eth1: Link is Up - 1Gbps/Full - flow control off`（多次，说明网线/PHY 自协商到千兆正常，比之前的 100Mbps 好）；
- 执行 `ifconfig eth0 down` 约 120s 后出现 `page_pool_release_retry() stalled pool shutdown: id 5, 1 inflight 120 sec`（eth0 关闭时有一个 RX page 未回收；暂不阻塞 eth1，先记录，若反复出现再查 stmmac 收包回收路径）；
- `cat /sys/class/net/eth0/carrier` 返回 `Invalid argument` 是因为 eth0 已 down（未 up 时读 carrier 返回 -EINVAL），正常。

**判断**：请求已发出（ARP 表建了 incomplete 表项），但没收到网关的 ARP reply；只凭板端日志无法区分是「板子 RX 收不到」还是「对端/网段/端口问题」。需要反向验证：

1. **PC 侧**：`ipconfig` 确认 PC 在 `192.168.3.x/24`、网关 `192.168.3.1` 且 `ping 192.168.3.1` 通；然后 `ping 192.168.3.200`。
   - PC 能 ping 通 `.200`：板子 TX/RX 和网线都正常，问题在 .200 冲突/路由器配置，换 `192.168.3.201` 或 `udhcpc -i eth1 -q -n` 再试；
   - PC 也不通：PC 上 `arp -a` 看 `.200` 是否 incomplete；ping 的同时在板端看 `eth1` 的 `RX packets` 是否增长。
2. **板端**：`for f in rx_packets rx_errors rx_dropped rx_crc_errors rx_length_errors rx_over_errors rx_frame_errors tx_packets tx_errors tx_dropped; do echo -n "$f="; cat /sys/class/net/eth1/statistics/$f; done`，以及 `ifconfig eth1`、`route -n`。
   - PC ping 板时板 RX 增长但 PC 仍收不到 ARP 应答 → 查 TX/协议栈；
   - 板 RX 始终不增长 → 重点怀疑 RGMII RX 路径（§8.8 的 `phy-mode = "rgmii-id"` 对照 / 检查 rx_delay）。
3. 另注意：板子 `eth1` 的 MAC `EA:51:8C:96:CE:FE` 是本地管理随机地址，路由器可正常学习；如路由器做了 MAC 绑定/过滤需放行。

### 8.11 对照正点原子内核（kernel-zhengdianyuanzi）：DTS 一致，问题在 motorcomm 初始化（2026-12-30 21:50）

21:42 板端实测（eth1 接 192.168.3.1 路由器）：

```text
# udhcpc -i eth1 -q -n
udhcpc: broadcasting discover   (3 次)
udhcpc: no lease, failing
# ifconfig eth1
RX packets:7 ... TX packets:89 ... dropped:8
# route -n    (空，udhcpc 失败后地址/路由被清)
```

- 3 次 DHCP discover 只涨 TX、RX 停在 7，网关 ARP 仍 incomplete → 千兆下 RGMII 方向数据没通；
- 期间 `page_pool_release_retry() stalled pool shutdown: id 5, 1 inflight ... 181/241/302 sec` 约每 60s 重复，是之前 `ifconfig eth0 down` 遗留的 RX page 未回收打印，与当前 eth1 测试无直接关系，先记录。

**严格核对工作内核 `I://home//user//ztl//kernel-zhengdianyuanzi`（Linux 5.10.226，编译产物 `ztl-YM568-linux.dtb`）**：

| 项 | 工作内核 5.10 | 当前 7.3.8 | 是否一致 |
|---|---|---|---|
| `&gmac0` / `&gmac1` | `phy-mode="rgmii"`、`clock_in_out="input"`、`tx_delay/rx_delay=0x3c/0x2f`、`0x4f/0x26`、`snps,reset-gpio` GPIO2_D3/D1、`reset-delays-us=<0 20000 100000>` | 完全相同 | ✅ |
| pinctrl 组 | `gmac0_miim/tx_bus2/rx_bus2/rgmii_clk/rgmii_bus/clkinout`、`gmac1m1_*` | 逐字节相同（含 drv_level_2/1） | ✅ |
| 时钟 | `gmac0_clkin/gmac1_clkin` fixed-clock 125M（在 `rk3568.dtsi`），`clk-rk3568.c` mux 定义 | 同一套 mux，fixed-clock 加在 evb1 dts 根节点 | ✅ |
| IO 域 | `vccio4/vccio6-supply = <&vcc_1v8>` | 相同 | ✅ |
| PHY `reg` | 工作树 evb1 dtsi 写 `phy@0 / reg=<0x0>`（与本板 strap 0x01 不符；5.10 旧 mdio 有扫描兜底，本板 7.3.8 实测地址 0x1 可枚举） | `ethernet-phy@1 / reg=<0x1>` | 按原理图 0x1 正确，不改 |
| 驱动 | `drivers/net/phy/motorcomm.c` 与 `kernel-5.10` **md5 相同**：`yt8531_config_init()` 写 `0xa012=0xd0`、`yt8531_rxclk_duty_init()`（0xa039~0xa041）、`0xa010=0xdbcf`、`0x57` BGS | 7.3.8 主线无 duty init、无 `0xa012=0xd0` 整字写、`yt8531_set_ds()` 默认 ds=3、无 BGS | ❌ 主要差异 |

**结论**：不是设备树延时值写错（工作内核同值），而是 7.3.8 主线缺了 5.10 厂商 YT8531 初始化的 4 项寄存器配置（见 §6.4），最可疑是 `yt8531_rxclk_duty_init()` 与 `0xa010=0xdbcf` 的 RXC/RXD 驱动强度。

**下一步（C 代码，2026-12-30 22:00 已由 AI 写入 `drivers/net/phy/motorcomm.c`，登记见 §8.3）**：在 `yt8531_config_init()` 中补：

```c
static int yt8531_rxclk_duty_init(struct phy_device *phydev)
{
	unsigned int value = 0x9696;
	int ret;

	ret = ytphy_write_ext_with_lock(phydev, 0xa040, 0xffff);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa041, 0xff);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa039, 0xbf00);
	if (ret < 0)
		return ret;
	if (phydev->interface == PHY_INTERFACE_MODE_RGMII_ID ||
	    phydev->interface == PHY_INTERFACE_MODE_RGMII_RXID)
		value = 0x4040;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03a, value);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03b, value);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03c, value);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03d, value);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03e, value);
	if (ret < 0)
		return ret;
	ret = ytphy_write_ext_with_lock(phydev, 0xa03f, value);
	if (ret < 0)
		return ret;
	return 0;
}
```

`yt8531_config_init()` 内（`rgmii_clk_delay_config` 之后、`auto-sleep` 之前）加：

```c
	ret = ytphy_write_ext_with_lock(phydev, 0xa012, 0xd0);
	if (ret < 0)
		return ret;
	ret = yt8531_rxclk_duty_init(phydev);
	if (ret < 0)
		return ret;
```

`yt8531_set_ds()` 调用之后（**必须在它之后**，否则 RXC/RXD 字段被覆盖）再加：

```c
	ret = ytphy_write_ext_with_lock(phydev, 0xa010, 0xdbcf);
	if (ret < 0)
		return ret;

	val = ytphy_read_ext_with_lock(phydev, 0x57);
	if (val < 0)
		return val;
	val = (val & ~(0xf << 8)) | (7 << 8);
	ret = ytphy_write_ext_with_lock(phydev, 0x57, val);
	if (ret < 0)
		return ret;
```

（`yt8531_config_init()` 里需加 `int val;` 变量；`_with_lock` 版本在 7.3.8 已存在，无需额外加锁；不要直接抄 5.10 不带锁的 `ytphy_write_ext`，因为 7.3.8 该函数内部不加锁。）

**若补完仍不通**（备选实验，每次只动一个变量）：
1. DTS 改 `phy-mode = "rgmii-id"`（`&gmac0`/`&gmac1` 都改）：PHY 侧加 1.95ns RX+TX 延时，MAC 侧由驱动写 0；测试是否恢复；
2. 保持 `rgmii`，在 0x00~0x7f 范围扫 `rx_delay`/`tx_delay`（目标让时钟沿落在 4ns 窗口中央，约 0x50/0x50 ≈ 2ns；当前 rx=0x2f 只有约 1.2ns）。可用 `devmem` 先读回 GRF 验证是否写入：`devmem 0xFDC60380 32` 应读到 `0x2f3c`（GMAC0 CON0），`devmem 0xFDC60384 32` 应读到 `0x13/0x1b`（RGMII sel + delay enable）；若无 `devmem` 就每次改 DTS 重编。

### 8.12 第四轮：补 motorcomm 4 项初始化后仍 RX≈0（2026-12-30 22:06）

补丁写入并重编烧录后，板端日志：

```text
[    3.947249] rk_gmac-dwmac fe010000.ethernet eth0: PHY [stmmac-1:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
[    4.335256] rk_gmac-dwmac fe2a0000.ethernet eth1: PHY [stmmac-0:01] driver [YT8531 Gigabit Ethernet] (irq=POLL)
[   20.079234] rk_gmac-dwmac fe2a0000.ethernet eth1: Link is Up - 1Gbps/Full - flow control off
eth1  RX packets:3 errors:0 dropped:0 overruns:0 frame:0
      TX packets:14 errors:0 dropped:0 overruns:0 carrier:0
udhcpc -i eth1 -q -n            → 3 次 discover，no lease
ping -I eth1 192.168.3.1        → 5 发 0 收 100% loss
/proc/net/arp                   → 192.168.3.1 0x0 incomplete eth1
```

结论：§8.11 的 4 项初始化补丁**没有**让 RX 恢复（RX 仍个位数、errors 0、仍是 TX 有计数 RX 无）。至此已排除：DTS 延时值与工作内核一致、PHY 侧 4 项寄存器初始化一致；剩下两种可能必须先分清：

- **A：TX 也没真正上线**（MAC/DMA 计数在涨，但 PHY 没把帧正确发出去，对端不回 → RX 自然≈0、errors 0）。RGMII 时序（tx/rx delay 或 125M 时钟）错、MAC 速率配置错都会是这种表现；
- **B：只有 RX 方向坏**（对端发的帧 MAC 收不到）。

**下一步：不需要重新编译的现场诊断**（结果回填本节）：

1. 读 GRF 校验延时是否真的写进去了：
   ```sh
   devmem 0xFDC60380 32   # GMAC0 CON0，期望 0x00002f3c
   devmem 0xFDC60384 32   # GMAC0 CON1，期望 bit4 + bit1:0 = 0x13（RGMII + RX/TX delay en）
   devmem 0xFDC60388 32   # GMAC1 CON0，期望 0x0000264f
   devmem 0xFDC6038c 32   # GMAC1 CON1，期望 0x13
   ```
2. 看 MAC 层错误计数：`ethtool -S eth1 | head -80`（看 `rx_crc_errors`/`rx_length_errors`/`tx_*` 是否在涨；无 ethtool 则跳过看 3、4）。
3. 看中断是否在走：`cat /proc/interrupts | grep -iE "eth|gmac|fe2"`，ping 前后各看一次。
4. **同网段 PC 分方向测**（板子 eth1 设 192.168.3.200、网线接路由器/交换机，PC 同网段）：
   - RX 方向：PC 上 `ping 192.168.3.200`（先 `arp -d`），板端再看 `ifconfig eth1` 的 RX 是否增加——涨了说明 **RX 路通、问题在 TX**；不涨说明 RX 路也不通；
   - TX 方向：PC 开 Wireshark 抓 `eth.addr == <板子当前 MAC>`（MAC 每启动随机，从 `ifconfig eth1` 抄），板端 `ping -I eth1 -c 3 192.168.3.1`，看 PC 能否抓到板子的 ARP 请求；抓不到就是 TX 没上线。

**根据结果的下一步**：
- 若 A（TX 也没上线）/ 两边都不通：优先把 `phy-mode` 改 `"rgmii-id"`（PHY 内部 1.95ns RX+TX 延时、MAC 延时清 0，`rxclk_duty_init` 会自动用 `0x4040`）做一次对照；或保持 `rgmii` 扫 `tx_delay/rx_delay`（每个口只改一个值，1G 下从 0x50/0x50 附近找窗口）。
- 若 B（RX 通、TX 不通）：查 tx_delay / PHY TX 时钟反相（`yt8531_link_change_notify` 在 100M 会写 `0xA003` bit14） / MAC speed 时钟。

### 8.13 第五轮：定位根因——7.3.8 `rgmii` 清掉了 YT8531 上电默认 2ns RXC 延时，改 `phy-mode = "rgmii-id"`（2026-12-30 22:15）

**本轮板端回传**（devmem / 中断）：
- `devmem 0xFDC60380 32` → `0x00002F3C`（GMAC0 CON0：rx=0x2f、tx=0x3c）；GMAC0 CON1 读到 `0x13`、GMAC1 CON1 读到 `0x13`（bit4=RGMII、bit1:0=RX/TX delay 使能）。说明 7.3.8 `rk3568_set_to_rgmii()` **已把延时正确写进 GRF**，不是延时没写进去。
- `/proc/interrupts`：eth1（IRQ23 / GICv3 59）计数 97、eth0（IRQ21 / GICv3 64）14 → MAC 中断在走（TX 完成中断为主），但 RX 计数仍个位数。
- 无 `ethtool`（busybox 环境），未取到 MAC 详细错误计数；PC 与板子都接同一个路由器（网关 192.168.3.1），PC 无法单独做抓包对端。

**根因（YT8531 应用说明/datasheet 寄存器定义）**：
- YT8531 **pin25（RX delay 配置脚，默认弱上拉）** → 扩展寄存器 `0xA001` bit8 = 1，即 **上电默认带 2ns RXC delay**；pin24（TX delay，默认弱下拉）→ `0xA003` bit3:0 = 0x1（150ps）。`0xA003` 默认值约 `0x0F1`（RX 段 13:10=0、TX GE 段 3:0=1、TX FE 段 7:4=0xf）。
- 7.3.8 主线 `ytphy_rgmii_clk_delay_config()` 在 `phy-mode = "rgmii"` 时执行：
  1. `ytphy_modify_ext(0xA001, RXC_DLY_EN, 0)` —— **清掉 bit8，把 PHY 默认 2ns RXC 延时关掉**；
  2. `ytphy_modify_ext(0xA003, RX_DELAY_MASK|GE_TX_DELAY_MASK, 0)` —— RX/GE-TX 延时字段也写 0。
  于是 PHY 侧延时为 0，只剩 MAC 侧 rx=0x2f（≈1.18ns）、tx=0x3c（≈1.5ns）。1G 下 RGMII 每 4ns 一个数据、时钟沿要落在窗口中央（≈2ns），RX 1.18ns 偏早约 1ns → MAC 采不到 RXD、帧不进 DMA（所以 RX 个位数、errors 仍为 0），TX 即便发得出去，路由器回的 ARP/ICMP 也收不到 → `ARP incomplete`、`udhcpc` 无 lease、ping 不通。这正对应你最早判断的“还是 rx 参数问题”。
- 5.10 工作内核（`kernel-zhengdianyuanzi`，`motorcomm.c` 与 `kernel-5.10` 相同）的 `yt8531_config_init()` **根本没有** `ytphy_rgmii_clk_delay_config()`，从不写 `0xA001` bit8 / `0xA003`：它沿用 PHY 上电默认的 2ns RXC + 150ps TX，再叠加 MAC 侧 GRF 延时（RX≈3.18ns、TX≈1.65ns），1G 窗口内可用 → 所以 5.10 能跑、7.3.8 不通。之前补的 4 项初始化（§8.3：`0xA012=0xd0`、rxclk duty、`0xA010=0xdbcf`、`0x57` BGS）并不覆盖这一项，所以补完仍不通。

**处理（DTS，已改）**：`arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts` 的 `&gmac0`、`&gmac1`：
- `phy-mode = "rgmii"` → **`"rgmii-id"`**；
- 结果：7.3.8 `ytphy_rgmii_clk_delay_config()` 在 `RGMII_ID` 分支把 `0xA003` 的 RX/GE_TX 都写 13（1.95ns），`0xA001` bit8 清 0；`rk3568_set_to_rgmii(0, 0)` 使 GRF 延时值写 0（CON0=0x00000000，CON1 仍 0x13 使能位）；
- §8.3 的 `yt8531_rxclk_duty_init()` 在 `rgmii-id` 下自动选 `0x4040`（fixed delay duty），与本次改动配套；
- `tx_delay`/`rx_delay` 属性保留但 rgmii-id 下不生效（保留只为避免 dwmac-rk 解析报错）；
- 预期总延时：TX≈1.95ns、RX≈1.95ns，1G/100M 都合适。

**重编烧录后验证**：
1. `devmem 0xFDC60380 32` 期望 `0x00000000`、`0xFDC60384 32` 期望 `0x13`（eth1=GMAC0）；`0xFDC60388`/`0xFDC6038c` 同理（eth0=GMAC1）；
2. `ifconfig eth1` 看 **RX 是否开始随广播上涨**；
3. `udhcpc -i eth1 -q -n` 或 `ifconfig eth1 192.168.3.200 && ping -I eth1 -c 5 192.168.3.1`，`/proc/net/arp` 应有 `192.168.3.1` 的 MAC；
4. 若仍不通：在 `&mdio0`/`&mdio1` 的 PHY 子节点加 `rx-internal-delay-ps` / `tx-internal-delay-ps`（150ps 步进：0/150/.../1950/2250）逐档微调；或在 rgmii-id 下把 MAC 侧 GRF 延时改回非 0 做组合验证（需改 dwmac-rk.c，属 C 改动）。

---

### 8.14 第六轮：`rgmii-id` 已生效，MAC 寄存器配置正常，仍 RX=0（2026-12-30 22:32）

**新 DTB 已确认生效**：
- `dmesg`：两路 `init for RGMII_ID`、`configuring for phy/rgmii-id link mode`、`eth0 20.6s Link is Up 1Gbps/Full`、`eth1 60.9s Link is Up 1Gbps/Full`，无新的 `Failed to reset the dma`；
- `devmem 0xFDC60380/88 32` = `0x00000000`（GRF 延时值清零），`0xFDC60384/8c 32` = `0x00000013`（bit4 RGMII 接口选择 + bit1/0 RX/TX 延时使能）。

**MAC 侧配置正常**：
- `devmem 0xFE2A0000 32`（GMAC0 = eth1 `MAC_CONFIG`）= `0x08072203`：
  - bit0 RE=1、bit1 TE=1（收/发使能）；
  - bit13 DM=1（全双工）；
  - bit15 PS=0、bit14 FES=0（速度编码 `00` = 1000M）；
  - bit16 JE、bit17 JD、bit18 BE、bit9 DCRS（`GMAC_CORE_INIT` 默认位）、bit27 IPC（校验和卸载）。
  - 结论：MAC 没有被关掉，速率/双工也按 1G 配置到位。

**仍不通的现象**：
- `ifconfig eth1`：`RX packets:0`（连路由器广播都没有）、`TX packets:13`，`errors/dropped` 均 0；
- PC（`192.168.3.101`，同 192.168.3.0/24）`ping 192.168.3.200` → `来自 192.168.3.101 的回复: 无法访问目标主机`（PC 自己的 ARP 请求没得到应答）；
- `/proc/interrupts`：eth1 的 `macirq`（IRQ23）在涨、RX 中断（IRQ24）为 0。

**判读**：改 `rgmii-id` 后 PHY 侧 `0xA003` RX/TX 各 1.95ns、MAC 侧 GRF 延时 0，按常规应落在 1G 窗口内，但 RX 依旧连广播都为 0、PC 也不通——说明问题**不只是延时数值的微调**，需要分清“帧有没有到 MAC”还是“到 MAC 没进 DMA”：

| 判据（eth1 = GMAC0，基址 `0xFE2A0000`） | 含义 |
|---|---|
| `devmem 0xFE2A0780 32`（MMC_RX_FRAMECOUNT_GB）| MAC 层收到并过过滤的帧数（good+bad）。**=0** → PHY→MAC 的 RGMII RX 根本没帧（时序/时钟/PHY 侧配置/引脚）；**>0** 而 netdev RX=0 → 问题在 MTL/RX 队列/DMA |
| `devmem 0xFE2A0794 32`（MMC_RX_CRC_ERROR）| >0 → 帧到了但采样/CRC 错（延时或时钟相位） |
| `devmem 0xFE2A0798 32`（MMC_RX_ALIGN_ERROR）| >0 → 对齐/符号错，典型 RGMII 时钟问题 |
| `devmem 0xFE2A07E0 32`（MMC_RX_ERROR）、`0xFE2A07D4`（MMC_RX_FIFO_OVERFLOW）| 异常帧 / FIFO 溢出 |
| `devmem 0xFE2A0718 32`（MMC_TX_FRAMECOUNT_GB）| 与 netdev TX=13 对照，确认计数同源 |
| `devmem 0xFE2A00A0 32`（GMAC_RXQ_CTRL0）| bit1=1（RXQ0 DCB 使能）应看到 `0x2` |
| `devmem 0xFE2A0C30 32`（MTL_RXQ_DMA_MAP0）| RXQ0→DMA chan0，应为 `0x00000000` |
| `devmem 0xFE2A0D30 32`（MTL_CHAN_RX_OP_MODE chan0）| 含 RSF(bit5)、RQS(29:20) 等，非 0 且 bit5=1 |
| `devmem 0xFE2A1108 32`（DMA_CHAN_RX_CONTROL chan0）| bit0 SR=1 表示 RX DMA 已启动；RBSZ 位段(14:1) 为缓冲大小 |
| `devmem 0xFE2A1104 32`（DMA_CHAN_TX_CONTROL chan0）| bit0 ST=1 表示 TX DMA 已启动（对照） |
| `devmem 0xFE2A0008 32`（GMAC_PACKET_FILTER）| 非 promisc 正常态，不应带 bit5（DBF 禁广播） |

**分支预案**：
- 若 `MMC_RX_FRAMECOUNT_GB` / `CRC_ERROR` / `ALIGN_ERROR` 有计数（>0）：属 RX 采样时序/时钟，下一步回到延时组合（`rx-internal-delay-ps`/`tx-internal-delay-ps` 或回 `rgmii` + MAC 延时）逐档扫；
- 若全 0 且 MTL/DMA 寄存器均正常：属 PHY→MAC 的 RGMII 通路本身（PHY 侧 MAC 接口配置、125M CLKOUT 实际频率、引脚复用/clkinout 方向、PHY 复位时序），下一步用 `devmem` 读 GRF/CRU 或对照 5.10 内核同条件寄存器值定位。

---

### 8.15 第七轮：MMC 判读——RX 一帧都没到 MAC，TX 路径工作正常（2026-12-30 22:40）

**本轮读数（eth1 = GMAC0，基址 `0xFE2A0000`，`phy-mode = "rgmii-id"`，link 1Gbps/Full）**：

| 地址 | 寄存器 | 读数 | 判读 |
|---|---|---|---|
| `0xFE2A0780` | MMC_RX_FRAMECOUNT_GB | 首次粘贴被串口打乱、未单独复读；但 0784/078C 均 0 | RX good 帧 ≈ 0 |
| `0xFE2A0784` | MMC_RX_OCTETCOUNT_GB | `0x00000000` | 没有任何 RX 字节进 MAC |
| `0xFE2A078C` | MMC_RX_BROADCAST | `0x00000000` | 连广播都没进来（ARP 请求、IPv6 NS 都没有） |
| `0xFE2A0794` | MMC_RX_CRC_ERROR | `0x00000000` | 不是“采到但 CRC 错” |
| `0xFE2A0798` | MMC_RX_ALIGN_ERROR | `0x00000000` | 不是符号/对齐错 |
| `0xFE2A07E0` | MMC_RX_ERROR | `0x00000000` | 无错误帧计数 |
| `0xFE2A07D4` | MMC_RX_FIFO_OVERFLOW | `0x00000000` | RX FIFO 未溢出 |
| `0xFE2A0718` | MMC_TX_FRAMECOUNT_GB | `0x00000020`（32） | 与 netdev TX 计数同步增长，MMC 计数本身工作正常 |
| `0xFE2A0008` | GMAC_PACKET_FILTER | `0x00000404` | bit10 HPF=1、bit2 HMC=1（IPv6 组播地址加入，`dwmac4_set_filter` 正常行为）；bit5 DBF=0 → **广播允许**；PR/PM=0 非混杂 |
| `0xFE2A00A0` | GMAC_RXQ_CTRL0 | `0x00000000` | **异常点**：`stmmac_mac_enable_rx_queues()` 按 DCB 模式应写 bit1（`0x2`），实读为 0；待手工写回验证 |
| `0xFE2A0C30` | MTL_RXQ_DMA_MAP0 | `0x00000000` | RXQ0→DMA0 映射正常（字段 0 即 chan0） |
| `0xFE2A0D30` | MTL_CHAN_RX_OP_MODE(0) | `0x07F1C4E0` | 解码：RQS=0x7F（(127+1)×256=32KB RX FIFO）、RFD=3、RFA=4、EHFC=1、DIS_TCP_EF=1、RSF=1（store-and-forward）、RTC=0 → 正常 |
| `0xFE2A1108` | DMA_CHAN_RX_CONTROL | `0x00080C01` | bit0 SR=1 RX DMA 已启动；RBSZ 位段(14:1)=0x600（1536 字节） |
| `0xFE2A1104` | DMA_CHAN_TX_CONTROL | `0x00081011` | bit0 ST=1 TX DMA 已启动，bit4 OSF=1，bit12 TSE=1（与 `TSO feature enabled` 日志对应） |

**结论**：
1. **RX 完全“没到 MAC”**：MMC 的 RX 好帧、广播、CRC 错、对齐错、错误帧、FIFO 溢出**全部为 0**，说明不是“进了 DMA 丢了”也不是“CRC 错”，而是 PHY→MAC 的 RGMII RX 通路（RXC/RXD/RXDV 或 PHY 侧发送）根本没有交付任何一帧。MAC 配置（`MAC_CONFIG=0x08072203`）、过滤（允许广播）、MTL（RSF/32K）、DMA（SR=1）都是正常的。
2. **TX 侧 MAC 逻辑在发**：MMC_TX_FRAMECOUNT_GB=0x20 与 netdev TX 同步，但**尚不能证明帧上了网线**（见下 A 步）。
3. `GMAC_RXQ_CTRL0=0` 是唯一与主线代码预期（DCB 模式写 bit1 → 0x2）不符的读数，可能只是读法/版本差异，也可能 RX 队列确实没被使能；先用 `devmem` 手写验证。

**下一步实验（全部不用改代码/重编译，直接 `devmem` 在线试）**：

**A. 先在 PC 上确认 TX 有没有上线（判断是“仅 RX 坏”还是“双向坏”）**
```
arp -a | findstr 192.168.3.200
```
- 若出现 `192.168.3.200  ea-51-8c-96-ce-fe`（或当前 MAC）：说明板子发出的 ARP 请求到了 PC → **TX 上线、只坏 RX**；
- 若没有（`incomplete` 或没有该项）：板子发的 ARP 也没到 PC → **TX/RX 都不通**（重点查 PHY 的 RGMII 接口/时钟或引脚）。

**B. 手工使能 RX 队列（验证 0x00A0 的异常）**
```
devmem 0xFE2A00A0 32 0x00000002
devmem 0xFE2A00A0 32
```
- 回读若为 `0x2`，再让 PC `ping 192.168.3.200`，看 `ifconfig eth1` 的 RX 是否增长；若回读仍 0，说明该位在本芯片不可写/另有含义，放弃这条线。

**C. 在线扫 MAC 侧 RGMII 延时（关键实验）**
`rgmii-id` 下 CON1（`0xFDC60384`）的 bit1/0 延时使能已开，GRF CON0（`0xFDC60380`）的 `tx_delay = bit6:0`、`rx_delay = bit14:8` 可以**随时用 devmem 改写并立即生效**（不用重新 open 网卡）。先试“5.10 工作值 + PHY 1.95ns”的组合，再按 0x10 步进扫 RX：
```
devmem 0xFDC60380 32 0x2F3C
devmem 0xFDC60380 32
```
每次写完在 PC 上 `ping -n 5 192.168.3.200`（或直接 `ping -t 192.168.3.200` 持续发包），板上回 `ifconfig eth1` 看 RX 是否开始涨。若无变化再依次试（tx 固定 0x3c，改 rx）：
`0x003C`、`0x103C`、`0x203C`、`0x303C`、`0x403C`、`0x503C`、`0x603C`、`0x703C`
都不行则 rx 固定 0x2f 扫 tx：`0x2F00`、`0x2F10`、`0x2F20`、`0x2F40`、`0x2F50`、`0x2F60`、`0x2F70`。
- 任何一档 RX 开始增长（哪怕 CRC 错但 MMC 有计数）→ 就是延时窗口问题，找到可通档位再回写 DTS（或改用 PHY 侧 `rx-internal-delay-ps`/`tx-internal-delay-ps`）；
- 全部无效 → 与延时无关，走 D 步。

**D. 若 C 扫完仍全 0**：请在板子上换成 5.10 工作内核（`kernel-zhengdianyuanzi`）启动，确认以太网真的能 ping 通（`ifconfig eth1` RX 增长、`ping 192.168.3.1` 通），然后读同样的地址做基线对比：
```
devmem 0xFE2A0000 32
devmem 0xFE2A0008 32
devmem 0xFE2A00A0 32
devmem 0xFE2A0D30 32
devmem 0xFE2A1108 32
devmem 0xFE2A0780 32
devmem 0xFE2A0718 32
devmem 0xFDC60380 32
devmem 0xFDC60384 32
```
两份读数逐项比对，哪一项不同就查哪一级。

### 8.16 第八轮：PC 无板子 ARP、`RXQ_CTRL0` 直写不生效 → 用 MAC 内部回环 + 时钟/pinctrl 读来判定（2026-12-30 22:54）

用户回传：
- PC `arp -a | findstr 192.168.3.200` 两次均**无输出**（既没有 incomplete 也没有真实 MAC）；PC `ping -t 192.168.3.200` 全部“无法访问目标主机”（PC 自己 ARP 失败）。
- `devmem 0xFE2A00A0 32 0x00000002` 之后再 `devmem 0xFE2A00A0 32` 回读仍为 `0x00000000`。
- `devmem 0xFDC60380 32 0x2F3C` 后（相当于 rgmii-id 的 PHY 1.95/1.95ns + MAC 0x3c/0x2f）PC 仍 ping 不通。

判读：
1. PC 的 ARP 表为空说明板的 ARP 请求很可能也没上到路由器/PC（TX 也未真正上线）；但 PC 走 WiFi、中间是路由器，存在 AP 隔离/不转发广播的可能，所以**还不能 100% 排除“仅 RX 坏”**。
2. 直写 `0xFE2A00A0` 不生效有两种解释：① 该寄存器/位在本核上语义不同或只读；② **devmem 写根本没落到硬件**（此前写 `0xFDC60380` 也没回读，无法区分）。因此先要验证 devmem 写是否有效。
3. 不再盲改驱动/DTS，先用 **MAC 内部回环（`GMAC_CONFIG` bit12 `LM`）** 做不依赖外部网络、也不依赖 PHY 的判定。

**A. MAC 内部回环（关键）**：mac 端循环，eth1 保持 up 时依次执行（不写注释）：

```
devmem 0xFE2A0000 32
devmem 0xFE2A0780 32
devmem 0xFE2A0000 32 0x08073203
devmem 0xFE2A0000 32
ping -I eth1 -c 3 192.168.3.1
devmem 0xFE2A0780 32
devmem 0xFE2A0784 32
ifconfig eth1
devmem 0xFE2A0000 32 0x08072203
devmem 0xFE2A0000 32
```

`0x08072203` 是当前 `MAC_CONFIG`（RE/TE/DM/JD/BE/JE/IPC 等），`0x08073203` 为加上 bit12 `LM`（`GMAC_CONFIG_LM`，`dwmac4_set_mac_loopback()`）。最后两行恢复原值。

判读表：

| 观察 | 结论 |
|---|---|
| 写 `0x08073203` 后回读 `0xFE2A0000` 仍是 `0x08072203`（bit12 没置上） | devmem 写被内核拦（`/dev/mem` 写无效），之前所有在线写的结论作废，改走 DTS/驱动改动测试；有必要时在 cmdline 加 `iomem=relaxed` 或确认 `CONFIG_STRICT_DEVMEM`/`CONFIG_IO_STRICT_DEVMEM` |
| 回读 bit12=1，且 `0xFE2A0780`（RX 好帧）从 0 变大（`ifconfig` RX 也涨、甚至 ping 通） | MAC TX→RX、DMA、MTL 队列链路都正常；故障只在 **MAC↔PHY 的 RGMII**（PHY 侧寄存/延时/引脚），下一步用 MDIO 读 PHY 实际寄存器值核对（见 C） |
| 回读 bit12=1，但 `0xFE2A0780` 仍 0 | 与 PHY、引脚无关：MAC 内部 RX 通路/队列就没通，重点查 `RXQ_CTRL0=0`（能否写进去）与 7.3.8 stmmac 的 RX 初始化路径 |

**B. 时钟与引脚复用读回（debugfs 已开 `CONFIG_DEBUG_FS=y`）**

```
mount -t debugfs none /sys/kernel/debug
cat /sys/kernel/debug/clk/clk_summary | grep -i gmac
cat /sys/kernel/debug/pinctrl/*/pinmux-pins | grep -iE "gmac|ethernet"
```

- `clk_summary` 预期链路：`gmac0_clkin`(125M) → `clk_gmac0`(125M) → `clk_gmac0_rgmii_speed`(125M) → `clk_gmac0_rx_tx`(125M)；任一 rate 不对或未 enable 即时钟问题（尤其 `clk_gmac0_rx_tx` 不是 125M 时，MAC 的 TXC 与收发时序全错，能同时解释 link up + 双向不通 + 寄存器正常）。
- `pinmux-pins`：GMAC0 的 MDIO 与 RGMII 数据/时钟引脚应显示 `fe2a0000.ethernet` 占用且 function 为 `gmac0`（group `gmac0_miim`/`gmac0_rgmii_bus`/`gmac0_rgmii_clk` 等）；若显示 gpio 或其他设备，说明引脚复用被抢。

**C. 备选（A 判为“MAC 正常、问题在 PHY/RGMII”时）**：绕过 ethtool，用 GMAC4 的 MDIO 寄存器（`0xFE2A0200` 地址 / `0xFE2A0204` 数据，PHY 地址 1；CSR 时钟 125MHz → `clk_csr=3`，读命令字 `0x0020030D | (reg<<16)`、写命令字 `0x00200305 | (reg<<16)`，先写数据再写地址并轮询 bit0 清 0）读 PHY 的 `0x1E`/`0x1F` 扩展页，核对 `0xA001`（bit8 RXC_DLY_EN）、`0xA003`（RX/GE_TX 延时）、`0xA010`（`0xdbcf`）、`0xA012`（`0xd0`）、`0xA03A~0xA03F`（`0x4040`）是否真的生效。

---

### 8.17 第九轮：时钟/引脚均正常，MAC 内部回环下 RX 仍 0 → 锁定 MAC 内部 RX，唯一异常 `RXQ_CTRL0=0`（2026-12-30 23:04）

**一、时钟（`cat /sys/kernel/debug/clk/clk_summary | grep -i gmac`）**

| 时钟 | 频率 | 使能 | 消费者 | 判读 |
|---|---|---|---|---|
| `gmac0_clkin` | 125000000 | Y | — | PHY CLKOUT→MAC 的 125M 输入在 |
| `clk_gmac0` | 125000000 | Y（2 次） | `fe2a0000.ethernet` (`stmmaceth`) | MAC 主时钟正常 |
| `clk_gmac0_rgmii_speed` | 125000000 | Y | — | RGMII 速率时钟 125M（=1G） |
| `clk_gmac0_rx_tx` | 125000000 | Y（2 次） | `fe2a0000.ethernet` (`clk_mac_speed`) | **收发主时钟 125M 正常** |
| `aclk_gmac0` / `pclk_gmac0` / `clk_gmac0_ptp_ref` | 300M / 100M / 62.5M | Y | `fe2a0000.ethernet` | AXI/APB/PTP 正常；`rx_div*`/`tx_div*` 为 0 属未选用分支 |
| `gmac1_*`（`fe010000.ethernet`） | 同上 | Y | 同上 | 两路一致 |

结论：**时钟排除**（`rx_tx` 若不对会同时造成"link up + 收发全坏"，这里 125M 正确且已使能）。

**二、引脚复用（`pinmux-pins | grep -iE "gmac|ethernet"`）**

- GMAC0：pin 67~84（gpio2-3…2-20）全部 `fe2a0000.ethernet`，function `gmac0`，组 `gmac0-rgmii-bus` / `-rgmii-clk` / `-tx-bus2` / `-rx-bus2` / `-clkinout` / `-miim`；
- GMAC1：pin 126~145 全部 `fe010000.ethernet`，function `gmac1`，组 `gmac1m1-*`；
- 没有任何一个引脚落在 GPIO 或其他设备上。

结论：**引脚复用排除**（pinctrl 已生效、无抢脚）。

**三、MAC 内部回环（`GMAC_CONFIG` bit12 `LM=1`）**

| 步骤 | 读数 | 判读 |
|---|---|---|
| 写前 `devmem 0xFE2A0000 32` | `0x08072203` | 正常（RE/TE/DM/1000M） |
| `devmem 0xFE2A0000 32 0x08073203` 后回读 | `0x08073203` | **devmem 写 MAC 寄存器有效**，bit12 LM=1 已置上 |
| `ping -I eth1 -c 3 192.168.3.1` | `3 packets transmitted, 0 received, 100% packet loss` | 回环下仍收不到 ARP/IPv4 |
| `devmem 0xFE2A0780 32` / `0xFE2A0784 32` | `0x00000000` / `0x00000000` | MMC RX 好帧/字节仍为 0 |
| `ifconfig eth1` | RX 0、TX 56（14100 B）、errors 0 | TX 在走，RX 完全为 0 |
| 写回 `0x08072203` 后回读 | `0x08072203` | 恢复成功 |

**结论与判读**：

1. 时钟、引脚、PHY/RGMII 全部排除：PHY 侧 1Gbps link up，MAC 内部回环（不经过 RGMII 线）同样一帧都收不到。
2. `/dev/mem` 写 GMAC0 寄存器是有效的（`MAC_CONFIG` 写什么读回什么），所以此前"写 `0xFE2A00A0=0x2` 读回 0"**不是 devmem 全局失效**，而是该寄存器本身没被写进去/被清掉。
3. 整个 MAC 中唯一与主线预期不符的仍是 **`GMAC_RXQ_CTRL0 (0x0A0) = 0`**：
   - DWC_ether_qos 中 `RXQnEN` 每队列 2 bit：`00`=禁用、`01`=AV、`10`=DCB（`GMAC_RX_AV_QUEUE_ENABLE(q)=BIT(2q)`、`GMAC_RX_DCB_QUEUE_ENABLE(q)=BIT(2q+1)`）；
   - `dwmac4_rx_queue_enable()`（5.10 工作内核与 7.3.8 逐行一致）对 queue0 的 DCB 写 `BIT(1) = 0x2`；
   - 7.3.8 `stmmac_hw_setup()` → `stmmac_mtl_configuration()` → `stmmac_mac_enable_rx_queues()` 必然执行（`rx_queues_to_use` 默认 1，`stmmac_mtl_setup()` 无条件把 `rx_queues_cfg[0].mode_to_use` 置 `MTL_QUEUE_DCB=1`），并且 `rx_queue_enable` 回调在 `dwmac4_ops/dwmac410_ops/dwmac510_ops` 中都已挂 `dwmac4_rx_queue_enable`（三张表已 diff 过，410/510 仅差 safety/rxp）；
   - RXQ0EN=00 时 MAC 收到的帧不进 MTL/DMA，可同时解释"真实链路 RX 全 0（MMC 全 0）"与"内部回环 RX 也 0"。
4. 尚待查清：`0xFE2A00A0` 为什么写了不留（RE=1 时写被忽略？RE 置 1 会清零？还是该核/该位语义不同）→ 用下面实验区分，顺带做 5.10 基线对照。

**下一步实验（devmem 在线，一行一条、不带注释）**

测试 1：读核能力 + 双口对照

```
devmem 0xFE2A011C 32
devmem 0xFE2A0120 32
devmem 0xFE2A0124 32
devmem 0xFE2A0114 32
devmem 0xFE2A00A0 32
devmem 0xFE0100A0 32
```

- `0x11C` = HW_FEATURE0（bit0/1 MII/GMII sel）、`0x120` = HW_FEATURE1（RXFIFOSIZE bit4:0、TXFIFOSIZE bit10:6、DCBEN bit16、SPH bit17、TSO bit18、AVSEL bit20）、`0x124` = HW_FEATURE2（RXQCNT bit5:0 → 队列数 = 值+1、TXQCNT bit11:6、RXCHCNT 17:12、TXCHCNT 21:18）、`0x114` = GMAC_DEBUG（bit0 RPESTS、bit16 TPESTS、18:17 TFCSTS、2:1 RFCFCSTS）；
- `0xFE0100A0` 是 GMAC1（eth0）的 `RXQ_CTRL0`，与 GMAC0 对照是否同样读到 0。

测试 2：`RE=0` 时写 `RXQ_CTRL0`，恢复 `RE` 后回读，然后立刻做回环

```
devmem 0xFE2A0000 32
devmem 0xFE2A0000 32 0x08072202
devmem 0xFE2A0000 32
devmem 0xFE2A00A0 32 0x00000002
devmem 0xFE2A00A0 32
devmem 0xFE2A0000 32 0x08072203
devmem 0xFE2A00A0 32
devmem 0xFE2A0000 32 0x08073203
devmem 0xFE2A0000 32
devmem 0xFE2A0718 32
ping -I eth1 -c 5 192.168.3.1
devmem 0xFE2A0780 32
devmem 0xFE2A0784 32
devmem 0xFE2A0718 32
devmem 0xFE2A00A0 32
ifconfig eth1
devmem 0xFE2A0000 32 0x08072203
devmem 0xFE2A0000 32
```

判读：

| 现象 | 结论 |
|---|---|
| 第 5 行（RE=0 写后回读）= `0x2`，第 7 行（RE=1 后）仍 `0x2`，回环 `0x780` > 0 | RXQ0 使能后 MAC 内部回环能收帧 → **根因确认是 RXQ0 未使能**，改 C（`stmmac_hw_setup` 在 `stmmac_mac_set(true)` 后再使能一次 RX 队列 + 打印 `RXQ_CTRL0` 回读） |
| 第 5 行 = `0x2`，第 7 行变 `0`（或回环 `0x780` 仍 0） | RE=1 会把 `RXQ_CTRL0` 清掉/禁止写 → 看 5.10 基线如何保持（C 侧要在 RE=1 之后再写并回读校验） |
| 第 5 行仍为 `0`（RE=0 也写不进） | 该寄存器在此核上不是普通可写位/另有解锁条件 → 以 5.10 基线读数为准再定位，同时怀疑回环失败的其它原因 |
| 第 10 行 `0x718`（TX 帧数）比 `ping` 前不涨 | ping 帧根本没发出（回环实验本身不成立），另查 TX 队列/`netif` 状态 |

测试 3（关键基线，换 5.10 工作内核启动后，在能 ping 通的状态下读）

```
devmem 0xFE2A0000 32
devmem 0xFE2A00A0 32
devmem 0xFE0100A0 32
devmem 0xFE2A011C 32
devmem 0xFE2A0120 32
devmem 0xFE2A0124 32
ifconfig
```

- 若 5.10 的 `0xFE2A00A0 = 0x2`（或 `0x1`/`0x3`）→ 7.3.8 确实没把 RXQ0 打开（或打开后被清），C 改动方向明确；
- 若 5.10 也是 `0` 却能收包 → `RXQ_CTRL0` 不是门控，回环失败要另找原因（再查 LM 回环语义/换 PHY 回环验证）。

> **§8.17 结论的两处修正（由 §8.18 的实测推翻）**：① 旧 5.10 固件 `0xFE2A00A0` **同样是 0** 却能正常收发（且 10 帧 LM 回环 RX=10）→ `RXQ_CTRL0=0` 不是门控，排除；② 7.3.8 上 LM 回环连 100M 都收不到（0x780=0），而 100M 真实链路却完全正常 → 7.3.8 下 LM 回环不可作判据。根因改为：**故障只在 1G**（100M 正常），见 §8.18。

---

### 8.18 第十轮：新内核 7.3.8 上 COM4 串口抓数 + 在线实验——**100M 通、1G 双向全断**（2026-12-31）

> 第十轮把「能 link 却收不到」彻底拆开了：7.3.8 在 **100M 下收、发都正常**（RX 327、`ping 192.168.3.1` 通），故障只在 **1G** 出现；而且 1G 不只是 RX=0，**TX 帧在对端也完全看不到**（主机 ARP 学不到板子 MAC、板子 `arping` 网关 0 应答）。§8.17 的两条判断（根因=`RXQ_CTRL0=0`、LM 回环可作判据）已被本轮基线推翻，见「四、排除清单」。

**一、抓数方式（全程 AI 走串口自动完成，无需人抄）**

- 工具：PowerShell `System.IO.Ports.SerialPort`，COM4 / 1500000-8N1。脚本 `home/user/cache/serial_run.ps1`（逐行下发命令、等提示符 `[#\$] $` 且静默 250ms 收尾）；每次的命令/输出对为 `newfw_cmdN.txt` / `newfw_outN.txt`（N=40~63），状态快照 `newfw_state*.txt`、扩展寄存器 `newfw_phy_ext.txt`。
- 串口终端会截断/丢字符：长命令和循环写成**单行**，或先 base64 传一个 `/tmp/*.sh` 再执行。
- PHY 寄存器两条通道：
  - GMAC4 MDIO：`0xFE2A0200` = `PA[25:21]|RDA[20:16]|CR[15:8]|op[3:2]|MB[0]`，读 `0x0029000D`、写 `0x00290005`；数据 `0xFE2A0204`。**注意并发**：link up 时 `phy_state_machine` 轮询会同时写这两寄存器，回读会读到别的寄存器（曾把 reg9 读成 reg1 的 `0x796D`）。**先 `ifconfig eth1 down` 停轮询再读写，或写完 `sleep 1` 再读**。
  - YT8531 扩展寄存器：`0x1E`(页选择)/`0x1F`(页数据)。写 `addr,val`：`0x204=addr; 0x200=0x3E0305` → `0x204=val; 0x200=0x3F0305`；读：`0x200=0x3F030D` → 读 `0x204`。
  - 写生效验证：`0xA003` 写 `0x2CFD` 回读 `0x2CFD`；reg9 写 `0x0300` 回读 `0x0300`。

**二、结论 1：100M 正常，1G 双向全断**

| 观测项 | 100M（冷启动默认） | 1G（devmem 写 reg9=0x0300 后协商） |
|---|---|---|
| 链路 | `Link is Up - 100Mbps/Full` | `Link is Up - 1Gbps/Full`，`carrier=1` |
| `ifconfig eth1` | RX 327 / TX 259，`ping 192.168.3.1` 2/2 通 | RX 再不增长（370→370），ping 100% loss |
| MMC RX 好帧 `0x780` / 字节 `0x784` | 增长 | **0 / 0** |
| MMC TX 帧 `0x718` | 增长 | 增长（MAC 认为发出去了） |
| MMC 错误计数（CRC/对齐/溢出/runt 等） | 0 | **全 0** |
| `/proc/interrupts` | eth1 IRQ23(TX)、IRQ24(RX) 都涨 | 只有 IRQ23 涨（610），**IRQ24 恒 0** |
| `GMAC_DEBUG 0x114` | — | 0（RPESTS 未挂起） |
| `GMAC_CONFIG 0x000` | `0x0807E203`（FES+PS=1） | `0x08072203`（PS=FES=0 → 1000M，DM=1） |
| GRF `0xFDC60380` / `…384` | 0 / 0x13 | 0 / 0x13（rgmii-id 下延时值 0，两路 delay enable=1） |
| `clk_gmac0_rgmii_speed` / `rx_tx` | 25M / 25M | 125M / 125M |
| 对端观测 | 通 | `arping -c3 -I eth1 192.168.3.1` → 0 应答；板子 `ping` 过主机后主机 `arp -a` 仍无 192.168.3.8；主机持续 `ping -t 192.168.3.8`（每秒 ARP 广播）→ 板 `rx_packets` 恒 0，只有 link-up 瞬间收到 3 个 60B 的免费 ARP |
| PHY 1000BASE-T 状态 `reg10` | — | **`0x0C00`**：bit10/bit11（Local/Remote Receiver Status）都置位 → **PHY 与对端的铜口 1G 链路本身是通的**，问题出在 **MAC ↔ PHY 的 RGMII 之间**（125M 域） |

**三、结论 2：延时/相位穷举完，1G 仍双向零流量**

| 实验 | 操作 | 结果 |
|---|---|---|
| PHY RX 延时 16 档 | 扩展 `0xA003` bits13:10 = 0..15（GE_TX 段保持 0xD） | 每档 rx_packets 不变 |
| 同上 + `RXC_DLY_EN=1` | 先写 `0xA001=0x8120`（bit8=1），再扫 16 档 | 每档不变 |
| MAC RX 延时 128 档 | GRF `0xFDC60380` bits14:8 = 0..127（写 `0x7F7F0000|(v<<8)`，CON1=0x13） | 恒 0 |
| 旧固件组合 | PHY 关内部延时 `0xA003=0x00F0` + GRF `tx=0x3c / rx=0x2f` | TX 仍不上线 |
| TX 时钟反相 | `0xA003` bit14 `TX_CLK_SEL_INVERTED=1` | 无变化（后恢复 `0x34FD`） |
| MAC 内部回环（LM=1） | `0xFE2A0000=0x08073203`（1G）/`0x0807F203`（100M），AF_PACKET 发 10 帧广播 | **7.3.8 两档均 RX=0**（旧 5.10 同法 10 帧→RX=10） |
| PHY 回环 | BMCR bit14：`0x204=0x5140; 0x200=0x200305` | 写不进（读回 0）、link 掉 → 放弃 |

- 早期 sweep 曾用「板子 ping 通不通」作判据——**无效**（ping 双向，TX 死了必然不通，会误判所有档都无效）。本轮改为单向观测（主机持续 ARP / 主机 ARP 表 / 板 `rx_packets`）后重做，结论一致：**延时不是原因**。
- MAC LM 回环在 7.3.8 上 100M 也收不到，而 100M 真实链路正常 → 这只是 7.3.8 下 LM 回环本身不工作（原因未细究），此后不要拿它当判据。

**四、排除清单（截至本轮）**

| 怀疑点 | 结论 | 依据 |
|---|---|---|
| `GMAC_RXQ_CTRL0=0` | 排除 | 旧 5.10 基线也是 0（§8.17 测试 3 的假设被否） |
| MAC 内部回环 / LM 语义 | 不作判据 | 7.3.8 100M 下 LM 回环也 0，但 100M 真实链路正常 |
| RGMII 延时/相位（PHY 16 档×2、MAC 128 档、旧固件组合、TX 反相） | 排除 | 上表 |
| 时钟频率与使能 | 排除（1G 下 125M 在） | `clk_summary`（§8.17、本轮） |
| pinmux 抢脚 | 排除 | `pinmux-pins`（§8.17） |
| IO 域 vccio6/vccio7 | 排除 | 7.3.8 DTS `&pmu_io_domains` 第 729/730 行已有 `vccio6=<&vcc_1v8>`、`vccio7=<&vcc_3v3>`（与旧 DTB 一致） |
| 队列/DMA/特性寄存器 | 仅 1 处差异，非原因 | 旧 5.10 基线 vs 7.3.8：`0x1004=0xE`、`0x1104=0x81011`、`0x1108=0x80C01`、`0x08=0x404`、`0x11C/120/124` 全同；仅 `0xD30`：旧 `0x07F1C4A0` / 新 `0x07F1C4E0`（bit6 DIS_TCP_EF） |

**五、顺带核对的源码事实（7.3.8 工作树，供下一步改动用）**

- `drivers/net/ethernet/stmicro/stmmac/dwmac-rk.c`：
  - `rk3568_set_to_rgmii()` 写 GRF CON0 = `rx<<8 | tx`、CON1 = `0x13`（RX/TXCLK_DLY_ENABLE + RGMII intf sel）；`rgmii-id` 时传入 (0,0) → CON0=0 ✓ 与实测一致。
  - `rk3568_ops.set_speed = rk_set_clk_mac_speed`：`clk_set_rate(clk_mac_speed, rgmii_clock(speed))` → 125M/25M/2.5M；`rk3568_ops` 没有 `clock_grf_reg`/`gmii_clk_sel_mask`，所以没有额外的时钟 GRF 写。
  - `rk_gmac_setup()` 里 `clock_in_out` 只被解析成 `bsp_priv->clock_input`；`rk_gmac_clk_init()` 里为真时只打印 `clock input from PHY`。方向本身不改寄存器（真正选源在 CRU 的 `assigned-clock-parents`）。
- `drivers/net/phy/motorcomm.c`：`yt8531_config_init()`（约 1877 行）按顺序做：`ytphy_rgmii_clk_delay_config()`（`rgmii-id` → 0xA001 bit8=0、0xA003 RX/GE_TX 都 1950ps→0xD、FE_TX 0xF）、`0xa012=0xd0`、`yt8531_rxclk_duty_init()`、`yt8531_set_ds()`、`0xa010=0xdbcf`、`0x57` bits11:8=7。实测 `0xA001=0x8020 / 0xA003=0x34FD / 0xA010=0xDBCF / 0xA012=0x00D0 / 0x57=0x274C` 全部吻合。
- `yt8531_link_change_notify()`：没有 `motorcomm,tx-clk-adj-enabled` 属性直接 return（不会反转 TX 时钟）。

**六、判断与下一步（下一步只需刷旧 5.10 固件做二分，AI 走 SSH 自己做）**

1. **决定性对照：旧 5.10 固件上强制 1G**（SSH 进 192.168.3.8，`devmem 0xFE2A0204 32 0x0300; devmem 0xFE2A0200 32 0x290005` 再 BMCR restart；或在旧内核里把 reg9 写 0x300）
   - 旧内核 1G 也收不到/发不出 → 问题在**硬件/线缆/对端千兆口**（换网线、直连千兆交换机或 PC 千兆网口）；
   - 旧内核 1G 正常 → 问题在 **7.3.8 的驱动/DTS 配置**，再做第 2、3 条。
   - 顺带在旧固件上读同一批寄存器做 1G 基线：`0xFE2A0000`、`0xFDC60380/384`、PHY `0xA001/0xA003`、`0xFE2A00A0`、`0xFE2A0780`。
2. **DTS 改成上游 EVB1 风格做对照**（目前与旧内核/上游差最大的一处）：`clock_in_out = "output"` + `assigned-clock-parents = <&cru SCLK_GMAC0_RGMII_SPEED>`（单 parent，删 `&gmac0_clkin`）+ pinctrl 去掉 `&gmac0_clkinout` + 根节点删 `gmacx_clkin`、PHY 子节点删 `motorcomm,clk-out-frequency-hz`。
   - 注意本板原理图标注 `MAC <------ PHY`（PHY CLKOUT125 → MAC CLKINOUT），改 output 是否改变 1G 下的时钟关系需实板验证；旧内核也是 `input` 却在 100M 下正常，所以这一条只在「旧内核 1G 能通」时才有意义。
3. 若 2 无效：在 7.3.8 `motorcomm.c` 的 `yt8531_config_init()` 里试 `0xA001` bit8（RXC_DLY_EN）置 1（在线已证明写有效但配当前延时无效；也可以试 RGMII_ID 下把 `rxc_dly_en=1` + `0xA003` RX=0x00 之类的组合，等价于 1.9ns+0），或按上游绑定用 DT `rx-internal-delay-ps`/`tx-internal-delay-ps` 控制。
4. 观察到的 1G 特征「MMC TX 在涨、对端完全收不到、RX 无任何错误计数、PHY reg10=0x0C00（铜口 1G 已 link）」→ 铜口没问题，**MAC ↔ PHY 的 RGMII 在 125M 下没对上**。矛盾点在于：RX/TX 延时都 sweep 过了，所以不是单纯的采样窗口问题——要么 125M 时钟到 MAC 或到 PHY 的路径有问题（PHY 的 CLKOUT125 实频/占空、GRF/CRU 里 `clkinout` 选通），要么是 RGMII 数据宽度模式（DDR 只在 1G 使用）。**如果旧固件 1G 也不通，硬件/布线/对端要重查；如果是 7.3.8 特有，重点查 125M 时钟来源选通与 `rk_gmac_setup`/CRU 配置**。

**七、状态提醒**

- 本轮用 devmem 写过 PHY reg9=0x0300，该值**跨软重启保留**（PHY 未硬复位）；driver unbind/rebind 前写回 0 也无效（驱动重新探测会再广播 1000）→ 板子现在开起来就是 1G（坏状态）。**断电冷启动**或刷回旧固件后 PHY 硬件复位，回到 `reg9=0` → 100M 可用态。
- 本轮实验期间还做过 GRF 写与 `0xA003` sweep，收尾时已把 GRF CON0 清 0、`0xA003` 恢复 `0x34FD`、reg9 保留 0x300。

---

### 8.19 第十一轮：根因确认——物理链路只支持 100M；7.3.8 驱动 `genphy_read_status` 误报 1000M（2026-12-31 22:1x）

**背景**：§8.18 的遗留问题是“旧内核强制 1G 到底通不通”。用户刷回旧 5.10.226 后，AI 通过 SSH（`ztl@192.168.3.8`）与 COM4 串口（1500000-8N1）实测。旧固件当前 `eth1` 100Mbps/Full、ping 通；板端可用工具：`busybox devmem`（`sudo -n` 免密）、`mii-tool`、`perl`、`python3`，没有 `ethtool`、`devmem`。

**一、旧固件 5.10 上强制千兆的三次尝试**

| 做法 | 结果 |
|---|---|
| 带链路 up 直接写 `reg9=0x0300` + `BMCR=0x1340` 重启协商 | 链路先 Down，约 15s 后以 **100Mbps/Full** 回来，`reg9` 读回 0（驱动在链路变化时按自己的广告重写） |
| 循环顶写 `reg9=0x0300` 每 0.1s + 重启协商 | 链路停在 Down；`reg1=0x7949`（aneg 未完成）、`reg10=0x0C00`（对端已广播 1000FULL/1000HALF） |
| 串口 `ifconfig eth1 down`（停驱动 PHY 轮询/PDOWN）后写 `reg9=0x0300` + `BMCR=0x1340` 重启协商 | 等待后 PHY 层重新 link：`reg1=0x796D`（link up + aneg 完成）、`reg0=0x1140`、**`reg11=0x7C20`**、`reg14=0x082C`、`reg9` 又回 0 |

**二、关键判读：`reg11=0x7C20` 说明 PHY 降级到了 100M**

YT8531 扩展状态寄存器 0x11（`YTPHY_SPECIFIC_STATUS_REG`，见 `drivers/net/phy/motorcomm.c`）：
- bit14:15 速度：0x1<<14=100M，0x2<<14=1000M；bit13 全双工；bit11 分辨率完成；bit10 link；**bit5 `YTPHY_SSR_DOWNGRADE` = 发生过降速**。
- `0x7C20` = 速度 **100M**/全双工/link up/**downgrade=1**；同时 `reg14=0x082C`（bit5 `YTPHY_SADCR_SPEED_DOWNGRADE_EN=1`，自动降级默认开启）。
- 对端 `reg10=0x0C00`（`LPA_1000FULL|LPA_1000HALF`）= **路由器确实广播了 1000M**，但 1000BASE-T 起不来，YT8531 自动降级到 100M。→ **板子、网线/接插件、路由器口这条物理链路只能跑 100M**（最可能：网线只通 2 对、水晶头/墙插/转接件缺线对，或路由器该口/线缆有坏对）。

**三、这也解释了 7.3.8 的“Link is Up - 1Gbps/Full 但双向全零”**

- 7.3.8 `motorcomm.c` 的 YT8531 表项**没有 `.read_status`**（只有 `.config_init`/`.probe`/`.link_change_notify`/LED/WOL）→ 用 `genphy_read_status`，它按 `MII_STAT1000 (reg10)` 里对端的 1000 广告位判速，**不看 PHY 实际降级状态 reg11**；
- 于是 7.3.8 认为 1G：`dmesg` 打 `Link is Up - 1Gbps/Full`、`MAC_CONFIG=0x08072203`（PS/FES=1000M）、时钟 125M；**而 PHY 实际跑 100M** → MAC↔PHY 速率/RGMII 时钟完全错配 → 之前测到的 RX 0、TX 不上线、任何延时 sweep 都无效，全部成立。
- 反过来，7.3.8 刚烧完默认 `reg9=0`（没广播 1000M）时，PHY 直接 100M 协商、`genphy` 读到 100M → MAC 配 100M → **一切正常**（§8.18 的 100M 通）。
- 旧 5.10 驱动同样没有 `.read_status`，但它从不主动广告 1000M（`reg9=0`），一直 100M，所以没问题。

**四、结论与下一步**

1. **要跑千兆先换线/换口**：换一根确认 4 对全通的 Cat5e/Cat6 短网线，直接插路由器另一个千兆口（或 PC 千兆网卡直连）；换后看 `cat /sys/class/net/eth1/speed`=1000、`reg11` bit5=0、bit15:14=10b。
2. **驱动要修（7.3.8 `motorcomm.c`，待授权改 C）**：给 YT8531（YT8531S 已有 `yt8521_read_status`）补 `.read_status`，读 `0x11` 的 `YTPHY_SSR_SPEED_MASK`/`YTPHY_SSR_DUPLEX`/`YTPHY_SSR_LINK` 并调 `genphy_read_status` 或仿 `yt8521_adjust_status()` 写 `phydev->speed/duplex`，避免把降级后的 100M 当 1G；这样即使线只有 100M，7.3.8 也能正确工作。可在 `yt8531_config_init()` 或 `.read_status` 里顺带 `phydev_warn` 打印 `DOWNGRADE` 提示。
3. 换千兆线后若仍降级：检查网线/水晶头/路由器口；板端可读 `reg11`、`reg14`、`reg10` 复测（旧固件/7.3.8 均可，串口 `busybox devmem 0xFE2A0200 32 0x11000D; busybox devmem 0xFE2A0204 32`）。
4. 之前 §8.18 中「上游 EVB1 `clock_in_out="output"` 改造」「`0xA001` bit8 延时组合」「DTS 改动」均**不再是当前必需**；等换线后 1G 真能 link 且仍有问题再评估。

**五、当前状态**

- 板子已恢复旧 5.10 固件、`eth1` 100Mbps/Full、ping 3/3 通、SSH 可用（登录用 `SSH_ASKPASS` 脚本 `home/user/cache/askpass.sh`，密码 123456）；`ifconfig eth1 down` 只能用串口操作（SSH 走 eth1，会自断）；COM4 串口 1500000 可用（MobaXterm 已让出）。
- 本轮数据文件：`home/user/cache/oldfw_*.txt`、`oldfw_t1~t11`、`board/g1.sh`。

---

### 8.20 第十二轮：改驱动——给 YT8531 补 `.read_status`（读 PHY 实际降级速度）（2026-12-31 22:20）

**一、为什么改**

§8.19 已确认根因链：物理线缆/口只支持 100M → YT8531 自协商时尝试 1000BASE-T 失败，自动降级到 100M（`reg11 bit5 DOWNGRADE=1`）→ 但 7.3.8 `drivers/net/phy/motorcomm.c` 的 YT8531 表项没有 `.read_status`，走通用 `genphy_read_status()`，它按对端 `reg10` 的 1000 广告位算出 `SPEED_1000` → MAC 按 1G 配（`MAC_CONFIG=0x08072203`、125M 时钟），PHY 实际 100M → 双向零流量。

**二、改了什么（只改 1 个文件、2 处，均在 `drivers/net/phy/motorcomm.c`）**

1. **新增 `yt8531_read_status()`**（插在 `yt8531_link_change_notify()` 之后，原 `yt8521_prepare_fiber_features()` 之前），约第 2040 行：

```c
static int yt8531_read_status(struct phy_device *phydev)
{
	int old_link = phydev->link;
	int status;
	int ret;

	ret = genphy_read_status(phydev);
	if (ret < 0)
		return ret;

	ret = phy_read(phydev, YTPHY_SPECIFIC_STATUS_REG);
	if (ret < 0)
		return ret;

	status = ret;

	if (!(status & YTPHY_SSR_LINK)) {
		if (old_link)
			phydev_info(phydev, "link down\n");
		phydev->link = 0;
		return 0;
	}

	if (!old_link) {
		phydev_info(phydev, "link up, ssr 0x%04x%s\n", status,
			    (status & YTPHY_SSR_DOWNGRADE) ?
			    " (auto-downgraded)" : "");
	}
	phydev->link = 1;

	switch (status & YTPHY_SSR_SPEED_MASK) {
	case YTPHY_SSR_SPEED_10M:
		phydev->speed = SPEED_10;
		break;
	case YTPHY_SSR_SPEED_100M:
		phydev->speed = SPEED_100;
		break;
	case YTPHY_SSR_SPEED_1000M:
		phydev->speed = SPEED_1000;
		break;
	default:
		phydev->speed = SPEED_UNKNOWN;
		break;
	}

	phydev->duplex = (status & YTPHY_SSR_DUPLEX) ?
			 DUPLEX_FULL : DUPLEX_HALF;

	return 0;
}
```

2. **YT8531 的 `phy_driver` 表项加一行**（`PHY_ID_MATCH_EXACT(PHY_ID_YT8531)`，约第 3255 行）：

```c
		.probe		= yt8531_probe,
		.config_init	= yt8531_config_init,
		.read_status	= yt8531_read_status,
		.suspend	= genphy_suspend,
```

**三、设计说明**

- 先调用 `genphy_read_status()`：保留它对 `lp_advertising`、pause/asym_pause、BMSR link 检测等的原有处理；若 link 已 up 它可能早退（未更新速度），随后由本函数统一覆盖 `link/speed/duplex`。
- 再 `phy_read(YTPHY_SPECIFIC_STATUS_REG /* 0x11 */)`，按已有宏（`YTPHY_SSR_SPEED_MASK`、`YTPHY_SSR_LINK`、`YTPHY_SSR_DUPLEX`、`YTPHY_SSR_DOWNGRADE`，可在 `motorcomm.c` 第 50~66 行）解码：`0x7C20` → speed=100M、full、link、bit5=1（降级）。
- 只在 link 状态变化时打印一行 `phydev_info`：正常（100M 全双工）是 `link up, ssr 0x6c00` 之类；降级时是 `link up, ssr 0x7c20 (auto-downgraded)`，后续 `phylib` 会按 `phydev->speed=100` 打 `Link is Up - 100Mbps/Full`，stmmac 的 `stmmac_mac_link_up` 按 100M 配 `MAC_CONFIG`（PS/FES=01）和 25M 时钟。
- 与同文件 `yt8521_adjust_status()`（YT8522/YT8521 走 `yt8521_read_status`）、`yt8821_adjust_status()` 解码同一寄存器、同一套位域，风格一致；只是本函数额外保留 `genphy_read_status()` 的广告/pause 解析。
- 影响范围：只挂到 `PHY_ID_YT8531 (0x4f51e91b)` 表项，YT8531S（0x4f51e91a）已有 `.read_status = yt8521_read_status`，未动。
- 未动任何延时/时钟/DTS/MAC 驱动代码；上一轮写的 4 项 `yt8531_config_init()` 初始化（§8.3）保持原样。

**四、回滚**

删除 `.read_status = yt8531_read_status,` 一行（或连同新函数一起删）即退回 `genphy_read_status()`；注意不要整体 `git checkout motorcomm.c`，因为文件里还有 12-30 的 4 项 `yt8531_config_init()` 补丁（§8.3）。

**五、编译与验证（待你重编译烧录；AI 这边无法跑 wsl/交叉编译器）**

1. 重编 7.3.8 内核并烧录（改动 `CONFIG_MOTORCOMM_PHY` 所在的内置驱动，无新配置项）。
2. 用**当前只支持 100M 的线/口**：正常预期 dmesg 出现 `yt8531 ... link up, ssr 0x7c20 (auto-downgraded)`（若驱动确实广告了 1000M 并触发降级）然后 `Link is Up - 100Mbps/Full`；`cat /sys/class/net/eth1/speed` 应为 `100`，`ping 192.168.3.1` 正常。若启动后根本不降级（PHY 只广告 100M）也应是 100M 正常，同样说明没被误报成 1G。
3. 换 4 对全通 Cat5e/Cat6 线/千兆口：预期 `link up, ssr 0xac00` 之类（无 downgraded 字样）、`Link is Up - 1Gbps/Full`、`speed=1000`，再跑 ping/iperf 验证千兆吞吐。
4. 若想复现旧 bug 对照：旧内核（未打此补丁）在 `devmem` 把 `reg9=0x0300` 后重启协商即可看到 `1Gbps/Full` 但 ping 不通；新内核打补丁后同样操作应显示 `100Mbps/Full` 且 ping 通。

**六、状态**

- 源码改动已写入 `I:/home/user/ztl/kernel-7.3.8/drivers/net/phy/motorcomm.c`，**已由用户编译烧录并在板上验证通过**（见下）。

**七、实测验证结果（2026-12-31 22:31，7.3.8 新内核，用户串口日志）**

- 启动日志（eth1 = `stmmac-0:01`，eth0 = `stmmac-1:01`，两条 PHY 均命中补丁）：
  ```
  [   22.658860] YT8531 Gigabit Ethernet stmmac-0:01: link up, ssr 0x7c20 (auto-downgraded)
  [   22.674936] rk_gmac-dwmac fe2a0000.ethernet eth1: Link is Up - 100Mbps/Full - flow control off
  [   39.066861] YT8531 Gigabit Ethernet stmmac-0:01: link down
  [   39.066921] rk_gmac-dwmac fe2a0000.ethernet eth1: Link is Down
  [   57.090882] YT8531 Gigabit Ethernet stmmac-1:01: link up, ssr 0x7c20 (auto-downgraded)
  [   57.090912] YT8531 Gigabit Ethernet stmmac-1:01: Downshift occurred from negotiated speed 1Gbps to actual speed 100Mbps, check cabling!
  [   57.106950] rk_gmac-dwmac fe010000.ethernet eth0: Link is Up - 100Mbps/Full - flow control off
  ```
- 关键点：
  1. `link up, ssr 0x7c20 (auto-downgraded)` → `Link is Up - 100Mbps/Full`：补丁按 reg 0x11 真实速度上报，**不再误报 1Gbps**（改前同一根线会打 `1Gbps/Full` 然后双向零流量）。
  2. `Downshift occurred from negotiated speed 1Gbps to actual speed 100Mbps, check cabling!` 来自上游 `drivers/net/phy/phy-core.c` 的 `phy_check_downshift()`——它**只在 PHY 驱动实现 `.read_status` 并把 `phydev->speed` 设为真实速度时才生效**（注释明写 "Prerequisite for detecting downshift is that PHY driver implements the read_status callback and sets phydev->speed to the actual link speed"）。这条告警出现本身就证明补丁接入正确、链路确实发生了 1000M→100M 降级（`reg11 bit5 DOWNGRADE=1` 语义一致）。
  3. 业务面正常：`eth1` 配 `192.168.3.8` 后 `RX 11 / TX 11`，link down 后统计到 `RX 24 / TX 29`；`eth0` 拿到 `192.168.3.6`、`RX 7 / TX 6`、`dropped 0` → 100M 下降级链路收发均正常，MAC 已按 100M/25M 配（不再是 1G/125M）。
  4. 降级说明：两路（`stmmac-0:01`、`stmmac-1:01`）都降级到 100M → 当前网线/路由器口都只支持 100M（2 对线），**千兆能力还没在物理层验证过**；换 4 对全通 Cat5e/Cat6 线 + 千兆口后应看到 `ssr` 不带 `(auto-downgraded)`、无 `Downshift occurred`、`Link is Up - 1Gbps/Full`。
  5. 备注：`eth1` 首次 link up 时没打 `Downshift occurred` 那一行（`link up` 瞬间 `lp_advertising` 可能还没被 `genphy_read_status()` 填上，下一轮轮询才齐），不影响功能；`eth0` 上来时两行都有。

---

## 9. 下一步（第 8 步：编译烧录与实测）

1. 编译烧录已完成（§8.6~§8.8）：PHY 复位、CLKOUT125 两处 DTS 修复后，两路均能 1Gbps/Full link up。
2. 22:15 改 `&gmac0/&gmac1` 为 `phy-mode = "rgmii-id"` 并重编烧录后确认生效（`init for RGMII_ID`、CON0=0、CON1=0x13、MAC_CONFIG=0x08072203 正常），但 eth1 仍 RX=0、PC ARP 无应答（§8.14）。
3. 22:40 读 MMC/MTL/DMA 寄存器（§8.15）：MMC 的 RX 好帧/广播/CRC/对齐/错误/FIFO 溢出**全为 0**，TX 计数正常 → 帧根本没进 MAC（不是 DMA 丢包），且 `GMAC_RXQ_CTRL0=0` 与预期 0x2 不符。22:54 进一步：PC 的 ARP 表无板子条目、直写 `0xFE2A00A0` 不生效（§8.16）。下一步按 §8.16：先做 **MAC 内部回环**（`devmem 0xFE2A0000 32 0x08073203` 后看 `0xFE2A0780` 是否增长，并回读确认 devmem 写有效），同时读 `clk_summary | grep -i gmac` 与 `pinmux-pins`；按结果分路（回环通→只查 PHY/RGMII；回环不通→查 MAC RX/队列；写不进→devmem 被拦，改代码/DTS 测试）。
   - 23:04 第九轮结果（§8.17）：`clk_summary` 两路 `gmacX_clkin→clk_gmacX→rgmii_speed→rx_tx` 全 125M 且使能、`pinmux-pins` 两路引脚全归各自 ethernet 控制器；`MAC_CONFIG` 写 `0x08073203` 回读一致（devmem 写有效、LM=1），但 `ping -I eth1` 100% loss、`0xFE2A0780/784` 仍 0、`ifconfig eth1` RX 0/TX 56 → 时钟/引脚/PHY 排除，问题在 **MAC 内部 RX**；唯一异常 `GMAC_RXQ_CTRL0=0`（DWC_ether_qos RXQ0EN=00 禁用，主线应写 0x2）。下一步按 §8.17：RE=0 时写 `0xFE2A00A0=0x2` 并回读、读 `0xFE2A011C/120/124/114` 与 GMAC1 的 `0xFE0100A0`、再用 5.10 内核读同地址取基线；确认后改 C（`stmmac_hw_setup` 在 `stmmac_mac_set(true)` 后再使能一次 RX 队列并打印 `RXQ_CTRL0` 回读）。
4. 验证通过后可选：固定 MAC 地址（`local-mac-address` 或 vendor storage）、接 PHY 中断 GPIO2_D2/D0（当前轮询）、打开 `CONFIG_ROCKCHIP_IODOMAIN` 之外无需再动配置。
5. C 代码改动（`motorcomm.c`，§8.3）已登记；后续若再动 C 代码继续补到 §8.3。
6. 12-31 第十轮（§8.18，AI 经 COM4 自己抓数）：**100M 通、1G 双向全断**；PHY 延时段 ×16（含 `RXC_DLY_EN=1`）、MAC RX 延时段 128、旧固件延时组合、TX 反相、LM/PHY 回环全无效；`RXQ_CTRL0=0` 与 LM 回环判据被旧 5.10 基线推翻；IO 域（vccio6/vccio7）DTS 已齐。**下一步**：① 旧 5.10 固件上 devmem 写 PHY reg9=0x300 强制 1G，看通不通（通则 7.3.8 驱动/DTS，不通则硬件/线缆/对端）；② 若旧内核能通需改 DTS 为上游 EVB1 风格（`clock_in_out="output"` + 单 parent `SCLK_GMACx_RGMII_SPEED` + 去 `gmacx_clkinout` + 去 `gmacx_clkin`/`clk-out-frequency-hz`）对照；③ 若仍不行，试 `motorcomm.c` `yt8531_config_init()` 把 `0xA001` bit8 置 1 的延时组合。
7. 状态：旧固件 5.10 已刷回，`eth1` 100Mbps/Full、SSH 可用；PHY `reg9` 被本轮 down 态实验改回 0、`ifconfig eth1 up` 后已恢复 100M 正常。
8. 12-31 第十一轮（§8.19，根因确认）：旧固件上 `eth1 down` 后写 `reg9=0x0300` + BMCR 重启协商 → PHY 层 link up 后 `reg11=0x7C20`（**100M + bit5 DOWNGRADE=1**）、`reg14=0x082C`、对端 `reg10=0x0C00` → 物理链路只能 100M（网线/口/转接件只有 2 对）。7.3.8 YT8531 表项无 `.read_status` → `genphy_read_status` 按对端广告位误报 1G → MAC 按 1G 配而 PHY 实跑 100M → 之前的“1G Up 但双向零流量”全部解释。**下一步**：换 4 对全通的 Cat5e/Cat6 线/口复测；若要在 100M 线缆上也稳，给 `motorcomm.c` 的 YT8531 补 `.read_status` 读 0x11（授权后改 C）；DTS `clock_in_out`/延时组合暂不动。
9. 12-31 第十二轮（§8.20，驱动已改，待编译验证）：`drivers/net/phy/motorcomm.c` 新增 `yt8531_read_status()` 并挂到 YT8531 表项 `.read_status` —— `genphy_read_status()` 之后读 PHY specific status（0x11），用 `YTPHY_SSR_SPEED_MASK`/`YTPHY_SSR_DUPLEX`/`YTPHY_SSR_LINK`/`YTPHY_SSR_DOWNGRADE` 覆盖 `link/speed/duplex`，降级时打印 `link up, ssr 0x7c20 (auto-downgraded)`。**下一步**：用户重编 7.3.8 内核烧录 → 100M 线验证 `speed=100`、`Link is Up - 100Mbps/Full` 且 ping 通（不再误报 1G）；换千兆线验证 `speed=1000`、ping/iperf 通；回滚只需删 `.read_status = yt8531_read_status,` 一行（勿整体 checkout，文件里还有 §8.3 的 4 项补丁）。
10. 12-31 第十二轮验证（§8.20 七）：用户重编烧录 7.3.8 后实测——eth1（`stmmac-0:01`）与 eth0（`stmmac-1:01`）均 `link up, ssr 0x7c20 (auto-downgraded)` → `Link is Up - 100Mbps/Full`；eth0 还触发上游 `phy_check_downshift()` 告警 `Downshift occurred from negotiated speed 1Gbps to actual speed 100Mbps, check cabling!`；`eth1` 配 192.168.3.8 后 RX/TX 正常增长（11/11 → 24/29），`eth0` 192.168.3.6 RX 7/TX 6 → **补丁验证通过：不再误报 1G，100M 降级链路收发正常**。两路都降级 → 当前网线/路由器口都只支持 100M，待换 4 对全通 Cat5e/Cat6 线 + 千兆口验证 `speed=1000` 与 ping/iperf（预期 ssr 不带 `(auto-downgraded)`、无 `Downshift occurred`）。

# MIPI 协议层详解：D-PHY / DSI / CSI-2（结合 RK3568 与 800×1280 本屏）

> 日期：2026-12-26
> 关联文档：`doc/屏幕驱动移植/readme.md`（显示栈、路线开关、路线 A 落地清单）、`doc/屏幕驱动移植/ztl-ili9881c-init.inc`（实板初始化表转换结果）
> 本板基线：RK3568 + Linux 7.3.8 + 800×1280 ILI9881C 屏（4 lane / 67 MHz / RGB888）
> 范围说明：**DSI** 部分逐项对应本屏参数与 7.3.8 代码；**CSI-2** 部分把协议过一遍并与 DSI 对照，只落到 RK3568 的 CSI 控制器驱动。板上摄像头接口没有核对过原理图，所以不给具体模组/lane 参数。

---

## 0. 结论速览

1. **DSI 和 CSI-2 是两套独立的协议，但共用同一套底层 D-PHY 规范**：差分对、LP/HS 两种模式、LP-11 停止态、SoT/EoT 进入退出序列、8 位 HS 同步字 `00011101` 都一样；往上走的"包格式骨架"（DI + WC + ECC + 净荷 + CRC）也几乎一样，区别在 **DT 的含义、同步包、控制通道**。
2. **本屏是一条 4-lane DSI 链路**：`VOP2 → dw-mipi-dsi (dsi@fe060000) → dsi_dphy0 (fe850000) → J20 4 对差分 → ILI9881C 屏`。初始化命令（DCS）走 **LP 低速** 发，视频像素流走 **HS 高速** 发。
3. **本屏协议参数**：800×1280 @ 67 MHz，RGB888（24 bpp），4 lane；净荷 402 Mbps/lane，驱动按 10/8 取整到 502 Mbps，落到 PHY 549 Mbps 档；模式为 `VIDEO + VIDEO_BURST + LPM`（sync-event 同步 + 突发模式），帧率约 60.02 Hz。
4. **写 panel 驱动（路线 A/B/C）其实只碰 DSI 的命令通道 + DCS 命令**：`mipi_dsi_dcs_write_buffer*()` 这一层；PLL/HS 速率/D-PHY 时序由 FW/DW 主控 + `phy-rockchip-inno-dsidphy.c` 自动配好。但看懂 DSI 协议，才能定位"背光亮、屏不亮/花屏/时序不对"。
5. **CSI-2 视角**：sensor 是 TX、RK3568 是 RX；`csi_dphy (phy@fe870000)` 在物理层收包，`rkcif`（`rkcif-capture-mipi.c`）按 DT/VC 解析并映射成 V4L2 格式，ISP 是 `rkisp1`。**CSI 与 DSI 是两套独立控制器/PHY，互不依赖**。

---

## 1. 全景：MIPI 家族与分层

### 1.1 名字与分工

| 名词 | 全称 | 管什么 | 和本屏/本板的关系 |
|---|---|---|---|
| MIPI | Mobile Industry Processor Interface | 移动/嵌入式器件接口标准族的总称（联盟名） | 泛称 |
| D-PHY | MIPI D-PHY | **物理层**：1 对时钟 + 1~4 对数据差分线，LP/HS 两种电平模式 | 本屏 4 data lane + 1 clock lane；RK3568 有独立 DSI D-PHY 与 CSI D-PHY |
| C-PHY | MIPI C-PHY | 另一种物理层（3 相符号编码，每 lane 约 2.28 bit/符号） | 本板未用 |
| DSI | Display Serial Interface | 显示串行接口协议（Host→屏，双向） | 本文重点，本屏链路 |
| CSI-2 | Camera Serial Interface 2 | 摄像头串行接口协议（sensor→Host，单向） | 本文第 4 章，协议对照 |
| DCS | Display Command Set | 显示命令集（0x11/0x29/0x3A…），屏寄存器语义 | 本屏初始化 194 条命令绝大多数是 DCS/厂商页命令 |
| DBI | Display Bus Interface | 并口/类总线显示接口（不是 MIPI 差分） | 不涉及 |
| DPI | Display Pixel Interface | 并行 RGB 视频接口（VOP2 与 DSI 主控之间就是这类像素流） | VOP2→DSI Host 的像素/时序侧 |
| CCI | Camera Control Interface | 摄像头控制接口（I2C 兼容），配 sensor 寄存器 | 摄像头寄存器走这个，不走 CSI-2 数据通道 |
| DSC | Display Stream Compression | 显示流压缩（DSI 长包承载） | 本屏未用 |

### 1.2 分层对照（协议层视角）

```text
┌──────────────────────────────────────────────────────────────────────────┐
│ 应用 / 器件层                                                             │
│   DSI : DCS 命令（0x11 / 0x29 / 0x3A / 0xFF 页命令 …）  ← 屏 IC 寄存器语义 │
│   CSI : sensor 像素数据（RAW8/10/12、YUV422、RGB…）+ 内嵌元数据            │
├──────────────────────────────────────────────────────────────────────────┤
│ 协议层（包）                                                              │
│   DSI : DI/DT + 短包/长包 + 视频同步包（VSS/VSE/HSS/HSE）+ DCS 读写        │
│   CSI-2: DI/DT + 短包/长包 + 帧/行同步包（FS/FE/LS/LE）                    │
├──────────────────────────────────────────────────────────────────────────┤
│ 通道 / 链路管理层                                                         │
│   虚拟通道 VC(0~3) + 多 lane 轮转分发（lane0 起） + 包头 ECC + 长包 CRC-16  │
├──────────────────────────────────────────────────────────────────────────┤
│ 物理层 D-PHY（DSI 与 CSI-2 共用规范，SoC 内是两个独立硬件）                │
│   1 对 Clock lane + 1~4 对 Data lane；LP 单端 1.2V / HS 差分小摆幅         │
│   LP-11 停止态、SoT、HS 同步 00011101、EoT、Escape/LPDT/BTA/ULPS           │
└──────────────────────────────────────────────────────────────────────────┘
```

### 1.3 本板硬件落点（7.3.8 设备树与驱动，均已核实）

```text
显示方向（本屏，DSI）：
  VOP2 (rockchip_drm_vop2.c)
    └─ DPI/RGB 像素 + 行场时序 ─► dw-mipi-dsi (dsi@fe060000)
         └─ DSI 包/视频时序 ─► dsi_dphy0 (mipi-dphy@fe850000, inno-dsidphy)
              └─ 4 对差分 + 1 对时钟 ─► J20 连接器 ─► panel (ILI9881C, 800×1280)

摄像头方向（CSI-2，协议对照用）：
  sensor ── MIPI CSI-2 ──► csi_dphy (phy@fe870000, inno-csidphy)
             └─► rkcif MIPI 捕获（rkcif-capture-mipi.c）─► /dev/video* ─► rkisp1
```

| 模块 | 7.3.8 节点 / 驱动 | 作用 |
|---|---|---|
| DSI0 Host | `dsi0: dsi@fe060000`，`compatible = "rockchip,rk3568-mipi-dsi", "snps,dw-mipi-dsi"`（`rk356x-base.dtsi:793`） | 显示 Host，输出 DSI 包与视频流 |
| DSI0 D-PHY | `dsi_dphy0: mipi-dphy@fe850000`，`rockchip,rk3568-dsi-dphy`（`rk356x-base.dtsi:1850`） | 4 lane D-PHY 模拟前端 + PLL |
| DSI1 / D-PHY1 | `dsi1: dsi@fe070000`、`dsi_dphy1: mipi-dphy@fe860000` | 第二路 DSI，本屏未用 |
| CSI D-PHY | `csi_dphy: phy@fe870000`，`rockchip,rk3568-csi-dphy`（`rk356x-base.dtsi:1838`） | 摄像头 D-PHY，与显示无关 |
| CSI 捕获 | `drivers/media/platform/rockchip/rkcif/rkcif-capture-mipi.c` | 解析 CSI-2 包、按 DT/VC 映射 V4L2 格式 |
| CSI ISP | `drivers/media/platform/rockchip/rkisp1/` | ISP 管线 |
| 相关驱动 | `drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c`、`drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c`、`drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c`、`drivers/phy/rockchip/phy-rockchip-inno-csidphy.c` | 协议/主控/PHY |

> 注：当前 7.3.8 的 `rk356x-base.dtsi` 里只找到 `csi_dphy` 节点，未见 rk3568 的 `rkcif` / `rkisp1` 的 DT 节点；CSI 摄像头链路不在本屏任务里，本文只做协议对照。

---

## 2. 公共底层：D-PHY（DSI 与 CSI-2 共用）

### 2.1 通道组成与电气

- 一条 D-PHY 链路 = **1 对 Clock lane（HS 时钟，DDR）+ 1~4 对 Data lane**；本屏是 **4 data lane**（D0~D3，另加 CLK），对应原理图 J20 上的 4 对差分 + 1 对时钟（引脚见 `readme.md` §7.1）。
- 每对 lane 是差分线，差分阻抗 **100 Ω ± 10%**（本板原理图要求）。
- **LP 模式**：单端信号，高电平约 1.2 V，4 种组合状态 `LP-11 / LP-10 / LP-01 / LP-00`；用来做控制、停止、SoT/EoT 边沿、Escape 命令。
- **HS 模式**：差分小摆幅（约 200 mV 量级），状态 `HS-0 / HS-1`；高速传数据。
- 方向：Clock lane 单向（Host→Device；CSI-2 是 sensor→Host）；Data lane 0 在 DSI 中是双向的（支持 BTA 读回），其余数据 lane 单向；CSI-2 的 data lane 全部单向（sensor→Host）。
- 多 lane 分发：字节流按 **lane 0 → lane 1 → … → lane N-1** 轮转发，每个字节 **LSB first** 发送。
- 时钟关系：HS 时钟 DDR（双沿采样），**clock lane 频率 = 每 lane 比特率 / 2**；每 lane 字节时钟 = 比特率 / 8。

### 2.2 LP 与 HS 对比

| 项 | LP（Low Power） | HS（High Speed） |
|---|---|---|
| 电平 | 单端 1.2 V，4 态 | 差分小摆幅，HS-0/HS-1 |
| 速率 | 约 ≤ 10 Mbps 量级 | RK3568 驱动 `dppa_map` 档位 89 ~ 1500 Mbps/lane（规范上限更高，以芯片手册为准） |
| 时钟 | 不靠 clock lane，靠协议时序 | Clock lane DDR，频率 = 比特率/2 |
| DSI 用途 | 初始化命令（经 LPDT）、BTA 读回、ULPS；`MIPI_DSI_MODE_LPM` 让命令走 LP | 视频像素流、长包命令（可选） |
| CSI-2 用途 | 仅做 HS 进出与低功耗空闲；**没有 LP 命令通道** | 帧/行同步短包 + 像素长包 |

### 2.3 Lane 状态与 HS 进入 / 退出

```text
LP-11  ──► LP-01 ──► LP-00 ──► HS-prepare ──► HS-zero ──► 同步 00011101 ──► 数据 ──► EoT ──► LP-11
(stop)              (SoT)     T_HS-PREPARE   T_HS-ZERO      (8 UI, LSB)              (T_HS-TRAIL)
```

- **LP-11** 是停止/空闲态；从 LP-11 → LP-01 → LP-00 构成 **SoT（Start of Transmission）**。
- 随后进入 HS：先在 LP-00 停留 `T_HS-PREPARE`，再以 HS-0 停留 `T_HS-ZERO`，然后线路上出现 8 bit 同步字 `00011101`，之后才是数据（payload，字节内 LSB first，多 lane 轮转发）。
- 数据末尾是 **EoT（End of Transmission）**，保持 `T_HS-TRAIL` 后回到 LP-11。
- **Clock lane** 在进入 HS 时也有类似 prepare/zero 过程，HS 发送结束可以回 LP-11（非连续时钟，`MIPI_DSI_CLOCK_NON_CONTINUOUS`）；**本屏 `dsi,flags` 未置非连续时钟，视频期间 clock lane 保持连续 HS 时钟**。
- **DSI 的 `MIPI_DSI_MODE_EOT_PACKET`（5.10）/ `NO_EOT_PACKET`（7.3.8）**：控制在 HS 包尾是否附带 `EoTp (0x08)` 短包。7.3.8 默认是发 EoTp，只有显式置 `MIPI_DSI_MODE_NO_EOT_PACKET` 才关闭。

### 2.4 Escape 模式 / LPDT / ULPS / BTA

| 机制 | 用途 | 说明 |
|---|---|---|
| Escape mode | 低速特殊功能入口 | 从 LP-11 → LP-10 → LP-00 进入，随后发 8-bit Escape 命令；用于 LPDT、ULPS 等 |
| LPDT | Low-Power Data Transmission | 在 LP 单端模式下传输数据/命令；DSI 的 **LP 命令**（DCS 初始化）就走这类机制，所以对 HS 时钟尚未稳定不敏感 |
| BTA | Bus Turnaround | Data lane 0 方向翻转，DSI 读回（DCS read / 读状态）用；需 `T_TA-SURE/GO/WAIT` 时序 |
| ULPS | Ultra-Low Power State | LP 链路进入超低功耗、由 LP-10 退出；低功耗待机用，本屏未启用 |

> CSI-2 没有 DSI 的 BTA 和 LP 命令通道：sensor 的寄存器用 **I2C/CCI** 配置，像素流/元数据全走 HS 包。

### 2.5 D-PHY 时序参数

| 符号 | 含义（谁定/谁配） |
|---|---|
| `T_LPX` | LP 退出时间（LP-01/LP-10 宽度） |
| `T_HS-PREPARE` | LP-00 → HS 的建立时间 |
| `T_HS-ZERO` | HS-0 保持时间 |
| `T_HS-SYNC` | 8 UI 同步字 `00011101` |
| `T_HS-TRAIL` | EoT 尾随 |
| `T_HS-EXIT` | HS 退出到 LP-11 |
| `T_CLK-PREPARE` / `T_CLK-ZERO` / `T_CLK-PRE` / `T_CLK-POST` / `T_CLK-TRAIL` | Clock lane 进/出 HS |
| `T_EOT` | EoT 脉冲宽度 |
| `T_WAKEUP` | ULPS 退出时间 |
| `T_TA-SURE` / `T_TA-GO` / `T_TA-WAIT` | BTA 总线翻转 |

配置落点：

- **DSI 侧 PHY**：`drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c` 按 lane 速率计算并写入 `lpx / hs_prepare / hs_zero / hs_trail / hs_exit / clk_pre / clk_post / wakeup / ta_go / ta_sure / ta_wait` 等（变量在 `:412` 附近，寄存器写入在 `:522-554` 附近）；入口函数 `inno_dsidphy_mipi_mode_enable()`（`:406`）、`inno_dsidphy_power_on()`（`:652`）、`inno_dsidphy_configure()`（`:726`）。
- **DW 主控侧**：`drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c:853` 的 `dw_mipi_dsi_dphy_timing_config()` 把 DW 核自己的 D-PHY 接口时序寄存器配好。
- **CSI 侧 PHY**：`drivers/phy/rockchip/phy-rockchip-inno-csidphy.c` 主要配 THS_SETTLE 等（如 `RK3568_CSIDPHY_CLK_WR_THS_SETTLE 0x160`，`:66`）。

### 2.6 本屏 DSI 速率计算（一步一步）

已知（5.10 实板 `ztl-YM568-linux.dts:110-113, 316-333`）：4 lane、RGB888、pixel clock 67 MHz、hfp=12 / hsa=24 / hbp=24、vfp=7 / vsa=2 / vbp=9。

| 量 | 公式 | 结果 |
|---|---|---|
| 像素时钟 | `clock-frequency` | 67,000,000 Hz（67 MHz） |
| 行总周期 | 800 + 12 + 24 + 24 | **860 pclk**（12.84 µs） |
| 帧总行数 | 1280 + 7 + 2 + 9 | **1298 行** |
| 帧时间 / 刷新率 | 860 × 1298 / 67e6 | **16.66 ms / 60.02 Hz** |
| 像素净荷带宽 | 67e6 × 24 bit | **1.608 Gbps** |
| 每 lane 净荷 | 1.608 G / 4 | **402 Mbps/lane** |
| 驱动目标速率 | `67 × (24/4) × 10/8 = 502.5 → 502` | **502 Mbps/lane** |
| PHY 档位 | `dppa_map` 中首个 `max_mbps ≥ 502` | **549 Mbps 档**（`{549, 0x07, CP_CURRENT_7_5UA, LPF_RESISTORS_10_5KOHM}`） |
| HS clock lane 频率 | 目标速率 / 2 | ≈ 251 MHz（净荷 402 对应 201 MHz） |
| 每 lane 字节时钟 | 目标速率 / 8 | ≈ 62.75 MHz |
| 一行像素字节数 | 800 × 3 B | 2400 B（4 lane 均分 → 每 lane 600 B） |
| 视频像素长包 DT | RGB888 → 0x3E | `MIPI_DSI_PACKED_PIXEL_STREAM_24` |

代码依据：`drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c:559` `dw_mipi_dsi_get_lane_mbps()`：

- `mpclk = DIV_ROUND_UP(mode->clock, MSEC_PER_SEC)`（`mode->clock` 单位 kHz，67000 → 67 MHz）；
- `tmp = mpclk * (bpp / lanes) * 10 / 8`（乘 10/8 是驱动留 25% 余量，注释 "take 1 / 0.8"）；
- `dppa_map` 见同文件 `:324` 起（89 → 1500 Mbps 共 30 多档，`max_mbps_to_parameter()` 查表）；
- 注意：**净荷 402 Mbps 是下限，实际 HS 链路按 502 Mbps 跑（落 549 档），两者都远低于 1500 上限。**

### 2.7 CSI-2 的速率公式（对照）

```text
每 lane 比特率 = 像素时钟 × 每像素位数 ÷ 数据 lane 数
例（仅公式示例，非本板摄像头）：1920×1080@30fps RAW10、1 lane，
  pclk ≈ 2200 × 1125 × 30 ≈ 74.25 MHz → lane 速率 ≈ 74.25M × 10 / 1 ≈ 742.5 Mbps
```

- 多 lane 时，像素数据字节同样按 lane 0→N-1 轮转；DT（sensor 侧）与 host 侧 `data-lanes` 必须一致。
- CSI-2 速率由 sensor 的 PLL/寄存器决定，host 侧 `csidphy` 按需要配 THS_SETTLE 等。

---

## 3. DSI 协议层（显示）

### 3.1 角色与 Linux 抽象

```text
DSI Host（处理器侧，RK3568）  ◄──── DSI 线（D-PHY）────►  DSI Device（外设，ILI9881C 屏）
```

- `struct mipi_dsi_host` + `mipi_dsi_host_ops.transfer`：Host 侧发/收一个 `mipi_dsi_msg`；RK3568 对应 `dw_mipi_dsi_host_transfer()`（`dw-mipi-dsi.c:505`）。
- `struct mipi_dsi_msg`：`type`（DT）、`channel`（VC）、`tx_buf/tx_len`、`rx_buf/rx_len`、`flags`（如 `MIPI_DSI_MSG_USE_LPM`）。
- `struct mipi_dsi_packet`：`header[4]`（DI+WC+ECC，内核只填前 3 字节，ECC 由硬件补）+ `payload`。
- 关键调用链（7.3.8）：

```text
panel 驱动（DCS/命令层）
  → mipi_dsi_dcs_write_buffer_multi()           drm_mipi_dsi.c:990
  → mipi_dsi_dcs_write_buffer()                 drm_mipi_dsi.c:923  按 payload 长度选 DT
     → mipi_dsi_device_transfer()               drm_mipi_dsi.c:456  MIPI_DSI_MODE_LPM → MSG_USE_LPM
        → mipi_dsi_create_packet()              drm_mipi_dsi.c:541  填 DI + WC/Data
           → host->ops->transfer() = dw_mipi_dsi_host_transfer()   dw-mipi-dsi.c:505
              → dw_mipi_dsi_write()             dw-mipi-dsi.c:435
                 → dw_mipi_dsi_gen_pkt_hdr_write()  dw-mipi-dsi.c:408  写 DSI_GEN_HDR
                    → DW 控制器硬件补 ECC/CRC 并串行化 → D-PHY（inno-dsidphy）→ 差分线
```

> PLL/HS 速率、D-PHY 时序不在这条"每命令"链路里，它们在桥/PHY 的 enable 阶段由 `dw-mipi-dsi-rockchip.c` + `phy-rockchip-inno-dsidphy.c` 一次性配好。

### 3.2 包格式：DI / WC / ECC / CRC

```text
短包 Short packet（固定 4 字节，无 CRC）：
  byte:    0        1        2        3
         ┌────────┬────────┬────────┬────────┐
         │   DI   │ Data 0 │ Data 1 │  ECC   │
         └────────┴────────┴────────┴────────┘
            VC|DT      净荷（0~2 字节）    包头 ECC

长包 Long packet（4 字节头 + N 字节净荷 + 2 字节 CRC）：
  byte:    0        1        2        3        4 ... 3+N     4+N     5+N
         ┌────────┬────────┬────────┬────────┬───────────┬───────┬───────┐
         │   DI   │  WC_L  │  WC_H  │  ECC   │  payload  │ CRC_L │ CRC_H │
         └────────┴────────┴────────┴────────┴───────────┴───────┴───────┘
            VC|DT    16-bit 字计数（小端）      N 字节       CRC-16（小端）
```

| 字段 | 宽度 | 说明 |
|---|---|---|
| DI | 1 B | `(VC << 6) \| (DT & 0x3F)`：高 2 位虚拟通道 0~3，低 6 位数据类型（`drm_mipi_dsi.c:556`） |
| Data0 / Data1 | 各 1 B | 短包的两个参数字节；DCS 短写里 Data0 = DCS 命令码、Data1 = 参数 |
| WC | 2 B | 长包净荷长度（字节），小端：`header[1]=len&0xff, header[2]=len>>8`（`drm_mipi_dsi.c:568-569`）；范围 0~65535 |
| ECC | 1 B | 对 `DI + WC`（短包为 `DI + Data0 + Data1`）做汉明 SECDED 校验，保护包头；DW 主控硬件生成；内核 `mipi_dsi_create_packet()` 里 ECC 位置只有 TODO 注释（`:558`），因为由 host 硬件补 |
| payload | WC B | 净荷；DCS 写命令时 `payload[0]` 是 DCS 命令码，后面是参数 |
| CRC | 2 B | 长包净荷的 CRC-16，多项式 `x^16 + x^12 + x^5 + 1`（0x1021），初值 0xFFFF，小端传输；只保护净荷、不保护包头 |

### 3.3 DSI 数据类型速查（`include/video/mipi_display.h:14-76`）

**视频 / 同步 / 控制 短包**

| DT | 名称 | 包型 | 说明 |
|---|---|---|---|
| 0x01 | V Sync Start (VSS) | 短 | 视频模式帧起始同步事件 |
| 0x11 | V Sync End (VSE) | 短 | 帧结束同步事件 |
| 0x21 | H Sync Start (HSS) | 短 | 行起始同步事件 |
| 0x31 | H Sync End (HSE) | 短 | 行结束同步事件 |
| 0x08 | End of Transmission packet (EoTp) | 短 | HS 包尾附加包；5.10 的 `MIPI_DSI_MODE_EOT_PACKET` |
| 0x02 / 0x12 | Color Mode Off / On | 短 | 色彩模式关/开（低功耗态切换） |
| 0x22 / 0x32 | Shutdown / Turn On Peripheral | 短 | 关/开外设 |
| 0x09 | Null packet | 短 | 空包填充 |
| 0x19 | Blanking packet | 短 | 消隐期填充 |

**视频像素流 长包**

| DT | 名称 | 像素格式 | 说明 |
|---|---|---|---|
| 0x0E | Packed Pixel Stream 16-bit | RGB565 | 16 bpp |
| 0x1E | Packed Pixel Stream 18-bit | RGB666 | 18 bpp |
| 0x2E | Pixel Stream 3-byte 18-bit | RGB666 | 3 字节打包 |
| **0x3E** | **Packed Pixel Stream 24-bit** | **RGB888** | **本屏 `MIPI_DSI_FMT_RGB888` 的视频像素长包** |
| 0x0A | Picture Parameter Set | — | DSC 参数集 |
| 0x0B | Compressed Pixel Stream | — | DSC 压缩流（本屏未用） |

**写命令**

| DT | 名称 | 包型 | 说明 |
|---|---|---|---|
| 0x03 / 0x13 / 0x23 | Generic short write 0 / 1 / 2 param | 短 | 原始写，不经 DCS 语义 |
| 0x29 | Generic long write | 长 | 原始长写 |
| **0x05** | **DCS short write, 0 param** | 短 | Data0 = DCS 命令码 |
| **0x15** | **DCS short write, 1 param** | 短 | Data0 = DCS 命令码，Data1 = 参数 |
| **0x39** | **DCS long write** | 长 | payload[0] = DCS 命令码，后续为参数 |

**读与回读响应（双向）**

| DT | 名称 | 方向 | 说明 |
|---|---|---|---|
| 0x04 / 0x14 / 0x24 | Generic read request 0 / 1 / 2 param | Host→屏 | 通用读请求 |
| 0x06 | DCS read | Host→屏 | DCS 读（参数 0~2 个） |
| 0x37 | Set Maximum Return Packet Size | Host→屏 | 设置最大回读包长 |
| 0x16 | Execute Queue | Host→屏 | 执行队列 |
| 0x02 | Acknowledge and Error Report | 屏→Host | 读回 ACK/错误 |
| 0x08 | EoT response | 屏→Host | 读结束 |
| 0x11 / 0x12 | Generic short read response 1 / 2 byte | 屏→Host | 通用短读回 |
| 0x1A | Generic long read response | 屏→Host | 通用长读回 |
| 0x21 / 0x22 | DCS short read response 1 / 2 byte | 屏→Host | DCS 短读回（如读 ID/状态） |
| 0x1C | DCS long read response | 屏→Host | DCS 长读回 |

### 3.4 工作模式：命令模式 vs 视频模式

| 项 | Command mode（命令模式） | Video mode（视频模式） |
|---|---|---|
| 主机是否持续发像素 | 否：写屏 GRAM 后由屏自己刷新 | 是：每帧每行持续发像素流；屏不需要 GRAM |
| 同步方式 | DCS 0x35 开 TE + TE 引脚/状态读防撕裂 | VSS/VSE/HSS/HSE 同步事件短包 |
| 典型 flag | 不置 `MIPI_DSI_MODE_VIDEO` | `MIPI_DSI_MODE_VIDEO` + 变体 |
| 本屏 | 不用 | **使用**（burst + sync-event） |

**视频模式的三种时序变体**（DSI 规范）：

1. **Non-burst with sync pulses**：置 `MIPI_DSI_MODE_VIDEO_SYNC_PULSE`，行/帧同步由脉冲宽度表达；
2. **Non-burst with sync events**：不置上面那位，用 VSS/VSE/HSS/HSE 短包做同步事件；
3. **Burst mode**：置 `MIPI_DSI_MODE_VIDEO_BURST`，一行像素在行起始处用 HS 突发发完，该行剩余时间进入 BLLP（可回 LP 低功耗）。

**本屏 `dsi,flags` 逐位解释**（5.10 `ztl-YM568-linux.dts:110-111`）：

| flag | bit | 含义 | 本屏 |
|---|---|---|---|
| `MIPI_DSI_MODE_VIDEO` | 0 | 视频模式 | 是 |
| `MIPI_DSI_MODE_VIDEO_BURST` | 1 | 突发模式 | 是 |
| `MIPI_DSI_MODE_VIDEO_SYNC_PULSE` | 2 | sync-pulse；不置则 sync-event | 否（走 sync-event） |
| `MIPI_DSI_MODE_VIDEO_HSE` | 4 | 在 vsync-pulse/v-porch 区发 HSE 包 | 否 |
| `MIPI_DSI_MODE_LPM` | 11 | 命令消息带 `MIPI_DSI_MSG_USE_LPM`，走 LP 低速 | 是（初始化 DCS 全走 LP） |
| 5.10 `MIPI_DSI_MODE_EOT_PACKET` / 7.3.8 `MIPI_DSI_MODE_NO_EOT_PACKET` | — / 9 | 控制包尾 EoTp(0x08) | 5.10 显式开；7.3.8 默认开，**不要**置 `NO_EOT_PACKET` |
| `MIPI_DSI_CLOCK_NON_CONTINUOUS` | 10 | 非连续时钟 | 否（视频期间 clock 连续） |

### 3.5 本屏一帧 / 一行在协议上的样子

```text
一帧（约 16.66 ms）：
  │ VSS(0x01) │ 行0 │ 行1 │ … │ 行1279 │ VSE(0x11) │ 下一帧…
  └─ 帧起始同步事件 ─┘                     └─ 帧结束 ─┘

一行（12.84 µs，sync-event + burst 示意图）：
  HSS(0x21) → [像素长包 DT=0x3E，净荷 800×3 = 2400 B] → HSE(0x31) → BLLP（低功耗/LP-11）
  │<----------------- 860 个 DPI 像素时钟 = 12.84 µs ---------------------->|
```

说明：

- 上图为**概念示意**，没有逐个画出 blanking packet（0x19）和 EoTp(0x08)；burst 模式下 hfp/hbp 等消隐时间主要表现为 BLLP，sync-event 模式下 VSS/VSE/HSS/HSE 标记边界，像素数据以 0x3E 长包发送。
- 像素净荷一行 2400 B，按 4 lane 轮转 → 每 lane 每行 600 B，另外还有包头 4 B（DI+WC+ECC）与尾部 CRC 2 B 的通道开销。
- 像素时钟、porch 由 DPI 侧（VOP2/DW DPI 配置）决定；DT 0x3E 由 `dsi->format = MIPI_DSI_FMT_RGB888` 决定。

### 3.6 DCS 命令层

DCS 是"命令语义"，DSI 是"运输工具"。同一条 `0x11`：作为 **DCS 命令码** = Exit Sleep Mode；作为 **DSI DT** = V Sync End。常用 DCS 命令（`include/video/mipi_display.h:79-120`）：

| 命令 | 名称 | 参数 | 本屏 / 参考驱动用途 |
|---|---|---|---|
| 0x01 | Soft Reset | 0 | 软复位（本屏用硬件 reset GPIO2_PC1，不靠它） |
| 0x10 | Enter Sleep Mode | 0 | 灭屏进睡眠（`unprepare`） |
| 0x11 | Exit Sleep Mode | 0 | 唤醒；之后需等 120 ms 再 Display On |
| 0x12 / 0x13 | Enter Partial / Normal Mode | 0 | 部分显示 / 正常模式 |
| 0x20 / 0x21 | Invert Off / On | 0 | 显示反色开/关 |
| 0x28 | Set Display Off | 0 | 关显示输出（`unprepare`） |
| 0x29 | Set Display On | 0 | 开显示输出 |
| 0x34 / 0x35 | Set Tear Off / On | 1 | TE 输出；0x35 参数 0x00 = V-blank only（`MIPI_DSI_DCS_TEAR_MODE_VBLANK`） |
| 0x36 | Set Address Mode (MADCTL) | 1 | 扫描方向/颜色顺序：MY/MX/MV/ML/BGR/MH；7.3.8 `desc.default_address_mode` |
| 0x3A | Set Pixel Format | 1 | 0x55=16bpp、0x66=18bpp、0x77=24bpp |
| 0x2A / 0x2B | Set Column / Page Address | 4+4 | 命令模式设刷屏窗口 |
| 0x2C | Write Memory Start | 0 | 命令模式写 GRAM |
| 0x51 | Write Brightness | 1(或2) | DCS 亮度控制（本板背光走 PWM5，不用） |
| 0x53 | Write CABC | 1 | 内容自适应背光 |
| 0x04 | Get Display ID | 0 | 读 ID；5.10 dts 注释了 `id = [98 81 0D]`、`id-reg = 0x04`（未启用） |
| 0x0A / 0x0B / 0x0C | Get Power Mode / Address Mode / Pixel Format | 0 | 回读状态（需要 BTA 读回路径） |

### 3.7 字节多义性：同一个字节在 DI 和 DCS 里含义不同

| 字节 | 作为 DI 的低 6 位（DT 字段） | 作为 payload[0]（DCS 命令码） |
|---|---|---|
| 0x05 | DSI DCS Short Write（0 参数） | 非常用 DCS 命令 |
| 0x11 | DSI V Sync End (VSE) | **DCS Exit Sleep Mode** |
| 0x15 | DSI DCS Short Write（1 参数） | 非常用 DCS 命令 |
| 0x29 | DSI Generic Long Write | **DCS Set Display On** |
| 0x39 | DSI DCS Long Write | DCS Enter Idle Mode |
| 0x10 | （DSI DT 表未定义） | **DCS Enter Sleep Mode** |
| 0x35 | （DSI DT 表未定义） | **DCS Set Tear On** |
| 0x3A | （DSI DT 表未定义） | **DCS Set Pixel Format** |

记住一句话：**先看它在包的哪个位置**——`DI` 字段低 6 位是 DSI 数据类型；`payload[0]` 才是 DCS 命令码。所以 5.10 序列里的 `05 05 02 11 00`，那个 `0x11` 在 payload 里，是 DCS Sleep Out，不是 VSE。

### 3.8 ILI9881C 的“页（Page）”机制与实板初始化序列

一句话：**MIPI DSI 标准和 DCS 命令集里都没有“页”这个概念**。页是 ILITEK 在 DCS 之上做的私有寄存器分页：DSI 协议层照旧只发 DCS 长写，驱动侧要多做的是“写私有寄存器前确认当前页，发 0x11/0x29/0x35 等标准命令前回到 page 0”。

#### 3.8.1 页是什么、为什么需要

- ILI9881C 内部可配寄存器远多于 256 个，而 DCS 的命令/寄存器地址只有 8 位（1 B），一页装不下。
- 于是把寄存器空间分成 4 个页：**page 0 / 1 / 3 / 4**，每页 256 个 8 位寄存器（0x00~0xFF）。屏在任意时刻只认“当前页”内的地址；页选择一直保持到下一次切页或复位（复位后回到 page 0）。
- 本屏各页的分工（结合主线驱动同族表的注释）：

| 页 | 用途 | 依据 |
|---|---|---|
| **page 0** | 标准 DCS 命令页：`0x11 Sleep Out`、`0x29 Display On`、`0x35 TE On`、`0x3A Pixel Format`、`0x36 Address Mode`、`0x28 Display Off`、`0x10 Enter Sleep` 等只在该页有效 | `include/video/mipi_display.h` 的 DCS 命令；实板序列 page 0 块只有 0x11/0x29/0x35 |
| **page 1** | 伽马、反转、扫描控制类私有寄存器 | 主线表注释：BGR/SS、zigzag 反转（0x31）、ILI4003D sel（0x40）、VP/VN 伽马（0xA0~0xD3）等 |
| **page 3** | GIP/GOA 扫描时序类私有寄存器（本屏最大的一块，127 条，覆盖 0x01~0x8A） | 实板序列 + 主线同族表 page 3 的 0x01~0x8A 段 |
| **page 4** | 电源/偏置类私有寄存器 | 主线表注释：VCORE 1.5V（0x6C）、VGH/VGL clamp（0x6E/0x6F/0x8D）、power mode 2A、ESD、省电（0x3A）等 |

> 各寄存器位的精确含义以 ILI9881C datasheet 为准；这里按主线驱动同族表的注释与实际序列给出用途归类。

- 切页统一用 ILITEK 私有命令：**向 DCS 命令 `0xFF` 写 3 个参数 `0x98 0x81 <page>`**；`pp=0` 回标准页，`pp=1/3/4` 进厂商页。

#### 3.8.2 页命令在线上长什么样（协议层不变）

- 它本身就是一条普通 **DCS 长写**：DI=`0x39`（DCS Long Write），WC=4，payload=`FF 98 81 pp`。
  - `0x39` 是 DSI 包头里的数据类型（DCS Long Write）；
  - payload[0] `0xFF` 是 DCS 命令码（私有页选择）；
  - `98 81` 是 ILITEK 的魔数/解锁键；
  - `pp` 是目标页号。
- 5.10 DT 行 `39 05 04 FF 98 81 03` 拆开：标签 0x39、延时 5 ms、payload 长度 4、payload `FF 98 81 03`（切 page 3）。它和寄存器写 `05 05 02 reg val`（短包 DT=0x15，Data0=reg，Data1=val）在协议层的差别只有长度和 DI，头/ECC/CRC 规则完全一样。
- 7.3.8 驱动的页切换实现（`drivers/gpu/drm/panel/panel-ilitek-ili9881c.c:2217-2222`）：

```c
static void ili9881c_switch_page(struct mipi_dsi_multi_context *mctx, u8 page)
{
	u8 buf[4] = { 0xff, 0x98, 0x81, page };

	mipi_dsi_dcs_write_buffer_multi(mctx, buf, sizeof(buf));
}
```

- **页命令穿透当前页**：无论当前在 page 3 还是 page 1，只要发 `FF 98 81 pp` 就能直接切到任意页。所以实板序列的切页顺序是 page 3 → 4 → 1 → 0 连续切，中间不需要先回 page 0。
- 逻辑分析仪看 LP 包时很好认：每个“4 字节长写 `FF 98 81 pp`”就是一次切页；其后紧跟的一串 2 字节短包都是该页内的寄存器写，直到下一个 `FF 98 81` 出现。

#### 3.8.3 实板序列的分页统计（5.10 `ztl-YM568-linux.dts:114-309`）

| 页 | 5.10 切页行 | 转换表 `ztl-ili9881c-init.inc` | 寄存器写条数 | 典型内容 |
|---|---|---|---|---|
| **3** | `39 05 04 FF 98 81 03`（dts:115，延时 5 ms） | 第 14 行 `SWITCH_PAGE_INSTR(3)`，随后 15-141 行 | 127（0x01~0x8A） | GIP/扫描时序类私有参数 |
| **4** | `... 04`（dts:243，5 ms） | 第 142 行 `SWITCH_PAGE_INSTR(4)`，随后 143-154 行 | 12 | 电源/偏置类私有参数 |
| **1** | `... 01`（dts:256，5 ms） | 第 155 行 `SWITCH_PAGE_INSTR(1)`，随后 156-203 行 | 48 | 伽马/反转/扫描控制类 |
| **0** | `... 00`（dts:305，5 ms） | 第 204 行 `SWITCH_PAGE_INSTR(0)` | 3（已剔除：`11 00`、`29 00`、`35 00`） | 标准 DCS：Sleep Out / Display On / TE On |
| 合计 | 4 条切页 | **4 + 187 = 191 行** | 190 | 原始 194 条；延时 192×5 ms + 2×120 ms ≈ 1.2 s |

- 已经转换好的初始化表在 `doc/屏幕驱动移植/ztl-ili9881c-init.inc`：**4 条 `SWITCH_PAGE_INSTR(3/4/1/0)` + 187 条 `COMMAND_INSTR(reg,val)` = 191 行**；末尾 3 条（0x11/0x29/0x35）剔除，由驱动 `prepare()` 统一发（见 §3.9 差异）。

#### 3.8.4 驱动里的页状态管理与易错点

1. **标准命令前必须回到 page 0**：`0x11/0x29/0x35` 只有在 page 0 才是“Sleep Out / Display On / TE On”，在厂商页里意义不同。所以主线 `prepare()` 在 init 表循环之后**固定还会再发一次** `ili9881c_switch_page(&mctx, 0)`（`panel-ilitek-ili9881c.c:2271`），然后才发 `0x35 TE On → 0x11 Sleep Out → msleep(120) → 0x29 Display On`。自写路线 A 驱动时，发这三条前必须确保在 page 0；`unprepare()` 里的 `0x28/0x10` 同样假定当前在 page 0（`disable` 不会自己切页）。
2. **多切一次 page 0 无害**：`ztl-ili9881c-init.inc:204` 末尾已带一条 `SWITCH_PAGE_INSTR(0)`，而主线 `prepare()` 第 2271 行还会再发一次。只是多一个 4 字节 LP 包（µs 级），不影响功能，保留或删掉都可以。
3. **切页延时**：5.10 在 4 条切页后各 `msleep(5)`（每条寄存器写后也有 5 ms），7.3.8 init 表循环没有逐条延时。页切换是异步寄存器写；如果上电后连续快速切页/写寄存器导致初始化偶发失败或花屏，优先在 `ili9881c_switch_page()` 末尾补 `msleep(5)`（或恢复 5.10 逐条 5 ms），再发 `0x11`。
4. **读状态/读 ID 也分页**：5.10 dts 注释里的 `id = [98 81 0D]`、`id-reg = 0x04` 是 page 0 的 `0x04 Get Display ID`；读其它页的寄存器同样要先切页。本板目前未启用读 ID。
5. **页状态在屏内，不在主机 DSI 控制器**：主机侧没有“同步页号”的寄存器；屏掉电/复位后页回到默认 page 0，所以每次 `prepare()` 从表头 page 3 开始完整重放都能工作。

### 3.9 5.10 DT 序列如何变成线上 DSI 包

5.10 BSP 解析（`kernel-zhengdianyuanzi/drivers/gpu/drm/panel/panel-simple.c:248-303`）：DT 每条形如

```text
<data_type> <delay_ms> <payload_len> <payload bytes...>
```

对 `MIPI_DSI_DCS_SHORT_WRITE` / `DCS_SHORT_WRITE_PARAM` / `DCS_LONG_WRITE` 这一族，5.10 **不看具体写的是 0x05 还是 0x15**，统一调 `mipi_dsi_dcs_write_buffer(dsi, payload, payload_length)`，然后按 `delay_ms` 睡延时。真正发到线上的 DT 由**长度**决定（`drivers/gpu/drm/drm_mipi_dsi.c:923`：len=1 → `0x05`，len=2 → `0x15`，len≥3 → `0x39`）。

| 5.10 DT 行 | 字段拆解 | 5.10 实际调用 | 线上真实 DSI 包 |
|---|---|---|---|
| `39 05 04 FF 98 81 03` | 标签 0x39、延时 5 ms、len 4、payload `FF 98 81 03` | `dcs_write_buffer(len=4)` | **长包 DT=0x39**，WC=4，payload `FF 98 81 03`（DCS 0xFF，参数 98 81 03 → 切 page 3） |
| `05 05 02 01 00` | 标签 0x05、延时 5 ms、len 2、payload `01 00` | `dcs_write_buffer(len=2)` | **短包 DT=0x15**，Data0=0x01，Data1=0x00（page 3 寄存器 0x01=0x00） |
| `05 05 02 03 53` | 同上，payload `03 53` | 同上 | 短包 DT=0x15，Data0=0x03，Data1=0x53 |
| `05 05 02 11 00` | payload `11 00` | 同上 | 短包 DT=0x15，Data0=0x11（DCS Exit Sleep），Data1=0x00 |
| `05 78 02 29 00` | 延时 120 ms、len 2、payload `29 00` | 同上 | 短包 DT=0x15，Data0=0x29（DCS Display On），Data1=0x00 |
| `05 78 02 35 00` | 延时 120 ms、len 2、payload `35 00` | 同上 | 短包 DT=0x15，Data0=0x35（DCS TE On），Data1=0x00 |

> 关键结论：**DT 行的第一列只是 5.10 BSP 的分支标签，不是原样写到线上的 DT。** 线上包长什么样，由 `payload_len` 决定。

7.3.8 的转换结果与之一一对应：

| 主线宏/调用（`panel-ilitek-ili9881c.c`） | 实际发送 | 线上包 |
|---|---|---|
| `ILI9881C_SWITCH_PAGE_INSTR(page)` → `ili9881c_switch_page()` → `{FF,98,81,page}`（4 B） | `mipi_dsi_dcs_write_buffer_multi(buf,4)` | 长包 DT=0x39，WC=4，payload `FF 98 81 pp` |
| `ILI9881C_COMMAND_INSTR(cmd,data)` → `ili9881c_send_cmd_data()` → `{cmd,data}`（2 B） | `mipi_dsi_dcs_write_buffer_multi(buf,2)` | 短包 DT=0x15，Data0=cmd，Data1=data |
| `mipi_dsi_dcs_set_tear_on_multi(mctx, VBLANK)` | `mipi_dsi_dcs_write(dsi, 0x35, &mode, 1)`，拼成 2 B `{0x35, 0x00}` | 短包 DT=0x15，Data0=0x35，Data1=0x00（与 5.10 的 `35 00` 线上包一致） |
| `mipi_dsi_dcs_exit_sleep_mode_multi()` | `{0x11}`（1 B） | 短包 DT=0x05，Data0=0x11 |
| `mipi_dsi_dcs_set_display_on_multi()` | `{0x29}`（1 B） | 短包 DT=0x05，Data0=0x29 |

**5.10 BSP 与 7.3.8 现成 `ili9881c` 骨架的三个行为差异**（写路线 A 自建驱动时值得注意）：

| 项 | 5.10 BSP（DT 序列） | 7.3.8 主线（`ili9881c` 骨架） |
|---|---|---|
| 逐条延时 | 每条后 `msleep(delay_ms)`：192×5 ms + 2×120 ms ≈ 1.2 s | init 表循环**没有逐条延时**；只有上电/复位 5+5+20+20 ms，以及 sleep out 后 `msleep(120)` |
| 末尾 3 条 | Sleep Out(`0x11,0x00`) → Display On(`0x29,0x00`) → TE On(`0x35,0x00`)；3 条都是 2 字节（DT=0x15，各多带一个 0x00 参数） | TE On(`{0x35,0x00}`, 0x15) → Sleep Out(`{0x11}`, 0x05) → 120 ms → Display On(`{0x29}`, 0x05)；顺序不同，Sleep Out / Display On 为 1 字节 |
| mode_flags | DTS 写 `VIDEO + BURST + LPM + EOT_PACKET` | 写 `VIDEO + VIDEO_BURST + LPM`（7.3.8 默认发 EoTp；`EOT_PACKET` 宏在该头文件不存在，只有 `NO_EOT_PACKET`） |

> 如果实板点亮后不稳定，优先怀疑上面第 1 条（逐条 5 ms 延时）与第 2 条（顺序/参数）。在自建驱动里给 init 循环补 `fsleep(5000)`、或按 5.10 顺序发末尾 3 条，都属于协议层可控的变量。

### 3.10 一次点亮的端到端协议时序

```text
阶段 1：上电 + LP 初始化（DSI 线在 LP 模式，单端低速）
  5V 供电 → 延时 → 硬件 reset（GPIO2_PC1，拉低再释放，约 20ms + 20ms）
    → [LP/LPDT] DCS 长写 0xFF 98 81 03（page3 配置）
    → [LP] page4 配置 → page1 配置 → page0
    → [LP] DCS 0x11 Exit Sleep（等待 120 ms）
    → [LP] DCS 0x29 Display On（+ 0x35 TE On）
    → 背光 PWM5 使能（pwm-backlight，独立子系统）

阶段 2：HS 视频流（VOP2 + DW DSI + D-PHY）
  VOP2 按 800×1280@67MHz 输出 DPI 像素/时序
    → DW DSI 配 line/vertical timing 与 PLL（目标 502 Mbps → PHY 549 档）
    → D-PHY power_on（配 HS 时序）→ clock lane 进 HS（连续时钟）
    → [HS] 每帧 VSS(0x01) … HSS(0x21) → 像素长包 0x3E … HSE(0x31) … VSE(0x11)
    → ILI9881C 收到每行 2400 B 像素流 → 源极驱动显示

阶段 3：关屏（unprepare）
  [LP] DCS 0x28 Display Off → DCS 0x10 Enter Sleep → 延时 → regulator off
```

- 阶段 1 的每条 DCS 写都是独立 DSI 包；每次 LP 发包都伴随一次精简的 SoT/EoT/HS 切换（LP 模式下走 Escape/LPDT 路径，不依赖 HS 时钟稳定）。
- 阶段 2 是连续 HS 突发流；帧/行同步是短包，像素是 DT=0x3E 长包；背光开关是 PWM5 GPIO/系统的事，与 DSI 协议无关。

---

## 4. CSI-2 协议层（摄像头）

### 4.1 角色与分层

```text
CSI-2 TX（sensor）  ──── D-PHY（HS 差分，1 clock + 1~4 data lane）────►  CSI-2 RX（RK3568：csi_dphy + rkcif）
```

- CSI-2 的分层：**PHY 层**（D-PHY 或 C-PHY）→ **Protocol 层**（Lane Management + LLP 低层协议）→ **Pixel Packing/像素解包** → **应用**（像素流、内嵌数据）。
- 与 DSI 最大不同：**单向**（sensor→host）。sensor 的曝光/增益/分辨率寄存器走 **I2C/CCI**，不经 CSI-2 数据线；没有 BTA、没有 DCS、没有 LP 命令通道。
- RK3568 的 CSI 与 DSI 是**两套独立控制器和 PHY**：`csi_dphy@fe870000` vs `dsi_dphy0@fe850000`，所以“屏幕能不能亮”与 CSI 无关。

### 4.2 包格式（与 DSI 同骨架）

```text
短包（4 B）： [ DI | Data0 | Data1 | ECC ]
长包：        [ DI | WC_L | WC_H | ECC | payload（WC 字节） | CRC_L | CRC_H ]
```

| 字段 | 说明 |
|---|---|
| DI | 同 DSI：`(VC << 6) \| DT`，VC 0~3（高 2 位），DT 低 6 位 |
| WC | 16 位小端，净荷长度 |
| ECC | 对 `DI+WC`（短包 `DI+D0+D1`）的汉明 SECDED，1 B，保护包头 |
| CRC | 长包净荷的 CRC-16，多项式 `x^16+x^12+x^5+1`（0x1021）、初值 0xFFFF，2 B 小端；与 DSI 算法相同，但 DT 表与语义不同 |

> 和 DSI 一样：CSI-2 的 `DI/VC/ECC/CRC` 由 **CSI RX 控制器硬件**校验，软件在 `rkcif` 里按 DT/VC 匹配格式。

### 4.3 CSI-2 数据类型速查（`include/media/mipi-csi2.h:12-45`）

**短包**

| DT | 名称 | 说明 |
|---|---|---|
| 0x00 | FS (Frame Start) | 帧开始 |
| 0x01 | FE (Frame End) | 帧结束 |
| 0x02 | LS (Line Start) | 行开始 |
| 0x03 | LE (Line End) | 行结束 |
| 0x08 ~ 0x0F | Generic short packet 0 ~ 7 | 通用短包 |

**长包**

| DT | 名称 | 说明 |
|---|---|---|
| 0x10 | Null | 空包 |
| 0x11 | Blanking | 消隐填充 |
| 0x12 | Embedded data (8-bit) | 内嵌数据（sensor 元数据） |
| 0x13 ~ 0x16 | Generic long packet 1 ~ 4 | 通用长包 |
| 0x18 / 0x19 / 0x1A / 0x1C / 0x1D | YUV420 8B / 10B / 8B legacy / 8B CS / 10B CS | YUV420 各变体 |
| **0x1E / 0x1F** | **YUV422 8B / 10B** | YUV sensor 常用；`rkcif` 把 `0x1E` 映射到 `V4L2_PIX_FMT_YUYV` |
| 0x20 ~ 0x24 | RGB444 / RGB555 / RGB565 / RGB666 / RGB888 | RGB sensor |
| 0x26 ~ 0x2F | RAW28 / RAW24 / RAW6 / RAW7 / **RAW8 (0x2A)** / **RAW10 (0x2B)** / RAW12 / RAW14 / RAW16 / RAW20 | 摄像头 RAW sensor 常用 RAW10 |
| 0x30 ~ 0x37 | User-defined 0 ~ 7 | 厂商自定义 |

### 4.4 CSI-2 帧 / 行结构与像素打包

```text
一帧：
  FS(0x00) → [ 可选 Embedded data 长包 (DT=0x12) ]
           → [ LS(0x02) → 像素长包（DT=RAW10 0x2B 等）… → LE(0x03) ] × 行数
           → FE(0x01)
帧间/行间可插 Null(0x10) / Blanking(0x11)
```

- 帧、行边界靠短包 FS/FE/LS/LE；没有额外的硬件同步线（sensor 内部把 VSYNC/HSYNC 编码成 CSI-2 短包）。
- 像素打包举例：RAW8 = 1 B/像素；RAW10 = 每 4 像素打包 5 字节（10 bit/像素）；RAW12 = 每 2 像素打包 3 字节；RGB888(0x24) = 3 B/像素；YUV422 8B(0x1E) = 2 B/像素。
- 一行像素通常放在一个长包里（WC ≤ 65535，普通 1080p/2K 行不会超）；超长行会被拆成多个长包。
- sensor 侧寄存器（分辨率、帧率、曝光、lane 数、DT、VC）走 I2C/CCI，与 CSI-2 数据通道分离。

### 4.5 多 lane 与 D-PHY 使用差异

- 多 lane 字节分发与 DSI 相同：按 lane0→N-1 轮转、字节内 LSB first；sensor 端 lane 数与 host 端 `data-lanes` 必须一致。
- CSI-2 的 D-PHY 与 DSI 共用同一套 LP-11/SoT/HS/EoT 规范，但 CSI-2 **不使用 LP 命令通道**：LP 只用于进出 HS 和空闲低功耗；像素/同步包全在 HS 发。
- CSI-2 也支持 ULPS，但没有 BTA，没有 DCS/LPDT；读不到 sensor 状态寄存器（那走 I2C）。
- clock lane 在出流期间通常保持 HS 连续时钟（具体以 sensor 配置为准）。
- RK3568 CSI D-PHY 驱动：`drivers/phy/rockchip/phy-rockchip-inno-csidphy.c`，按 sensor 速率配 THS_SETTLE 等（如 `RK3568_CSIDPHY_CLK_WR_THS_SETTLE 0x160`，`:66`）。

### 4.6 RK3568 的 CSI 落点（7.3.8 树）

| 项 | 位置 |
|---|---|
| CSI D-PHY 节点 | `csi_dphy: phy@fe870000`，`compatible = "rockchip,rk3568-csi-dphy"`（`rk356x-base.dtsi:1838-1849`，`status = "disabled"`） |
| CSI D-PHY 驱动 | `drivers/phy/rockchip/phy-rockchip-inno-csidphy.c` |
| CSI 捕获（MIPI 路径） | `drivers/media/platform/rockchip/rkcif/rkcif-capture-mipi.c`：按 `DT/VC` 命中（`RKCIF_MIPI_CTRL0_DT_ID`、`RKCIF_MIPI_CTRL0_VC_ID`），把 `MIPI_CSI2_DT_*` 映射为 V4L2 格式（`rkcif_output_fmt.mipi.dt`，如 `MIPI_CSI2_DT_YUV422_8B`，`:54-64`） |
| CSI 格式常量 | `include/media/mipi-csi2.h`（§4.3 全表来源） |
| ISP | `drivers/media/platform/rockchip/rkisp1/` |
| 7.3.8 设备树现状 | `rk356x-base.dtsi` 里只有 `csi_dphy`，未找到 rk3568 的 `rkcif` / `rkisp1` / `csi2` host 节点；要做摄像头需另补板级 DT，与本屏无关 |

### 4.7 DSI 与 CSI-2 逐项对照

| 维度 | DSI（显示） | CSI-2（摄像头） |
|---|---|---|
| 方向 | Host→屏为主，**双向**（BTA 读回） | sensor→Host，**单向** |
| 控制器/PHY 实例 | `dsi@fe060000` + `dsi_dphy0@fe850000`（本屏） | `csi_dphy@fe870000` + `rkcif` |
| 底层 D-PHY | 共用规范：LP/HS、LP-11、SoT/EoT、100Ω、同步字 `00011101` | 同左（硬件独立） |
| 包骨架 | DI + WC + ECC + 净荷 + CRC-16 | 同左（相同 ECC/CRC 算法） |
| 帧/行同步 | 视频模式短包 VSS(0x01)/VSE(0x11)/HSS(0x21)/HSE(0x31) | 短包 FS(0x00)/FE(0x01)/LS(0x02)/LE(0x03) |
| 像素长包 DT | RGB888=0x3E、RGB565=0x0E、RGB666=0x1E/0x2E… | RAW8=0x2A、RAW10=0x2B、YUV422 8B=0x1E、RGB888=0x24… |
| 控制/配置通道 | DCS/Generic 命令直接走 DSI（LP 或 HS） | sensor 寄存器走 I2C/CCI；CSI-2 只有 generic short/long 与 embedded data |
| 读回 | 支持（BTA + read request + response DT） | 不支持 BTA；无寄存器回读通道 |
| LP 模式用途 | 初始化 DCS（LPDT）、BTA、ULPS | 仅进出 HS / 低功耗空闲，无 LP 命令通道 |
| 本板实例 | 本屏 800×1280，4 lane，67 MHz，RGB888 | 未启用/未核对；协议对照用 |

---

## 5. 落到本屏驱动（路线 A / B / C）

### 5.1 5.10 DTS ↔ 7.3.8 主线字段映射

| 5.10 实板 DTS（`ztl-YM568-linux.dts`） | 7.3.8 路线 A 落点（自建 `panel-ztl-ili9881c.c`） |
|---|---|
| `compatible = "simple-panel-dsi"` | 自建驱动的 `of_match`：`ztl,ili9881c-800x1280`（三条路线共用一个 compatible，见 README §8.4） |
| `dsi,lanes = <4>` | `dsi->lanes = 4`（desc 的 `.lanes`；`ili9881c_dsi_probe()` 末尾统一赋给 `dsi`，`panel-ilitek-ili9881c.c:2546` 起） |
| `dsi,format = <MIPI_DSI_FMT_RGB888>` | `dsi->format = MIPI_DSI_FMT_RGB888`（现成 probe 里写死 RGB888） |
| `dsi,flags = VIDEO + VIDEO_BURST + LPM + EOT_PACKET` | `desc.mode_flags = MIPI_DSI_MODE_VIDEO + MIPI_DSI_MODE_VIDEO_BURST + MIPI_DSI_MODE_LPM`（不写 `EOT_PACKET`；7.3.8 默认发 EoTp） |
| `display-timings` 800×1280@67 MHz | 驱动内 `struct drm_display_mode`（`.clock = 67000` kHz，hdisplay=800，vdisplay=1280，porch 12/24/24、7/2/9） |
| `panel-init-sequence` 194 条 | init 表 191 条（4 page + 187 命令）+ `prepare()` 发 0x11/0x29/0x35 |
| `reset-gpios = <&gpio2 RK_PC1 GPIO_ACTIVE_LOW>` | `devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_LOW)`；DTS 保留 `reset-gpios` |
| `power-supply = <&vcca1v8_image>`（5.10） | `devm_regulator_get(dev, "power")`；DTS 用 `power-supply = <&vcc5v0_sys>`（见 `readme.md` §8.4.2） |
| `backlight = <&backlight>` | `drm_panel_of_backlight()` 解析 `backlight`；背光节点由 `pwm5` 提供 |
| `init-delay-ms` / `reset-delay-ms` / `enable-delay-ms` 等 | 主线无这些 DT 属性；延时写在驱动 `msleep()` 里 |
| `id` / `id-reg` / `num` / `pinctrl-names` | 5.10 BSP 私有/占位项，主线忽略 |

### 5.2 驱动只碰协议栈的哪一层

```text
你的 panel 驱动（DCS / 页命令 / 时序描述）
   │  只调 DSI 命令 API：
   │    mipi_dsi_dcs_write_buffer_multi()   （2B 命令 → DT=0x15；4B 页命令 → DT=0x39）
   │    mipi_dsi_dcs_write_seq / dcs_read 等
   ▼
drm_mipi_dsi.c  通用 DSI 设备层：选 DT、组 mipi_dsi_msg / mipi_dsi_packet、LPM 标志
   ▼
dw-mipi-dsi.c   DW DSI 主控：写 DSI_GEN_HDR/命令 FIFO，硬件补 ECC/CRC
   ▼
dw-mipi-dsi-rockchip.c + phy-rockchip-inno-dsidphy.c   PLL 速率、视频 timing、D-PHY 时序、上电
   ▼
D-PHY 差分线 → ILI9881C
```

写驱动时**不需要**手动组 DI/WC/ECC/CRC，也不需要碰 D-PHY 寄存器；需要保证的是：`desc.lanes`、`desc.mode_flags`、`format`、`display_mode`、init 表内容和延时正确。

### 5.3 协议级故障对照表（经验方向）

| 现象 / 日志 | 可能的协议层原因 | 先查哪里 |
|---|---|---|
| 无任何 DSI 日志、无 `/dev/dri` | DRM/DSI 未编进内核，或 panel 未 probe/匹配 | `.config`、defconfig、`dmesg \| grep -iE 'drm\|dsi\|panel'` |
| `DPHY clock frequency is out of range` / `failed to get parameter for ... mbps` | lane 速率超 `dppa_map`（1500 Mbps 上限）或算错 | `dw-mipi-dsi-rockchip.c:559`；核对 pclk / bpp / lanes |
| `-EPROBE_DEFER`、panel 不亮 | `power`/`reset`/`backlight` 依赖未就绪 | regulator、gpiod、backlight 节点 |
| 背光亮、黑屏 | LP 命令没发出 / 没 Exit Sleep / 没 Display On / 页没回 page0 | `prepare()` 实际发送顺序；加打印或用逻辑分析仪看 LP 波形 |
| 画面方向反 / 偏移 | MADCTL 方向位（0x36）、时序 porch 不符 | `default_address_mode`、`drm_display_mode` |
| 花屏、闪屏、撕裂 | burst/sync 模式 flags、lane 数、速率/时序、差分信号完整性 | `mode_flags`、`desc.lanes`、`display_mode`、原理图 lane 映射 |
| ECC/CRC 错误（若控制器报） | D-PHY 信号完整性、LP 时序、干扰 | 检查 D-PHY 时序配置、100Ω 差分、示波器 |
| 读 ID / 读状态失败 | 读回路径需 BTA 与屏处于可读状态；ILI9881C 读 ID 需要正确页/寄存器 | 5.10 DTS 的 `id` 相关行是注释掉的，实板未启用读 ID |

> 上表是协议层排查方向，不是本板实测结论；实板日志出来后再更新到 `readme.md`。

### 5.4 写代码时最容易照抄错的两个点

1. **`MIPI_DSI_MODE_EOT_PACKET` 在 7.3.8 头文件里不存在**（`include/drm/drm_mipi_dsi.h` 只有 `MIPI_DSI_MODE_NO_EOT_PACKET`，BIT9）。7.3.8 默认发 EoTp，所以 `mode_flags` 写 `VIDEO + VIDEO_BURST + LPM` 即可，不要照抄 5.10 的 `EOT_PACKET`。
2. **逐条 5 ms 延时与末尾顺序**：5.10 的 194 条是每条发完 `msleep(delay)`（总计约 1.2 s），7.3.8 现成骨架的 init 循环没有逐条延时，且末尾 3 条顺序是 TE On → Sleep Out → 120 ms → Display On，与 5.10 的 Sleep Out → Display On → TE On 不同（其中 Sleep Out / Display On 是 1 字节 DT=0x05，5.10 是 2 字节 DT=0x15 多带 0x00；TE On 两者都是 2 字节 DT=0x15）。点亮不稳时优先核对这里。

---

## 6. 速查卡：缩写

| 缩写 | 全称 | 一句话 |
|---|---|---|
| D-PHY | MIPI D-PHY | 物理层：1 clock + 1~4 data 差分对，LP/HS 双模 |
| LP / HS | Low Power / High Speed | 低速单端 / 高速差分 |
| SoT / EoT | Start / End of Transmission | HS 进入 / 退出序列 |
| EoTp | End of Transmission packet | DT=0x08 的包尾短包 |
| LPDT | Low-Power Data Transmission | Escape 模式里的低速数据传输 |
| BTA | Bus Turnaround | 数据 lane0 换向，DSI 读回用 |
| ULPS | Ultra-Low Power State | 极低功耗态，LP-10 退出 |
| DI | Data Identifier | 1 B：VC(2b) + DT(6b) |
| DT | Data Type | DI 低 6 位，决定包的类型/净荷含义 |
| VC | Virtual Channel | 虚拟通道 0~3 |
| WC | Word Count | 长包净荷字节数（16 位小端） |
| ECC | Error Correction Code | 包头汉明 SECDED |
| CRC | Cyclic Redundancy Check | 长包净荷 CRC-16（0x1021，初值 0xFFFF） |
| DCS | Display Command Set | 显示命令集（0x11/0x29/0x3A…） |
| DPI / DBI | Display Pixel / Bus Interface | 并行像素接口 / 并行命令总线接口 |
| BLLP | Blanking or Low-Power interval | burst 模式下非像素传输区间 |
| TE | Tearing Effect | 防撕裂同步信号（DCS 0x35） |
| MADCTL | Memory Access Control（DCS 0x36） | 行列扫描方向/颜色顺序 |
| CABC | Content Adaptive Backlight Control | 内容自适应背光（DCS 0x53） |
| FS / FE / LS / LE | Frame/Line Start/End（CSI-2） | CSI-2 短包帧/行边界 |
| CCI | Camera Control Interface | 摄像头 I2C 兼容控制接口 |
| THS_SETTLE | D-PHY HS settle timing（CSI PHY 寄存器） | CSI D-PHY 的 HS 建立时序 |

---

## 7. 本文引用的代码位置（7.3.8 为 `kernel-7.3.8/`，5.10 为 `kernel-zhengdianyuanzi/`）

| 文件:行 | 内容 |
|---|---|
| `kernel-7.3.8/drivers/gpu/drm/drm_mipi_dsi.c:456-457` | `MIPI_DSI_MODE_LPM` → `MIPI_DSI_MSG_USE_LPM` |
| `kernel-7.3.8/drivers/gpu/drm/drm_mipi_dsi.c:541-583` | `mipi_dsi_create_packet()`：DI=`(VC<<6)\|DT`、WC/Data 填充、ECC 由硬件补（:558 TODO） |
| `kernel-7.3.8/drivers/gpu/drm/drm_mipi_dsi.c:923-950` | `mipi_dsi_dcs_write_buffer()`：len 1/2/≥3 → DT `0x05/0x15/0x39` |
| `kernel-7.3.8/drivers/gpu/drm/drm_mipi_dsi.c:990` | `mipi_dsi_dcs_write_buffer_multi()` |
| `kernel-7.3.8/drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c:378,408,435,505` | `dw_mipi_message_config()` / `gen_pkt_hdr_write()` / `write()` / `host_transfer()` |
| `kernel-7.3.8/drivers/gpu/drm/bridge/synopsys/dw-mipi-dsi.c:602,814,837,853,983` | 视频模式、行/场时序、D-PHY 时序、`mode_set()` |
| `kernel-7.3.8/drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c:324-363,559-601,721` | `dppa_map` 89~1500 Mbps、`get_lane_mbps()` 10/8 余量算法、PHY timing |
| `kernel-7.3.8/drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c:406,412,522-554,652,726` | MIPI 模式使能、D-PHY 时序变量/寄存器、power_on、configure |
| `kernel-7.3.8/drivers/phy/rockchip/phy-rockchip-inno-csidphy.c:66` | `RK3568_CSIDPHY_CLK_WR_THS_SETTLE 0x160` |
| `kernel-7.3.8/include/video/mipi_display.h:14-76,79-120` | DSI DT 枚举、回读响应 DT、DCS 命令枚举 |
| `kernel-7.3.8/include/drm/drm_mipi_dsi.h:55-149` | `mipi_dsi_packet`、`mipi_dsi_host_ops`、mode flags、像素格式 |
| `kernel-7.3.8/include/media/mipi-csi2.h:12-45` | CSI-2 DT 全表 |
| `kernel-7.3.8/arch/arm64/boot/dts/rockchip/rk356x-base.dtsi:793,821,1838,1850,1862` | `dsi0`、`dsi1`、`csi_dphy`、`dsi_dphy0`、`dsi_dphy1` |
| `kernel-7.3.8/drivers/gpu/drm/panel/panel-ilitek-ili9881c.c:2217,2224,2231,2294,2546` | `switch_page`、`send_cmd_data`、`prepare`、`unprepare`、`dsi_probe`（probe 内统一设置 `mode_flags/format/lanes`） |
| `kernel-7.3.8/drivers/media/platform/rockchip/rkcif/rkcif-capture-mipi.c:54-64` | RKCIF MIPI 输出格式表（`MIPI_CSI2_DT_YUV422_8B` → YUYV）等 |
| `kernel-zhengdianyuanzi/arch/arm64/boot/dts/rockchip/ztl-YM568-linux.dts:89-347` | 5.10 实板 dsi0 + panel 节点（flags :110-113、init 序列 :114-309、timing :316-333） |
| `kernel-zhengdianyuanzi/drivers/gpu/drm/panel/panel-simple.c:248-303` | 5.10 BSP `simple-panel-dsi` 的 DT 序列解析与 DCS 发送 |
| `kernel-7.3.8/doc/屏幕驱动移植/readme.md`、`ztl-ili9881c-init.inc` | 工程主线文档与实板初始化表转换结果 |

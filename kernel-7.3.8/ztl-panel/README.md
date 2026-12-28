# ztl-panel —— kernel-7.3.8 Panel 驱动三条路线目录

配套开关：`kernel-7.3.8/panel_route.conf` 里的 `PANEL_ROUTE=A|B|C`（默认 `A`）。
路由解析与编译目录选择**只在顶层 `kernel-7.3.8/Makefile` 里做**（搜索 `ZTL panel route`）。

> **设备树不分路线**：A / B / C 三条路线共用**同一份 DTS**、同一个 `panel@0` 节点、
> 同一个 `compatible = "ztl,ili9881c-800x1280"`，以及同一套 DT 属性
> （`reset-gpios` / `power-supply` / `backlight`）。切换路线**不需要改 DTS**；
> 三个驱动谁被编进内核，就由谁去匹配这个 compatible。

## 目录分层

```
kernel-7.3.8/
├── panel_route.conf            # ★ 唯一开关：PANEL_ROUTE=A / B / C
├── Makefile                    # 解析 panel_route.conf，按路线决定编谁
├── ztl-panel/
│   ├── README.md               # 本文件
│   ├── A/                      # 路线 A：说明目录（代码不放这里，放 drivers/gpu/drm/panel/）
│   │   └── README.md
│   ├── B/                      # 路线 B：自写 panel 驱动（用户自己写代码）
│   │   ├── Makefile            # Kbuild：本目录 *.c 自动编进内核（不用改）
│   │   └── README.md
│   └── C/                      # 路线 C：完全自写 panel 驱动（用户自己写代码）
│       ├── Makefile            # 同上
│       └── README.md
└── drivers/gpu/drm/panel/      # 路线 A：用户自建 panel-ztl-ili9881c.c（原 panel-ilitek-ili9881c.c 保留不动）
```

## 三条路线怎么编译

| 路线 | 含义 | 代码放哪 | 怎么编进内核 |
|---|---|---|---|
| **A**（默认） | 现成主驱动路线（项目通用路径） | 用户自建 `drivers/gpu/drm/panel/panel-ztl-ili9881c.c`；**原 `panel-ilitek-ili9881c.c` 保留不动** | 顶层不追加目录；`defconfig` 里 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（`panel/Kconfig` + `panel/Makefile` 已登记） |
| **B** | 自己写 panel 驱动（参考模板仿写，为 C 打基础、学 Linux 驱动） | `ztl-panel/B/*.c` | 顶层 `drivers-y += ztl-panel/B/`，本目录所有 `.c` 编进 vmlinux |
| **C** | 完全自己写 panel 驱动（从零） | `ztl-panel/C/*.c` | 顶层 `drivers-y += ztl-panel/C/`，本目录所有 `.c` 编进 vmlinux |

> B 与 C 都注册为 **built-in**（不是 .ko）：7.3.8 当前构建只出 `Image`，不走模块加载。
> 驱动里照常用 `module_platform_driver()` / `module_mipi_dsi_driver()` / `module_init()`
> 即可，built-in 时会自动走 initcall。
> B/C 目录的 `Makefile` 都带互斥守卫：若 `.config` 里 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`
> （路线 A 驱动）没关，编译会直接报错提示先关掉。

## 使用步骤

1. 编辑 `kernel-7.3.8/panel_route.conf`，例如改成 `PANEL_ROUTE=B`。
2. 按路线准备代码 / 配置：
   - **A**：`drivers/gpu/drm/panel/panel-ztl-ili9881c.c`（用户自建）+ `defconfig` 保持
     `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`。
   - **B / C**：把驱动 `.c`（以及可选 `.h`）直接丢进 `ztl-panel/B/` 或 `ztl-panel/C/`，
     **不需要**改 `Makefile`、`Kconfig`；同时把 `defconfig` 里的
     `CONFIG_DRM_PANEL_ZTL_ILI9881C=y` 去掉或注释掉（否则触发互斥报错）。
3. **DTS 不用动**（三条路线共用同一份）。
4. 编译（在 WSL 里）：
   ```bash
   cd ~/ztl
   ./build.sh k738              # 编 Image + dtb + resource.img + boot.img
   ./build.sh linux-updateimg   # 重打 update.img
   ```
   `make` 开头会打印一行 `[ztl-panel] PANEL_ROUTE=...`，确认当前生效路线。
5. 串口/日志自查：
   ```bash
   dmesg | grep -iE 'drm|dsi|panel|vop|dphy'
   ls /dev/dri /dev/fb*
   ```

## 注意

- 同一时间只编一条路线：`PANEL_ROUTE=B` 时不会编 `C/`，反之亦然；`A` 不编 `B/C`。
- **共用 compatible**：A/B/C 三个驱动都必须使用 `compatible = "ztl,ili9881c-800x1280"`
  （不要各用 `ztl,panel-b` / `ztl,panel-c`），这样 DTS 才能一份通用。
- 切到 B/C 时必须关掉 `CONFIG_DRM_PANEL_ZTL_ILI9881C`，否则 A 的驱动和 B/C 的驱动
  都会编进内核抢同一个 compatible（B/C 的 Makefile 会主动报错拦住）。
- 路线切换不需要 `make clean`。
- B/C 驱动也必须读同一套 DT 属性（`reset-gpios`、`power-supply`、`backlight`），
  这样同一份 DTS 才能在三条规定路线下都工作。
- 目录里不要放垃圾 `.c` 测试文件：B/C 的 `Makefile` 会把**所有** `.c` 都编进去。

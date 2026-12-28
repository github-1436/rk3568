# 路线 C —— 完全自写 panel 驱动（从零）

> **状态（2026-12-27 17:20）：已实板验证通过；当前配置已切回路线 A。**
> 验证结论：`panel-ztl-c-dsi` 正常 probe、`card0-DSI-1=connected`，纯红测试整屏无光标无彩线。
> 实现文件：本目录 `panel-ztl-c.c`（373 行，驱动名 `panel-ztl-c-dsi`）；
> 设计要点：初始化表用扁平 DSI 字节流（`FF 98 81 page` 4 字节切页 + `cmd data` 2 字节命令），
> 由 `ztl_c_run_init_seq()` 顺序解码发送；其余时序、mode、DSI 参数与路线 A/B 一致。

- 开关：`kernel-7.3.8/panel_route.conf` 里 `PANEL_ROUTE=C`（已改）。
- 在**本目录**从零写驱动：数据结构、probe/remove、初始化序列、时序、背光全部自己组织。
- 与 B 的目录完全独立；`PANEL_ROUTE=C` 时不会编 `B/`，`PANEL_ROUTE=B` 时不会编 `C/`。
- 参考内核（5.10 全驱动源码）在：`~/ztl/kernel-zhengdianyuanzi`。

## 编写约定

- 文件名不限；本目录下**所有 `.c`** 自动编进内核（built-in），不用改任何 Makefile/Kconfig。
- **compatible 必须与路线 A/B 相同**：`compatible = "ztl,ili9881c-800x1280"`
  （设备树三条路线共用一份，不区分路线；不要自造 `ztl,panel-c`）。
- 读同一套 DT 属性（与 A/B 一致，方便共用 DTS）：
  `reset-gpios`（GPIO2_PC1）、`power-supply`（`vcc5v0_sys`）、`backlight`。
- 本目录 `Makefile` 已带 `ccflags-y += -I$(src)`，可包含自己的本地头文件。
- `module_platform_driver()` / `module_mipi_dsi_driver()` / `module_init()` 在
  built-in 下都能生效；不要写成必须 `insmod` 才生效的假设。
- 不要在目录里保留编译不过的草稿 `.c`（会被一起编，导致整棵内核编译失败）。
- **路线互斥**：`.config` 里若仍有 `CONFIG_DRM_PANEL_ZTL_ILI9881C=y`（路线 A 驱动没关），
  本目录的 `Makefile` 会在编译时直接报错拦截；先关掉再编。

## 编译与验证

```bash
# 1) panel_route.conf 改 PANEL_ROUTE=C
# 2) 关掉 defconfig 里的 CONFIG_DRM_PANEL_ZTL_ILI9881C=y
# 3) 驱动写入本目录
cd ~/ztl && ./build.sh k738 && ./build.sh linux-updateimg
# 4) dmesg | grep -iE 'drm|dsi|panel|vop|dphy'；ls /dev/dri
```

**DTS 不需要改**（和路线 A/B 共用同一份、同一个 compatible）。

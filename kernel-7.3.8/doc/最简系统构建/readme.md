# kernel-7.3.8 最简系统构建记录

> 目标：在 Rockchip SDK（`/home/user/ztl`）里让**主线 7.3.8 内核树**能与三棵厂商 5.10 树共存、
> 单独编译，并且**只保证能启动 + 从 UART2 输出内核日志**，外设后续按需逐个添加。

---

## 0. 最终状态

| 项 | 值 |
|---|---|
| 内核树 | `kernel-7.3.8/`（主线 vanilla 7.3.8） |
| defconfig | `arch/arm64/configs/rk3568_minimal_defconfig`（本次新建） |
| 设备树 | `arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dts`（主线自带，**占位用**） |
| 控制台 | `ttyS2 @ 1500000`（`stdout-path = "serial2:1500000n8"`） |
| 构建命令 | `./build.sh kernel-7.3.8`（便捷别名：`./build.sh k738` / `kernel-7.3` / `7.3-kernel` / `7.3.8-kernel` / `主线内核`） |
| 配置菜单 | `./build.sh kernel-config-7.3`（别名 `kernel-config-7.3.8` / `kconfig-7.3` / `menuconfig-7.3` / `k738-config` / `7.3内核配置`；直接对 `kernel-7.3.8` 执行 `make ARCH=arm64 rk3568_minimal_defconfig` → `make menuconfig` → `make savedefconfig` 并写回 `rk3568_minimal_defconfig`） |
| 产物 | `arch/arm64/boot/Image`、`.../rk3568-evb1-v10.dtb`、`resource.img`、`boot.img` |

⚠️ **板子是 ztl-YM568，当前用的是 EVB1 的 dts 占位**。若串口无输出，第一件事是确认板子调试串口
是否为 uart2 / 引脚是否为 `uart2m0_xfer`。

> **与 update.img 共用内核的关系（2026-12-23）**：`./build.sh kernel` / `oh-kernel` /
> `a17-kernel` 编的是 Android 17 与 OpenHarmony `update.img` 共用的 **linux-6.6**
> （`openharmony/.../boot_linux.img`）；**7.3.8 这棵树是独立的**，只通过
> `./build.sh kernel-7.3.8`（或便捷别名 `./build.sh k738`，带低优先级 + 日志
> `kernel-7.3.8/kernel-7.3.8-build.log`）单独编，产物留在 `kernel-7.3.8/` 下，
> 不影响两个系统的打包（目前也尚未打包进 update.img）。

---

## 1. SDK 侧脚本改造（`device/rockchip/common/scripts/mk-kernel.sh`）

为了让多棵树共存、每棵树可以有自己的一套参数，做了以下改动。

### 1.1 per-tree 配置覆盖（核心）

新增 `kernel_tree_load_config()`：会 `source` `<tree>/.rk-kernel.conf`（普通 `KEY=VALUE`），
在 `source kernel-helper` **之前**执行，所以连 `RK_KERNEL_ARCH` / 工具链都能覆盖。

接入点：`build_hook()`、`pre_build_hook()`、`build_all_kernels()` 循环内。

### 1.2 上一版的"过滤/拦截"已撤销

- `kernel_tree_buildable()` 保留，但**只打 warning**，不再 `exit 1`
- `kernel_buildable_trees()` 已删除
- `init_hook` 不再因为树不可编而中断

原因：需求变成"四棵树共存"，不是"把 7.3.8 排除掉"。

### 1.3 `build_all_kernels()` 逐树复位

每棵树构建前，把 `CFG / DTS_NAME / DTS_DIR / DTS_IMG / ARCH / SKIP_CHECKS` 复位到全局值，
再加载该树配置；循环结束后整体还原 —— 树之间不会互相污染。

临时排除某棵：

```bash
RK_KERNEL_SKIP="kernel-7.3.8" ./build.sh kernel-all
```

### 1.4 新增三个目标推导函数

```sh
kernel_dts_target()      # 默认 $RK_KERNEL_DTS_NAME.img；置空则只编 dtb
kernel_dts_dtb_target()  # 带厂商子目录，如 rockchip/rk3568-evb1-v10.dtb
kernel_img_target()      # 取 RK_KERNEL_IMG 的 basename，如 Image
```

### 1.5 `kernel_var_reset()`：区分 unset 与 empty

恢复变量时必须区分"未设置"和"空值"。直接 `export RK_KERNEL_DTS_IMG="$SAVED"` 会把
"未设置"变成"空"，导致三棵 5.10 树也退化成只编 dtb —— 这是实际踩过的坑。

### 1.6 缺失产物降级为 warning

- `resource.img` 不存在 → 跳过 FIT 并 warning
- `boot.img` 不存在 → 不更新 `output/firmware/boot.img` 并 warning（原来会直接建悬空链接）

### 1.7 一次性目录改造（需在 WSL 里执行）

```bash
cd ~/ztl
mv kernel kernel-5.10 && ln -rsf kernel-5.10 kernel
```

不做的话，`./build.sh kernel-<name>` 会被脚本的安全检查挡住：
`kernel is a real directory, refusing to replace it!`

> 备注：Windows 侧经 `//wsl$`（9P）**无法**创建 POSIX 符号链接 —— 会生成一个内容为
> `!<symlink>` 的普通文件，会让 SDK 直接坏掉。这一步只能在 WSL 里做。

---

## 2. `kernel-7.3.8/.rk-kernel.conf`（本次新建）

```sh
RK_KERNEL_CFG="rk3568_minimal_defconfig"
RK_KERNEL_DTS_NAME="rk3568-evb1-v10"
RK_KERNEL_DTS_DIR="kernel/arch/arm64/boot/dts/rockchip"
RK_KERNEL_DTS="$RK_KERNEL_DTS_DIR/$RK_KERNEL_DTS_NAME.dts"
RK_KERNEL_DTB="$RK_KERNEL_DTS_DIR/$RK_KERNEL_DTS_NAME.dtb"
RK_KERNEL_SKIP_CHECKS=1
```

`RK_KERNEL_SKIP_CHECKS=1` 用于跳过 `check-kernel` / `check-kernel-dtb` /
`check-power-domain` / `check-security` —— 这些检查针对 SDK 的 dts 和安全配置，主线树不适用。

---

## 3. 最小配置 `rk3568_minimal_defconfig`（本次新建）

**22 个符号，逐个核对都真实存在于这棵树的 Kconfig。** 目标是"能起来 + 串口出日志"。

### 3.1 串口事实（从 dts 核实，不是猜的）

```
rk3568-evb1-v10.dts:35   chosen { stdout-path = "serial2:1500000n8"; }
rk356x-base.dtsi:1458    uart2: serial@fe660000
                         compatible = "rockchip,rk3568-uart", "snps,dw-apb-uart"
                         reg-io-width = <4>; reg-shift = <2>;
```

→ 控制台是 **ttyS2 @ 1500000**，驱动是 8250 的 **DesignWare** 变体。

### 3.2 配置内容与理由

| 组 | 选项 | 为什么必须 |
|---|---|---|
| 平台 | `ARCH_ROCKCHIP` | 顺带 select `PINCTRL` / `PM` / `ROCKCHIP_TIMER` |
| uart2 依赖链 | `COMMON_CLK_ROCKCHIP` + `CLK_RK3568` | uart2 的 `clocks = <&cru SCLK_UART2>, <&cru PCLK_UART2>`，没有 CRU 驱动串口 probe 不上 |
| | `PINCTRL_ROCKCHIP` | `pinctrl-0 = <&uart2m0_xfer>`（这棵树是单文件 `pinctrl-rockchip.c`，没有 per-SoC 符号） |
| | `REGULATOR` + `REGULATOR_FIXED_VOLTAGE`、`ROCKCHIP_PM_DOMAINS` | 电源域驱动 `depends on PM / REGULATOR / HAVE_ARM_SMCCC_DISCOVERY`，不满足会被 olddefconfig 丢掉 |
| 串口 | `TTY` / `SERIAL_8250` / `SERIAL_8250_CONSOLE` / `SERIAL_8250_DW` / `SERIAL_OF_PLATFORM` / `NR_UARTS=4` / `RUNTIME_UARTS=4` | `SERIAL_8250_CONSOLE` 会 select `SERIAL_EARLYCON` 并编译 `8250_early.o`，earlycon 直接可用 |
| 日志 | `PRINTK` / `PRINTK_TIME` / `LOG_BUF_SHIFT=18` / `KALLSYMS` / `KALLSYMS_ALL` / `DEBUG_KERNEL` / `DEBUG_BUGVERBOSE` / `FRAME_POINTER` | `DEBUG_KERNEL` **没有 default（默认 n）**，不显式开就没有 debug 子项；`FRAME_POINTER` 让 oops 栈可读 |

arm64 本身已 select `ARM_ARCH_TIMER` / `ARM_GIC` / `ARM_GIC_V3` / `ARM_PSCI_FW` /
`COMMON_CLK` / `ARCH_WANT_FRAME_POINTERS`，所以没有重复写。

### 3.3 注意事项

- `CONFIG_MODULES` 当前是 **not set**（5.10 树是 `=y`）。主线 in-tree 的 `modules` 目标在
  `CONFIG_MODULES=n` 时是 `modules: @:`（no-op），不会报错。**以后要编模块必须先补 `CONFIG_MODULES=y`**。
- 想加 gdb 调试就补 `CONFIG_DEBUG_INFO=y`。

---

## 4. 构建过程中遇到的问题与处理

### 问题 1：`No rule to make target 'arch/arm64/boot/dts/rk3568-evb1-v10.dtb'`

**现象**

```
+ make -C /home/user/ztl/kernel/ ... rk3568-evb1-v10.dtb
make[2]: *** No rule to make target 'arch/arm64/boot/dts/rk3568-evb1-v10.dtb'.  Stop.
```

**根因**

主线 7.3.8 顶层 `Makefile:1667`：

```make
%.dtb: dtbs_prepare
	$(Q)$(MAKE) $(build)=$(dtstree) $(dtstree)/$@
```

`dtstree = arch/arm64/boot/dts`，make 目标会被拼成 `arch/arm64/boot/dts/<你传的目标>`。
脚本传的是裸名 `rk3568-evb1-v10.dtb` → 实际去找 `arch/arm64/boot/dts/rk3568-evb1-v10.dtb`，
但 dts 真实位置在 **`rockchip/` 子目录**下（`rockchip/Makefile` 里有
`dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3568-evb1-v10.dtb`）。

SDK 5.10 树走 `arch/arm64/Makefile` 里的 `%.img` 规则，目标名不需要带目录，所以这个坑一直没暴露。
（recovery 分支早就处理对了：`RECOVERY_KERNEL_DTB_TARGET="${RECOVERY_KERNEL_DTB##*/boot/dts/}"`。）

**处理**：新增 `kernel_dts_dtb_target()`，补上厂商子目录 → `rockchip/rk3568-evb1-v10.dtb`。
两处调用点（`build_hook()` 的 `kernel*` 分支、`build_all_kernels()` 循环内）替换。

---

### 问题 2：构建"成功"但没有内核镜像

**现象**：`Running 10-kernel.sh - build_kernel-7.3.8 succeeded.`，但实际只有 dtb：

```
arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dtb   64873 B  ✅
arch/arm64/boot/Image                              不存在  ❌
vmlinux                                            不存在  ❌
```

日志里的 `Skipping FIT: no resource.img` / `No boot.img` 只是表象，根子是没有镜像。

**根因**

SDK 5.10 树的 `%.img` 规则（`kernel-5.10/arch/arm64/Makefile:212`）：

```make
%.img:
	$(Q)$(MAKE) rockchip/$*.dtb Image.lz4 modules
	$(Q)$(srctree)/scripts/mkimg --dtb $*.dtb
```

它**顺手把 Image 和 modules 一起编了**。主线树走 `rockchip/xxx.dtb` 只碰 dtb，镜像完全不编。

**处理**：新增 `kernel_img_target()`（取 `RK_KERNEL_IMG` 的 basename），在
「`DTS_TARGET` 为空」的两个分支里追加 `run_command $KMAKE "$(kernel_img_target)"`。

---

### 问题 3：没有 `resource.img`，FIT 打不出 `boot.img`

**现象**

```
Skipping FIT for kernel: no resource.img
No boot.img in kernel, firmware/boot.img not updated
```

**根因**

`device/rockchip/.chips/rk3566_rk3568/boot.its` 的 `conf` 节点有 `multi = "resource"`，
`images` 里有：

```dts
resource {
    data = /incbin/("@RESOURCE_IMG@");
    type = "multi";
};
```

所以**缺 `resource.img` 时 FIT 直接打不出来**。完整链路：

```
%.img  →  scripts/mkimg --dtb X.dtb
            └→ scripts/resource_tool <dtb> [logo.bmp] [logo_kernel.bmp]  →  resource.img
```

`resource.img` 头部 magic 是 `RSCE`，格式为：

```
块 0        header  (magic "RSCE")
块 1..N     index table，每条目固定占 1 块
块 N+1..    内容区，每个文件按 512 B 向上取整
```

- header：`magic[4]` / `resource_ptn_version=0` / `index_tbl_version=0` / `header_size=1` /
  `tbl_offset=1` / `tbl_entry_size=1` / `tbl_entry_num=文件数`
- entry：`tag="ENTR"` / `path[220]` / `hash[32]`（存 SHA-1，20 字节）/ `content_offset`（块）/ `content_size`（字节）
- **`fix_path()` + `FDT_PATH` 是关键**：第一个 `.dtb` 的 entry path 被强制改名为 **`rk-kernel.dtb`**，
  源码注释写着 `sync with ./board/rockchip/rk30xx/rkloader.c` —— 这是 U-Boot 侧硬编码的名字，**不能改**

主线 7.3.8 缺 `scripts/mkimg`、`scripts/resource_tool`（连 `.c` 都没有）、`logo.bmp`、
`logo_kernel.bmp`，以及 `arch/arm64/Makefile` 的 `%.img` 规则。

**处理：从 5.10 树逐个复制过来**

| 文件 | 大小 | 权限 | 用途 |
|---|---|---|---|
| `scripts/resource_tool.c` | 39690 B | 644 | 打包器源码 |
| `scripts/mkimg` | 6450 B | 755 | 驱动整个打包流程的 shell |
| `scripts/bmpconvert` | 12170 B | 755 | python 脚本，转换 logo bmp |
| `logo.bmp` | 3072056 B | 644 | 开机 logo |
| `logo_kernel.bmp` | 3072056 B | 644 | 内核 logo |

**没复制、也不该复制的**

| 文件 | 原因 |
|---|---|
| `scripts/mkbootimg` | `mkimg` 只在 `[ -x ${srctree}/scripts/mkbootimg ]` 时才走 `make_boot_img`。不复制 → 只产出 `resource.img`，不产 `boot.img` —— 正是我们要的（`boot.img` 由 SDK 的 `mk-fitimage.sh` 打 FIT） |
| `scripts/repack-bootimg` | 同上，只在 `BOOT_IMG` 存在时用 |
| `arch/arm64/Makefile` 的 `%.img` 规则 | **不能照抄** —— 主线没有 `Image.lz4` 目标（`BOOT_TARGETS := Image vmlinuz.efi image.fit`），照抄会直接失败。改为新增一份用 `Image` 的规则 |
| `scripts/resource_tool` 二进制 | 是 5.10 树编出来的产物，7.3.8 会自己编 |

**配套改动 A** — `kernel-7.3.8/scripts/Makefile` 第 7 行插入（与 5.10 树一致）：

```make
hostprogs-always-$(CONFIG_ARCH_ROCKCHIP)		+= resource_tool
```

`.config` 里 `CONFIG_ARCH_ROCKCHIP=y`，所以这行生效，`make` 会自动把 `resource_tool.c`
编成 host 程序 `scripts/resource_tool`。

**配套改动 B** — `kernel-7.3.8/arch/arm64/Makefile` 新增 `%.img` 规则（**唯一差异是用 `Image`
代替 `Image.lz4`**）：

```make
MAKE_MODULES ?= y

%.img:
ifeq ("$(CONFIG_MODULES)$(MAKE_MODULES)$(srctree)","yy$(objtree)")
	$(Q)$(MAKE) rockchip/$*.dtb Image modules
else
	$(Q)$(MAKE) rockchip/$*.dtb Image
endif
	$(Q)bash $(srctree)/scripts/mkimg --dtb $*.dtb

CLEAN_DIRS += out
CLEAN_FILES += boot.img kernel.img resource.img zboot.img
```

**配套改动 C** — `.rk-kernel.conf` 删掉 `RK_KERNEL_DTS_IMG=""`，7.3.8 改走标准 `%.img`。
`mk-kernel.sh` 里的 `kernel_make_resource_img()`（借 `rkbin/tools/resource_tool`）保留为
fallback，现在**不会被触发**。

---

### 问题 4：`./scripts/mkimg: Permission denied`

**现象**

```
HOSTCC  scripts/resource_tool
make[1]: ./scripts/mkimg: Permission denied
make[1]: *** [arch/arm64/Makefile:199: rk3568-evb1-v10.img] Error 127
```

`HOSTCC scripts/resource_tool` 编过了 —— 说明 C 源码没问题，卡住的只是执行位。

**根因**：从 Windows 侧经 `//wsl$`（9P）复制文件，**执行位在 WSL 里丢了**。
Windows 侧 `ls` 显示 `-rwxr-xr-x` 是 9P 的模拟视图，不等于 WSL 里的真实权限。

**处理**

1. `arch/arm64/Makefile` 不依赖执行位，显式用解释器调用：
   ```diff
   -	$(Q)$(srctree)/scripts/mkimg --dtb $*.dtb
   +	$(Q)bash $(srctree)/scripts/mkimg --dtb $*.dtb
   ```
2. `scripts/mkimg` 里对 `bmpconvert` 的调用也加固（它的 shebang 是 `#!/usr/bin/env python`，
   Ubuntu 26.04 上很可能没有 `python` 命令）：
   ```sh
   if [ -f ${srctree}/scripts/bmpconvert ]; then
       BMP_PY="$(type -p python3 || type -p python || true)"
       if [ -n "${BMP_PY}" ]; then
           if [ -f ${LOGO_PATH} ]; then
               ${BMP_PY} ${srctree}/scripts/bmpconvert ${LOGO_PATH};
           fi
           if [ -f ${LOGO_KERNEL_PATH} ]; then
               ${BMP_PY} ${srctree}/scripts/bmpconvert ${LOGO_KERNEL_PATH};
           fi
       else
           echo "  Skipped: no python interpreter for bmpconvert" >&2
       fi
   fi
   ```

可选（在 WSL 里补真实权限，不做也不影响）：

```bash
chmod +x ~/ztl/kernel-7.3.8/scripts/mkimg ~/ztl/kernel-7.3.8/scripts/bmpconvert
```

> 备注：`mkimg` 里 `scripts/resource_tool ${DTB_PATH} ...` 是**不带 bash 的直接调用**。
> 它由 `HOSTCC` 编出来，`make` 会自动给执行位，所以没问题。

---

## 5. 构建与验证

### 构建

```bash
cd ~/ztl
./build.sh kernel-7.3.8
```

预期日志：

```
Loading per-tree kernel config: /home/user/ztl/kernel-7.3.8/.rk-kernel.conf
+ make ... rk3568_minimal_defconfig
+ make ... rk3568-evb1-v10.img
  DTC     arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dtb
  HOSTCC  scripts/resource_tool
  OBJCOPY arch/arm64/boot/Image
  Image:  resource.img (with rk3568-evb1-v10.dtb logo.bmp logo_kernel.bmp) is ready
+ .../mk-fitimage.sh kernel/boot.img .../boot.its .../Image .../rk3568-evb1-v10.dtb kernel/resource.img
+ ln -rsf kernel/boot.img .../output/firmware/boot.img
Running 10-kernel.sh - build_kernel-7.3.8 succeeded.
```

`resource.img` 现在有 **3 个条目**（dtb + 2 个 logo）。

### 验证串口

串口参数：**1500000 8N1**（不是 115200）。

没有 `boot.img` 时最快的方式是 U-Boot 里直接加载两个文件：

```
load mmc 0:1 0x02080000 Image
load mmc 0:1 0x01f00000 rk3568-evb1-v10.dtb
booti 0x02080000 - 0x01f00000
```

预期输出：

```
[    0.000000] Booting Linux on physical CPU 0x0000000000 [0x412fd050]
[    0.000000] Linux version 7.3.8 ...
[    0.000000] Machine model: Rockchip RK3568 EVB1 V10 Board
[    0.000000] earlycon: uart8250 at MMIO 0xfe660000 (options '1500000n8')
[    1.xxxxxx] fe660000.serial: ttyS2 at MMIO 0xfe660000 (irq = ..., base_baud = 1500000)
[    1.xxxxxx] printk: legacy console [ttyS2] enabled
...
[    2.xxxxxx] VFS: Cannot open root device "" or unknown-block(0,0)
[    2.xxxxxx] Kernel panic - not syncing: VFS: Unable to mount root fs
```

**panic 在 `VFS: Unable to mount root fs` 就是成功** —— 说明内核跑起来了、日志通了、串口对了
（当前没有 rootfs，这是预期的）。

如果**一行都没有**，先查两件事：板子调试串口是不是 uart2（`uart2m0_xfer` 引脚）、
U-Boot 有没有把 `stdout-path` 传下来。

### 想要更早的日志

dts 的 `stdout-path` 已经够用（不加 `console=` 也会走 ttyS2）。如果驱动 probe 之前就要看输出，
在 kernel cmdline 加 earlycon：

```
earlycon=uart8250,mmio32,0xfe660000
```

（追加到 `parameter-*.txt` 的 `CMDLINE` 即可。）

---

## 6. 四棵树共存的使用方式

| 命令 | 效果 |
|---|---|
| `./build.sh kernel-5.10` | 切回原树 |
| `./build.sh kernel-new` | 切到 kernel-new |
| `./build.sh kernel-zhengdianyuanzi` | 切到正点原子树 |
| `./build.sh kernel-7.3.8` | 切到主线 7.3.8 |
| `./build.sh kernel` | 沿用 `output/.kernel` 记住的那棵 |
| `./build.sh kernel-all` | 四棵原地全编，不动符号链接、不写 `.kernel` |
| `RK_KERNEL_SKIP="kernel-7.3.8" ./build.sh kernel-all` | 暂时排除某棵 |

**命名规则**：目录名必须叫 `kernel-<name>`，`init_hook` 硬编码 `KERNEL_DIR=kernel-$RK_KERNEL_VERSION`，
而 `$RK_KERNEL_VERSION` 就是命令行 `kernel-` 后面的字符串 —— 与 Makefile 里的版本号无关。

**`RK_KERNEL_VERSION` 切换后不是版本号**：符号链接化之后，`kernel_version()` 走
`case "$KERNEL_DIR" in kernel-*) echo ${KERNEL_DIR#kernel-}`，返回的是**树名后缀**。
真正代表内核版本的是 `RK_KERNEL_VERSION_RAW`（`kernel_version_raw()` 读 Makefile），
`linux-headers` / `linux-kbuild-5.10` 这些路径用的是它，不受影响。

打包侧不用改：`kernel-helper` 是 `RK_KERNEL_DIR="${RK_KERNEL_DIR:-kernel}"`，
切到哪棵，`./build.sh updateimg` 打进去的就是哪棵。

### ⚠️ 一个坑

改名之后，`kernel-5.10` 里已有的 `.o.d` / `.cmd` 依赖文件记录的是**旧绝对路径**
`/home/user/ztl/kernel/...`。

- 符号链接还指向 `kernel-5.10` 时重编它 → 路径照样解析成自己，**没问题**
- 但如果先把符号链接切到别的树（比如 `kernel-new`），再用 `kernel-all` 重编 `kernel-5.10`
  → 那些旧依赖会解析到 `/home/user/ztl/kernel/`（此时是 kernel-new），可能拉到错的头文件

所以**要在符号链接指向别的树时重编 `kernel-5.10`，先清一次**：

```bash
make -C kernel-5.10 distclean      # 或至少删 *.o.d / .*.cmd
```

---

## 7. 后续待办

1. **换掉占位 dts** — 当前用 `rk3568-evb1-v10.dts`，需要把 `ztl-YM568-linux.dts` 及其依赖的
   rk3568 dtsi 适配到 7.x。
2. **移植 defconfig** — `rockchip_linux_defconfig`（7.x 的 Kconfig 变动不小）。
3. **加外设** — 直接往 `rk3568_minimal_defconfig` 里加（保持最小），或执行
   `./build.sh kernel-config-7.3` 开 menuconfig（退出保存后会 `savedefconfig` 覆盖回
   `arch/arm64/configs/rk3568_minimal_defconfig`；需在交互式终端运行）。
   注意**不要**用 `./build.sh kernel-7.3.8 kernel-config`：SDK 的 `build.sh` 在 `pre-build`
   阶段只用第一个选项调用 `hook_check`，两个选项组合时 `pre-build` 的 `menuconfig` 会被跳过，
   然后进入 `build` 阶段把内核重编一遍（不报错但不打开菜单）。`kernel-config-7.3` 直接调
   `make`，不受该问题影响，menuconfig 失败时会如实返回退出码并提示原因。
   **要编模块先补 `CONFIG_MODULES=y`**。
4. **根文件系统** — 当前没有 rootfs，最终会 panic 在 `VFS: Unable to mount root fs`。
5. **独立评估** — 若要真正可用，还需决定 7.3.8 与 SDK 的 FIT / 分区方案如何衔接。

---

## 8. `kernel-all` 报错：`kernel-5.10: missing ... rk3568_minimal_defconfig`

### 现象

`./build.sh all`（走 `mk-kernel.sh kernel-all`）第一棵树就失败：

```
kernel-5.10: missing arch/arm64/configs/rk3568_minimal_defconfig or rk3568-evb1-v10.dts
+ make -C /home/user/ztl/kernel-5.10/ ... rk3568_minimal_defconfig
*** Can't find default configuration "arch/arm64/configs/rk3568_minimal_defconfig"!
```

### 根因：活动树的 per-tree 配置泄漏进了「全局配置」

`kernel-all` **不走 `init_hook()`**，所以 `kernel` 符号链接停留在上一次构建的树
（这里是 `kernel-7.3.8`）。而 `build_hook()` 在分发命令前无条件执行了：

```sh
kernel_tree_load_config "${RK_KERNEL_DIR:-kernel}"   # → 加载 kernel-7.3.8/.rk-kernel.conf
```

于是全局 `RK_KERNEL_CFG` / `RK_KERNEL_DTS_NAME` / `RK_KERNEL_SKIP_CHECKS` 被改成 7.3.8 的值。
`build_all_kernels()` 入口再把这些值存成 `SAVED_*` 当作「全局配置」，每棵树复位时用的就是
7.3.8 的 defconfig。`kernel-5.10` 自己没有 `.rk-kernel.conf`，于是直接拿
`rk3568_minimal_defconfig` 去编 → 报错。

### 本次修改清单

只动了 **一个文件**：`device/rockchip/common/scripts/mk-kernel.sh`，共 4 处。

#### 修改 1：`build_hook()` — 不再让活动树配置污染 `kernel-all`（核心修复）

改前：

```sh
build_hook()
{
	check_config RK_KERNEL RK_KERNEL_CFG || false
	kernel_tree_load_config "${RK_KERNEL_DIR:-kernel}"
	source "$RK_SCRIPTS_DIR/kernel-helper"
```

改后：

```sh
build_hook()
{
	check_config RK_KERNEL RK_KERNEL_CFG || false

	# kernel-all builds every tree in place, and build_all_kernels() resets
	# each tree to the *global* config before applying <tree>/.rk-kernel.conf.
	# Loading the active tree's config here (the "kernel" symlink may point at
	# kernel-7.3.8) would leak its settings into that global snapshot, so the
	# 5.10 trees would then be built with 7.3.8's minimal defconfig/DTS.
	if [ "$1" != "kernel-all" ]; then
		kernel_tree_load_config "${RK_KERNEL_DIR:-kernel}"
	fi
	source "$RK_SCRIPTS_DIR/kernel-helper"
```

影响：`kernel` / `kernel-7.3.8` / `kernel-config` / `kernel-make` 等命令行为**不变**，
只有 `kernel-all` 不再加载活动树的 per-tree 配置。

#### 修改 2：`build_all_kernels()` — 不可编的树改为跳过，不再拖垮整体

改前：`kernel_tree_buildable()` 失败只打 warning，随后照样 `make_kernel_config`，
make 一失败整个 `kernel-all` 就退出。

改后：

```sh
		if ! kernel_tree_buildable "$tree"; then
			warning "$tree: missing arch/${RK_KERNEL_ARCH:-arm64}/configs/${RK_KERNEL_CFG:-rockchip_linux_defconfig} or ${RK_KERNEL_DTS_NAME:-<dts>}.dts"
			if [ -n "$RK_KERNEL_ALL_STRICT" ]; then
				error "Refusing to build $tree (RK_KERNEL_ALL_STRICT=1)."
				error "Add $tree/.rk-kernel.conf to override RK_KERNEL_CFG/RK_KERNEL_DTS_NAME."
				return 1
			fi
			warning "Skipping $tree: add $tree/.rk-kernel.conf to override RK_KERNEL_CFG/RK_KERNEL_DTS_NAME."
			continue
		fi
```

`RK_KERNEL_ALL_STRICT=1` 可恢复「遇到不可编的树就报错退出」的旧行为。

#### 修改 3：`build_all_kernels()` — 打印每棵树实际生效的配置

```sh
		message "$tree: defconfig=${RK_KERNEL_CFG:-rockchip_linux_defconfig} dts=${RK_KERNEL_DTS_NAME:-<none>}"
```

输出示例（用来确认没有串味）：

```
kernel-5.10: defconfig=rockchip_linux_defconfig dts=ztl-YM568-linux
kernel-7.3.8: defconfig=rk3568_minimal_defconfig dts=rk3568-evb1-v10
```

#### 修改 4：`build_all_kernels()` — 没有 `CONFIG_MODULES` 的树跳过 modules

改前：无条件 `run_command $KMAKE modules` + `modules_install`。

改后：

```sh
		# Trees without CONFIG_MODULES (e.g. the minimal 7.3.8 config) have no
		# "modules" target at all, which would abort the whole kernel-all run.
		if [ -n "$DRY_RUN" ] || \
			grep -q "^CONFIG_MODULES=y" "$tree/.config" 2>/dev/null; then
			run_command $KMAKE modules

			MOD_DIR="$RK_OUTDIR/kernel-modules-$tree"
			run_command $KMAKE modules_install INSTALL_MOD_PATH="$MOD_DIR"
			if [ -d "$MOD_DIR/lib/modules/" ]; then
				run_command find "$MOD_DIR/lib/modules/" -type l -delete
			fi
		else
			warning "Skipping modules for $tree: CONFIG_MODULES is not enabled"
		fi
```

### 没有改的东西

- 三棵 5.10 树（`kernel-5.10` / `kernel-new` / `kernel-zhengdianyuanzi`）：**不需要**新增
  `.rk-kernel.conf`，全局配置本来就匹配它们。
- `kernel-7.3.8/.rk-kernel.conf`：内容不变（minimal defconfig + evb1 dts + `SKIP_CHECKS=1`）。
- `rk3568_minimal_defconfig` / dts / `scripts/mkimg` / `scripts/resource_tool` / `arch/arm64/Makefile`
  的 `%.img` 规则：全部不动。

### 验证

三棵 5.10 树（`kernel-5.10` / `kernel-new` / `kernel-zhengdianyuanzi`）都确认存在
`arch/arm64/configs/rockchip_linux_defconfig` 与
`arch/arm64/boot/dts/rockchip/ztl-YM568-linux.dts`，无需各自的 `.rk-kernel.conf`。
全局配置来自 `output/.config`：`RK_KERNEL_CFG="rockchip_linux_defconfig"`、
`RK_KERNEL_DTS_NAME="ztl-YM568-linux"`、`RK_KERNEL_ARCH="arm64"`。
`bash -n mk-kernel.sh` 语法通过。

---

## 9. 第二处泄漏：`kernel-new` 的 FIT 去找 7.3.8 的 dtb

### 现象

修完第 8 节后，`kernel-5.10` 和 `kernel-7.3.8` 都过了，轮到 `kernel-new` 时：

```
FATAL ERROR: Couldn't open "/home/user/ztl/kernel-new/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dtb": No such file or directory
/home/user/ztl/rkbin/tools/mkimage: Can't read kernel-new/boot.img.tmp: Invalid argument
ERROR: ... mk-kernel.sh: build_all_kernels(385)
```

### 根因：`RK_KERNEL_DTS` / `RK_KERNEL_DTB` 没有参与逐树复位

`build_all_kernels()` 之前只复位了 `CFG` / `CFG_FRAGMENTS` / `DTS_NAME` / `DTS_DIR` /
`DTS_IMG` / `ARCH` / `SKIP_CHECKS`，**漏了 `RK_KERNEL_DTS` 和 `RK_KERNEL_DTB`**。

而 `kernel-7.3.8/.rk-kernel.conf` 里是显式写死的：

```sh
RK_KERNEL_DTS="$RK_KERNEL_DTS_DIR/$RK_KERNEL_DTS_NAME.dts"
RK_KERNEL_DTB="$RK_KERNEL_DTS_DIR/$RK_KERNEL_DTS_NAME.dtb"
```

于是 7.3.8 编完后，`RK_KERNEL_DTB` 停在
`kernel/arch/arm64/boot/dts/rockchip/rk3568-evb1-v10.dtb`，
下一棵树 `kernel-new` 复位时**没清掉它**，FIT 阶段就拿这个路径去 `kernel-new/` 里找文件 → 不存在。

注意：`DTS_NAME` 复位是对的，所以 `kernel-new` 的 `ztl-YM568-linux.img` / `resource.img`
都正常编出来了，**只有 FIT 打包这一步用错了 dtb 路径**。

### 修改清单（同样是 `mk-kernel.sh`）

#### 修改 5：`build_all_kernels()` 把 DTS/DTB/IMG 纳入保存-复位-还原

```sh
	local SAVED_DTS="$RK_KERNEL_DTS"
	local SAVED_DTB="$RK_KERNEL_DTB"
	local SAVED_IMG="$RK_KERNEL_IMG"
```

每棵树复位时（`kernel_tree_load_config` **之前**）追加：

```sh
		export RK_KERNEL_DTS="$SAVED_DTS"
		export RK_KERNEL_DTB="$SAVED_DTB"
		export RK_KERNEL_IMG="$SAVED_IMG"
```

函数结尾还原全局配置时同样追加这三行。

#### 修改 6：FIT 打包前校验输入，缺文件就跳过而不是让 mkimage 崩

`build_all_kernels()` 与 `do_build()` 两处 FIT 调用都改成先收集缺失文件：

```sh
			FIT_IMG="$(kernel_tree_path "$tree" "$RK_KERNEL_IMG")"
			FIT_DTB="$(kernel_tree_path "$tree" "$RK_KERNEL_DTB")"
			FIT_MISSING=""
			for f in "$FIT_IMG" "$FIT_DTB" "$tree/resource.img"; do
				[ -n "$DRY_RUN" ] || [ -r "$f" ] || \
					FIT_MISSING="$FIT_MISSING $f"
			done
			if [ -z "$FIT_MISSING" ]; then
				run_command "$RK_SCRIPTS_DIR/mk-fitimage.sh" ...
			else
				warning "Skipping FIT for $tree: missing$FIT_MISSING"
			fi
```

以前只检查 `resource.img`，所以缺 dtb/Image 时会直接死在 `mkimage`（exit 255）。
现在任何一项缺失都只 warning，`kernel-all` 能把四棵树全部走完。

### 经验

per-tree 覆盖机制里，**凡是 `.rk-kernel.conf` 可能写到的变量，都必须进「保存 → 复位 → 还原」清单**。
`RK_KERNEL_DTS` / `RK_KERNEL_DTB` / `RK_KERNEL_IMG` 在 `Config.in.kernel` 里是
由 `DTS_DIR` + `DTS_NAME` 推导出来的，很容易误以为「改了 NAME 就够了」，
但树配置里会显式赋值，不复位就会串到下一棵树。

---

## 10. rootfs 阶段失败：libsanitizer 找不到 `linux/scc.h`

### 现象

`kernel-all`（四棵树）已经全部通过，轮到 rootfs / buildroot 阶段时挂在**交叉工具链**上：

```
../../../../libsanitizer/sanitizer_common/sanitizer_platform_limits_posix.cpp:154:10:
  fatal error: linux/scc.h: No such file or directory
make[5]: *** [Makefile:616: sanitizer_platform_limits_posix.lo] Error 1
make[2]: *** [Makefile:13136: all-target-libsanitizer] Error 2
make: *** [package/pkg-generic.mk:315: .../host-gcc-final-12.4.0/.stamp_built] Error 2
ERROR: Running .../mk-rootfs.sh - build_buildroot failed!
```

完整日志：`output/sessions/<时间戳>/br-rockchip_rk3568_*.log`。
（日志里 `cc1: error: no include path in which to search for stdc-predef.h` 是
host-gcc-initial 阶段 glibc 头还没装好时的正常噪声，不是失败原因。）

### 根因链

1. `output/.kernel` = `7.3.8`，`kernel` 符号链接指向 `kernel-7.3.8`。
2. buildroot 用的是 `BR2_KERNEL_HEADERS_AS_KERNEL=y`，即**工具链头文件直接取自当前活动内核树**
   （`build/linux-headers-custom`）。
3. 主线 7.3.8 的 `include/uapi/linux/scc.h` **已经被删除**（AX.25 SCC 驱动连同 uapi 头在上游被移除；
   `kernel-5.10/include/uapi/linux/scc.h` 还在）。
4. GCC 12.4.0 的 libsanitizer 无条件 `#include <linux/scc.h>`，并用
   `struct scc_modem` / `struct scc_stat` 计算大小 → fatal error。

已逐个核对：libsanitizer 该文件引用的 22 个 `linux/*.h` 里，**只有 `scc.h` 在 7.3.8 中缺失**，
其余（`if_eql.h` / `mroute6.h` / `serial.h` / `soundcard.h` / `sysctl.h` …）都在。

### 修改：给 buildroot 的 gcc 12.4.0 加一个补丁

新增 `buildroot/package/gcc/12.4.0/0007-libsanitizer-do-not-require-linux-scc.h.patch`
（buildroot 通过 `HOST_GCC_APPLY_PATCHES` 以 `patch -p1` 应用 `package/gcc/12.4.0/*.patch`）：

```c
-#include <linux/scc.h>
+#if __has_include(<linux/scc.h>)
+# include <linux/scc.h>
+# define SANITIZER_HAVE_LINUX_SCC_H 1
+#endif
```

```c
+#ifdef SANITIZER_HAVE_LINUX_SCC_H
   unsigned struct_scc_modem_sz = sizeof(struct scc_modem);
   unsigned struct_scc_stat_sz = sizeof(struct scc_stat);
+#else
+  unsigned struct_scc_modem_sz = 0;
+  unsigned struct_scc_stat_sz = 0;
+#endif
```

**为什么不是直接删掉**：头文件 `sanitizer_platform_limits_posix.h` 里仍然
`extern unsigned struct_scc_modem_sz; struct_scc_stat_sz;`，只删定义会留下未定义符号，
所以头缺失时把两个值定义成 `0` 保底。补丁已用 `patch -p1 --dry-run` 验证可干净应用。

同时把**当前已解压的构建目录源码**也同步改成了同样内容
（`buildroot/output/rockchip_rk3568/build/host-gcc-final-12.4.0/libsanitizer/...`），
所以不用重新解压/重编整个 gcc，直接续编即可。

### 续编时的注意事项

- **直接重跑 `./build.sh all` 即可**，buildroot 会在现有构建目录里继续编 libsanitizer。
- **不要只删 `.stamp_patched`**：buildroot 的 `apply-patches.sh` 会在
  `.applied_patches_list` 里查重，只删 stamp 会导致 0001~0006 报
  `Error: duplicate filename` 而失败。要干净重打补丁就整个删掉
  `buildroot/output/rockchip_rk3568/build/host-gcc-final-12.4.0`（代价是 gcc 全量重编）。

### 另一条路（如果你想让 rootfs 继续基于 5.10）

头文件来自哪棵树取决于 `kernel` 符号链接。切回 5.10 就不会有这个问题：

```bash
./build.sh kernel-5.10        # init_hook 会把 kernel 符号链接切回 kernel-5.10
```

补丁是**通用**的（`__has_include`），留着无害，切不切都能编过。

---

## 11. busybox 1.36.1 的 `tc` 挂在被删除的 CBQ uapi 上

### 现象

gcc-final 补丁生效后工具链编过了，轮到 busybox：

```
>>> busybox 1.36.1 Building
networking/tc.c:236:27: error: 'TCA_CBQ_MAX' undeclared (first use in this function); did you mean 'TCA_CBS_MAX'?
networking/tc.c:256:61: error: invalid application of 'sizeof' to incomplete type 'struct tc_cbq_lssopt'
... 'TCA_CBQ_WRROPT' / 'TCA_CBQ_FOPT' / 'TCA_CBQ_OVL_STRATEGY' / 'TCF_CBQ_LSS_*' / 'TC_CBQ_MAXPRIO' undeclared
make[2]: *** [scripts/Makefile.build:197: networking/tc.o] Error 1
make: *** [package/pkg-generic.mk:315: .../busybox-1.36.1/.stamp_built] Error 2
```

### 根因（和第 10 节同一类）

内核上游删除了 `sch_cbq` 队列规则及其 uapi 定义
（`include/uapi/linux/pkt_sched.h` 里的 `TCA_CBQ_*`、`struct tc_cbq_lssopt/wrropt/fopt/ovl`、
`TCF_CBQ_LSS_*`、`TC_CBQ_MAXPRIO`）。

已核实：`kernel-7.3.8/include/uapi/linux/pkt_sched.h` 里 **0 处** `TCA_CBQ`，
而 `kernel-5.10` 里还有 10 处。工具链头文件取自 7.3.8（见第 10 节），
所以 busybox 的 `tc` applet 编不过。

### 修改：新增 busybox 补丁

`buildroot/package/busybox/0013-tc-do-not-require-removed-CBQ-uapi.patch`
（busybox 包已有 0001~0012，顺延到 0013）：

```c
+#ifdef TCA_CBQ_MAX
 static void print_rate(char *buf, int len, uint32_t rate)
 { ... }
+#endif /* TCA_CBQ_MAX */
```

```c
+#ifdef TCA_CBQ_MAX
 static int cbq_print_opt(struct rtattr *opt)
 { ... }
+#else
+/* CBQ is gone from the kernel uapi headers: tc cannot decode its options. */
+static int cbq_print_opt(struct rtattr *opt UNUSED_PARAM)
+{
+	return 0;
+}
+#endif /* TCA_CBQ_MAX */
```

要点：

- 用 `#ifdef TCA_CBQ_MAX` 而不是删代码 —— 切回 5.10 头文件时 CBQ 打印功能仍然可用。
- `print_rate()` 只被 `cbq_print_opt()` 调用，一起放进 `#ifdef`，否则会变成
  unused static function 告警。
- 头文件里没有别的地方引用 CBQ；`print_qdisc()` / `print_class()` 里的
  `"pfifo_fast\0""cbq\0"` 只是字符串表，保留不动，调用到的是 no-op 版本。
- 补丁已用 `patch -g0 -p1 -E --no-backup-if-mismatch -t -N` 实际应用验证，
  结果与预期版本逐字节一致。

同样**已把现有构建目录的源码同步改好**
（`buildroot/output/rockchip_rk3568/build/busybox-1.36.1/networking/tc.c`），
直接 `./build.sh all` 续编即可，不用重解压。

### 规律（后面大概率还会遇到）

只要工具链头文件来自 7.3.8 这类新内核，**凡是用了「上游已从 uapi 删除的符号」的包都会炸**。
目前已处理：`linux/scc.h`（gcc libsanitizer）、CBQ（busybox tc）。
后续如果再报 `xxx undeclared` / `incomplete type`，基本都是同一类，按同样思路加包内补丁即可。

---

## 12. strace 6.2 挂在被删除的 `BTRFS_EXTENT_REF_V0_KEY`

### 现象

busybox 补丁生效后继续往前，轮到 strace：

```
xlat/btrfs_key_types.h:167:37: error: 'BTRFS_EXTENT_REF_V0_KEY' undeclared here (not in a function)
xlat/btrfs_key_types.h:167:15: error: expression in static assertion is not an integer
make[4]: *** [Makefile:4681: libstrace_a-btrfs.o] Error 1
make: *** [package/pkg-generic.mk:315: .../strace-6.2/.stamp_built] Error 2
```

### 根因

`src/btrfs.c` 包含 `<linux/btrfs_tree.h>`。7.3.8 的该头文件里，
`BTRFS_EXTENT_REF_V0_KEY` **只以注释形式保留**：

```c
 * #define BTRFS_EXTENT_REF_V0_KEY	180
```

而 strace 的 `src/xlat/btrfs_key_types.h`（由 `btrfs_key_types.in` 生成、随包发布）
仍然用它做 `static_assert` 排序校验和 xlat 表项。

已逐个核对：strace 用到的所有 `BTRFS_*_KEY` 里，**只有这一个**在新头文件里没有定义
（`BTRFS_UUID_KEY*` 只是注释里的前缀，实际的 `BTRFS_UUID_KEY_SUBVOL` /
`BTRFS_UUID_KEY_RECEIVED_SUBVOL` 都在）。

### 修改：新增 strace 补丁

`buildroot/package/strace/0001-btrfs-provide-BTRFS_EXTENT_REF_V0_KEY.patch`
（该包原先没有任何补丁，从 0001 开始）：

```c
 #include <linux/btrfs_tree.h>

+#ifndef BTRFS_EXTENT_REF_V0_KEY
+/*
+ * BTRFS_EXTENT_REF_V0_KEY has been dropped from the kernel uapi headers
+ * (linux/btrfs_tree.h only keeps it as a comment), but the generated
+ * xlat/btrfs_key_types.h still uses it.  Keep the historical value so the
+ * xlat table and its ordering static asserts still build.
+ */
+# define BTRFS_EXTENT_REF_V0_KEY 180
+#endif
```

取值 180 正好落在 `BTRFS_EXTENT_DATA_REF_KEY`(178) 与
`BTRFS_SHARED_BLOCK_REF_KEY`(182) 之间，xlat 的「必须递增」静态断言能通过。
同样已把现有构建目录源码同步改好，可直接续编。

---

## 13. 改动落盘清单（`cleanall` / 全量重编后是否仍然生效）

所有改动都落在**源码树 / package 目录**里，不依赖 `output/` 或 `buildroot/output/` 下的中间产物：

| 类型 | 路径 | cleanall 后 |
|---|---|---|
| SDK 脚本 | `device/rockchip/common/scripts/mk-kernel.sh`（第 8、9 节的 6 处修改） | ✅ 保留 |
| SDK 脚本 | `device/rockchip/common/scripts/build.sh`（Python3 / 宿主工具链） | ✅ 保留 |
| 内核树 | `kernel-7.3.8/.rk-kernel.conf`、`arch/arm64/configs/rk3568_minimal_defconfig` | ✅ 保留 |
| 内核树 | `kernel-7.3.8/scripts/{mkimg,resource_tool.c,bmpconvert}`、`logo*.bmp`、`arch/arm64/Makefile` 的 `%.img`、`scripts/Makefile` | ✅ 保留 |
| buildroot 补丁 | `package/gcc/12.4.0/0007-libsanitizer-do-not-require-linux-scc.h.patch` | ✅ 重新解压时自动应用 |
| buildroot 补丁 | `package/busybox/0013-tc-do-not-require-removed-CBQ-uapi.patch` | ✅ 同上 |
| buildroot 补丁 | `package/strace/0001-btrfs-provide-BTRFS_EXTENT_REF_V0_KEY.patch`、`package/strace/0002-io_uring-cope-with-uapi-drift.patch`、`package/strace/0003-ptp-do-not-hardcode-shrunken-rsv-sizes.patch` | ✅ 同上 |
| buildroot 包 | `package/perl/perl.mk`、`package/e2fsprogs/e2fsprogs.mk` 等 GCC 15 兼容修复 | ✅ 保留 |
| 打包清单 | `device/rockchip/.chips/rk3566_rk3568/package-file`（`rootfs.img`） | ✅ 保留 |
| defconfig | WiFi/BT 关闭（`ztl_rk3568_ubuntu_defconfig` 等） | ✅ 保留 |

### ⚠️ 唯一「非永久」的部分

`buildroot/output/rockchip_rk3568/build/**` 里我**手工同步**的源码修改
（gcc 的 `sanitizer_platform_limits_posix.cpp`、busybox 的 `networking/tc.c`、
strace 的 `src/btrfs.c`、`src/io_uring.c`）**不是永久的**——但它们只是补丁的「副本」：

- 现存构建目录已有 `.stamp_patched`，buildroot **不会**再打一遍补丁，
  所以当前这棵构建树是靠这些手工改动在跑；
- 一旦构建目录被整个删掉（真正的 clean / 换 output 目录），buildroot 会
  **重新解压并自动应用上面三个 `.patch`**，效果完全一致（三个补丁都已用
  `patch -p1` 实际应用验证过）。

### 关于四棵内核树

`kernel-all` 的行为完全由 `mk-kernel.sh` + `output/.kernel` + `kernel` 符号链接决定：

- `kernel` 必须是**符号链接**（当前指向 `kernel-7.3.8`），四棵树都是 `kernel-<name>` 真实目录；
- `kernel-all` 不走 `init_hook()`，所以**不会**改符号链接，也**不依赖** `output/.kernel`；
- 每棵树用「全局配置 + `<tree>/.rk-kernel.conf`」决定 defconfig/dts，
  5.10 三棵不需要自己的 `.rk-kernel.conf`。

---

## 14. strace 6.2：`io_uring.c` 与内核 uapi 漂移

### 现象

`0001-btrfs-…` 补丁生效后，strace 继续往前编，挂在 `io_uring.o`：

```
io_uring.c:585:16: error: 'struct io_uring_buf_reg' has no member named 'pad'
io_uring.c:571:9:  error: static assertion failed: "Unexpected size of arg.resv(sizeof(uint64_t) * 3 expected)"
error: 'const struct io_sqring_offsets' has no member named 'resv2'; did you mean 'resv1'?
error: 'const struct io_cqring_offsets' has no member named 'resv2'; did you mean 'resv1'?
make[4]: *** [Makefile:5647: libstrace_a-io_uring.o] Error 1
```

### 根因

**strace 6.2 是按「中间版本」的 io_uring uapi 写的，对 5.10 和 7.3.8 两边都编不过。**
实测三处差异（`include/uapi/linux/io_uring.h`）：

| 项 | 5.10 | strace 6.2 假设 | 7.3.8 |
|---|---|---|---|
| `io_sqring_offsets` / `io_cqring_offsets` 尾字段 | `__u64 resv2` | `resv2` ✅ | `__u64 user_addr`（随 `IORING_REGISTER_RING_FDS` 改名） |
| `io_uring_buf_reg` | **不存在** | `pad` + `__u64 resv[3]` | `flags` + `min_left` + `__u32 resv[5]`（总长仍 40 字节） |
| `IORING_REGISTER_[UN]REGISTER_RING_FDS` / `[UN]REGISTER_PBUF_RING` | **不存在** | 使用中 | 存在（20/21/22/23） |

所以这不是「7.3.8 删了符号」，而是**两边都和 strace 的假设不一致**——
之前能编过只是因为 strace 从没被完整编到这一步。

注意日志里 `175:15 error: expression in static assertion is not an integer`
（`BTRFS_SHARED_BLOCK_REF_KEY`）和 `io_sqring_offsets.resv2` 是**同一条链**：
xlat 表用 `#define XLAT_PREV_VAL (上一个 key)` 做递增断言，前一个字段没定义，
后面所有断言都跟着失效。`BTRFS_SHARED_BLOCK_REF_KEY` 本身在头里是有的（182）。

### 改动

新增 `buildroot/package/strace/0002-io_uring-cope-with-uapi-drift.patch`，
全部用 uapi 自带的 **`#define` 宏**做条件编译，**两边都能编**：

1. `print_io_sqring_offsets()` / `print_io_cqring_offsets()`：
   ```c
   #ifdef IORING_FEAT_REG_REG_RING
   	if (p->user_addr) { ... PRINT_FIELD_X(*p, user_addr); }
   #else
   	if (p->resv2)     { ... PRINT_FIELD_X(*p, resv2); }
   #endif
   ```
2. `print_io_uring_buf_reg()` 整函数 + 调用它的 `case`：
   用 `#ifdef IORING_OFF_PBUF_RING` 包住（5.10 头里根本没这个结构体）。
   函数体改成**布局无关**：只打印两种布局都有的字段
   （`ring_addr` / `ring_entries` / `bgid` / `resv` 数组），
   `CHECK_TYPE_SIZE(arg, 40)` 两种布局都成立（8+4+2+2+4+20 = 8+4+2+2+24 = 40）。
3. `print_ringfd_register_array_member()` / `print_io_uring_ringfds_register()` /
   `print_ringfd_unregister_array_member()` / `print_io_uring_ringfds_unregister()`
   以及对应的 `case`：整体用 `#ifdef IORING_FEAT_REG_REG_RING` 包住。
   注意**函数和 `case` 必须一起包**——只包 `case` 会留下 unused static function，
   而 strace 是 `-Wall -Wextra -Werror`。

### ⚠️ 踩坑：不能用 enum 常量做 `#ifdef`

第一版补丁用的是 `IORING_REGISTER_RING_FDS` / `IORING_REGISTER_PBUF_RING` /
`IORING_REGISTER_PBUF_STATUS` 做判别，**这是错的**——它们在头文件里是
**enum 常量**（`enum { ... IORING_REGISTER_RING_FDS = 20, ... }`），
不是 `#define`，预处理器根本看不到，`#ifdef` 恒为假，于是全部走 `#else` 分支。

表现很有迷惑性：`pad` / `buf_reg` 报错消失了（外层 guard 假 → 整个函数和 `case`
被排除），但 `resv2` 报错还在（`#else` 分支被编译）。只剩两条：

```
error: 'const struct io_sqring_offsets'  has no member named 'resv2'
error: 'const struct io_cqring_offsets' has no member named 'resv2'
```

改用的判别宏（实测确认为真 `#define`，7.3.8 有 / 5.10 无）：

| 宏 | 7.3.8 | 5.10 | 用途 |
|---|---|---|---|
| `IORING_FEAT_REG_REG_RING` `(1U << 13)` | ✅ | ❌ | registered ring FDs（`resv2` → `user_addr`） |
| `IORING_OFF_PBUF_RING` `0x80000000ULL` | ✅ | ❌ | provided buffer ring（`struct io_uring_buf_reg` 存在） |

两者都已在**实际编译用的 sysroot 头**里复核：
`buildroot/output/rockchip_rk3568/host/aarch64-buildroot-linux-gnu/sysroot/usr/include/linux/io_uring.h`
第 554 / 643 行。

`io_uring_buf_reg` 的新旧布局之间**没有**可用的预处理判别宏，
所以第 2 点选择"只打公共字段"，放弃打印 `pad` / `flags` / `min_left`，
换取不依赖内核版本号（避免 `LINUX_VERSION_CODE` 猜错版本）。

### 验证

补丁用 buildroot 同款参数（`patch -g0 -p1 -E --no-backup-if-mismatch -t -N`）
在**原始 tarball 解压的干净源码**上实际应用，结果与预期版本逐字节一致；
并已同步到现有构建目录
`buildroot/output/rockchip_rk3568/build/strace-6.2/src/io_uring.c`，**不用重解压**。
同步后残留的 `p->resv2` 只出现在 `#else` 分支内，7.3.8 下不参与编译
（`op->resv2` 是 `io_uring_probe_op`，两棵树都有，不受影响）。


## 15. strace `ptp.c`：rsv[] 数组在新 uapi 里变短

### 现象

`io_uring.o` 编过后，strace 继续往前编，挂在 `ptp.o`：

```
ptp.c:81:  static assertion failed: "Unexpected size of caps.rsv
                               (sizeof(unsigned int) * 12 expected)"
ptp.c:304: static assertion failed: "Unexpected size of sysoff.rsv
                               (sizeof(unsigned int) * 3 expected)"
make[4]: *** [Makefile:6991: libstrace_a-ptp.o] Error 1
```

### 根因

两个结构体在新头文件里各多了一个成员，**从尾部 `rsv[]` 里扣掉一个元素**：

| 结构体 | 5.10 | 7.3.8 |
|---|---|---|
| `ptp_clock_caps` | 无 `max_phase_adj`，`rsv[12]` | 新增 `int max_phase_adj`，`rsv[11]` |
| `ptp_sys_offset_extended` | `rsv[3]` | 在 `rsv[]` **前面**新增 `__kernel_clockid_t clockid`，`rsv[2]` |

关键点：**两个结构体的总大小都没变**（80 / 1216 字节），
所以 `CHECK_IOCTL_SIZE()` 全部通过，只有硬编码的 `rsv[]` 长度断言炸了。

7.3.8 头文件里对此有明确说明（`ptp_clock.h`）：

```
 * Starting from kernel 6.12 and onwards, the first word of the reserved-field
 * is used for @clockid. That's backward compatible since previous kernel
 * expect all three reserved words (@rsv[3]) to be 0 while the clockid (first
 * word in the new structure) for CLOCK_REALTIME is '0'.
```

### 改动

新增 `buildroot/package/strace/0003-ptp-do-not-hardcode-shrunken-rsv-sizes.patch`。

**不硬编码 `rsv[]` 长度，改断言布局不变量**（用 strace 自带的 `offsetofend()`）：

```c
/* ptp_clock_caps：rsv[] 必须是最后一个成员 */
static_assert(offsetofend(struct ptp_clock_caps, rsv)
	      == sizeof(struct ptp_clock_caps), "...");

/* ptp_sys_offset_extended：rsv[] 必须正好结束在 ts[] 开始处 */
static_assert(offsetofend(struct ptp_sys_offset_extended, rsv)
	      == offsetof(struct ptp_sys_offset_extended, ts), "...");
```

为什么不用 `#ifdef` 判别宏：这次**故意避开**了判别宏（io_uring 那处的教训是
enum 常量不能做 `#ifdef`），而且这里根本不需要——`rsv[]` 的长度本来就是
"总大小不变前提下被新字段挤掉一格"，用不变量断言既不依赖版本判别，
又比原来只查一个魔数更能守住布局。

### 只改了两处

`ptp.c` 里共 7 处 `CHECK_TYPE_SIZE(*.rsv, …)`，逐个核对两棵树后确认
**只有 `caps.rsv` 和 `ptp_sys_offset_extended` 的 `sysoff.rsv` 不一致**，
其余 5 处两棵树完全相同，**未改动**：

| 断言 | 5.10 | 7.3.8 | 处理 |
|---|---|---|---|
| `caps.rsv` × 12 | `rsv[12]` | `rsv[11]` | **改为不变量断言** |
| `sysoff.rsv` × 3（extended） | `rsv[3]` | `rsv[2]` | **改为不变量断言** |
| `sysoff.rsv` × 3（`ptp_sys_offset`） | `rsv[3]` | `rsv[3]` | 未改 |
| `sysoff.rsv` × 4（precise） | `rsv[4]` | `rsv[4]` | 未改 |
| `extts.rsv` × 2 | `rsv[2]` | `rsv[2]` | 未改 |
| `perout.rsv` × 4 | `rsv[4]` | `rsv[4]` | 未改 |
| `pinfunc.rsv` × 5 | `rsv[5]` | `rsv[5]` | 未改 |

### 验证

1. 补丁在**原始 tarball 解压的干净源码**上用 buildroot 同款参数
   （`patch -g0 -p1 -E --no-backup-if-mismatch -t -N`）应用，exit 0，
   结果与预期版本逐字节一致。
2. 用最小复现分别按 5.10 / 7.3.8 两种布局编译验证：
   **新断言在两棵树都成立**，而**旧断言在 7.3.8 布局下正好失败 2 处**——
   与实际报错完全吻合，说明补丁精准覆盖了问题且没有多改。
3. 已同步到 `buildroot/output/rockchip_rk3568/build/strace-6.2/src/ptp.c`，**不用重解压**。

### 续编

```bash
cd ~/ztl && ./build.sh all
```





## 16. strace `rtnl_nh.c`：`nexthop_grp` 字段改名（resvd1 → weight_high）

### 报错

```
rtnl_nh.c:33:37: error: 'struct nexthop_grp' has no member named 'resvd1';
                  did you mean 'resvd2'?
make[4]: *** [Makefile:7341: libstrace_a-rtnl_nh.o] Error 1
```

### 原因

加权下一跳组（RFC 8668）进入主线后，`struct nexthop_grp` 的第二个字节
被**改名**，结构体布局本身没变（仍是 8 字节）：

| 偏移 | 5.10 | 7.3.8 |
|---|---|---|
| 0 | `__u32 id` | `__u32 id` |
| 4 | `__u8 weight` | `__u8 weight` |
| 5 | `__u8 resvd1` | `__u8 weight_high` |
| 6 | `__u16 resvd2` | `__u16 resvd2` |

7.3.8 还在头文件里加了 `nexthop_grp_weight()` 内联函数，把
`weight_high << 8 | weight` 还原成 16 位权重。strace 6.2 只认 `resvd1`，
于是 `print_nh_grp()` 里的 `grp->resvd1` / `PRINT_FIELD_X(*grp, resvd1)`
直接编译失败。

### 处理：新增永久补丁

`buildroot/package/strace/0004-rtnl_nh-cope-with-nexthop-grp-uapi-drift.patch`

1. 在 `rtnl_nh.c` 里加一个本地镜像结构 `struct nexthop_grp_compat`
   （`id` / `weight` / `weight_high` / `resvd2`）；
2. 用 5 条 `static_assert` 钉住它与 uapi 结构的关系：
   - `sizeof` 相等；
   - `id`、`weight`、`resvd2` 的 `offsetof` 相等；
   - `weight_high` 恰好等于 `offsetof(weight) + 1`；
3. `print_nh_grp()` 改用镜像结构打印第二个字节（仍是非零才打印）。

**为什么不用 `#ifdef` 判别版本**：结构体成员是否存在，预处理器无从检测
（`resvd1`/`weight_high` 都不是宏，`__has_include` 也无能为力）。按
offset 走镜像结构对两套头文件都成立，而断言保证一旦布局真的变了，
编译期立刻炸掉，不会静默读错字节。

### 顺带确认：不需要再改的地方

7.3.8 新增了 `NHA_OP_FLAGS`、`NHA_GROUP_STATS`、`NHA_HW_STATS_ENABLE`、
`NHA_HW_STATS_USED`、`NHA_DST_PORT` 等属性。已核对 `nlattr.c` 的
`decode_nlattr_with_data()`：它对 `idx >= size` 有边界保护，超出的属性
只会退回十六进制原始打印（`NHA_???`），**不会越界、也不会编译失败**，
所以 `nhmsg_nla_decoders[]` 保持原样即可。

### 验证

1. 补丁在干净源码上 `patch -p1` 应用成功（exit 0）；
2. 应用结果与已同步到
   `buildroot/output/rockchip_rk3568/build/strace-6.2/src/rtnl_nh.c`
   的文件**逐字节一致**，无需重解压。

### 续编

```bash
cd ~/ztl && ./build.sh all
```

> 若要确认"清空后仍生效"，请整目录删除
> `buildroot/output/rockchip_rk3568/build/strace-6.2` 再构建，
> 不要只删 `.stamp_patched`。
## 17. strace `tee.c`：兜底定义与 uapi 撞车（重复定义）

### 报错

```
tee.c:12:8: error: redefinition of 'struct tee_ioctl_shm_register_fd_data'
tee.c:21: error: "TEE_IOC_SHM_REGISTER_FD" redefined [-Werror]
cc1: all warnings being treated as errors
```

### 原因

`struct tee_ioctl_shm_register_fd_data` 和 `TEE_IOC_SHM_REGISTER_FD`
早先只在驱动里，**5.10 的 uapi 里没有**，所以 strace 6.2 在 `tee.c` 里
自带了一份兜底定义（注释就写着 `/* Not in UAPI.  */`）。

7.3.8 已经把它们收进 `include/uapi/linux/tee.h`（第 416 / 433 行），
于是 strace 的本地定义变成重复定义；结构体重复是硬错误，宏重复在
`-Werror` 下同样致命。

### 处理：新增永久补丁

`buildroot/package/strace/0005-tee-do-not-redefine-shm-register-fd.patch`

用 `#ifndef TEE_IOC_SHM_REGISTER_FD` 把本地兜底定义包起来，头文件有就用头文件的。

### 注意：两份定义并不等价

| | strace 兜底 | 7.3.8 uapi |
|---|---|---|
| 字段 | `fd` `size` `flags` `_pad1[4]` `id` `_pad2[4]` | `fd` `size` `flags` `id` |
| 大小 | 32 字节 | 24 字节 |
| ioctl 号 | `_IOWR(0xa4, 8, 32字节)` | `_IOWR(0xa4, 8, 24字节)` |

**ioctl 命令号里编码了结构体大小**，所以两份定义算出来的命令号不同。
7.3.8 内核按 uapi 的 24 字节收发，用头文件里的定义才能正确匹配并解码；
继续用 32 字节的兜底版会匹配不上（落到 `default:` 分支）。
`tee.c` 里只用到 `fd` / `size` / `flags` / `id` 四个字段，
**没有任何地方引用 `_pad1`/`_pad2`，也没有 `CHECK_IOCTL_SIZE`**，
所以切换到 uapi 定义不会连带出问题。

### 顺带确认

全仓扫描 `Not in UAPI` 只有 `tee.c:11` 这一处兜底定义，不存在同类隐患。

### 验证

补丁在干净源码上 `patch -p1` 应用成功（exit 0），结果与已同步到
`buildroot/output/rockchip_rk3568/build/strace-6.2/src/tee.c` 的文件逐字节一致。

### 续编

```bash
cd ~/ztl && ./build.sh all
```
## 18. `package.sh`：把编译产物一起归档

### 先分清"谁在打包"

| 层 | 脚本 | 作用 |
|---|---|---|
| 外壳 | `package.sh` | 切活动树 → `./build.sh all` → 必要时补 `updateimg` → 收集归档 |
| 固件 | `device/rockchip/common/scripts/mk-firmware.sh` | 把各分区镜像链到 `output/firmware/`，`RK_UPDATE` 非空时调 `mk-updateimg.sh` |
| 打包 | `device/rockchip/common/scripts/mk-updateimg.sh` | `afptool -pack ./ update.raw.img` + `rkImageMaker -RK3568 MiniLoaderAll.bin update.raw.img update.img` |

### update.img 装不下什么

`update.img` 只装 `output/firmware/` 下、`package-file` 列出的项：
`MiniLoaderAll.bin`、`uboot.img`、`misc.img`、`boot.img`、`recovery.img`、
`oem.img`、`userdata.img`、`rootfs.img`。

也就是**只有活动内核树的 boot.img + buildroot 的 rootfs.img 会进 update.img**；
四棵树各自的 `Image` / `dtb` / `boot.img` / `resource.img`、内核模块目录
（`output/kernel-modules-*`）都不会进。

### 新增：第 5 步"收集产物并归档"

`package.sh` 末尾新增归档步骤，产物收进 `output/package-<时间戳>/` 并打成同名
`tar.gz`：

```
output/package-20261215-183604/
├── MANIFEST.txt                 # 时间、活动树、每个文件的字节数 + sha256
├── firmware/                    # output/firmware/* （符号链接用 -L 解引用）+ update.img
├── kernel/<kernel-树>/
│   ├── boot.img  resource.img  System.map  .config
│   ├── Image                    # arch/arm64/boot/Image
│   └── dts/*.dtb                # arch/arm64/boot/dts/rockchip/*.dtb
└── modules/kernel-modules-*/    # 可用 -m 跳过
```

新增参数：

| 参数 | 作用 |
|---|---|
| `-a` | 只收集归档现有产物，不构建、不重新打包 update.img |
| `-m` | 归档时跳过内核模块目录（体积大） |

原有 `-k` / `-s` / `-n` / `-h` 不变。

### 行为细节

- 固件目录里多为符号链接，归档用 `cp -L` 解引用，**包里是真实文件**；
- 某棵树缺 `resource.img` / `System.map` / `.config` 时只收存在的，不会中断；
- 没有任何产物可收的内核树目录会被 `rmdir` 掉，不留空壳；
- `MANIFEST.txt` 先写临时文件再移入，**不会把自己算进清单**；
- **没有 update.img 时仍然会归档**（便于排查），最后以 `exit 1` 结束并提示
  "本次归档不含可烧录的 update.img"；
- 汇总里的固件大小改用 `du -hL`，避免符号链接显示成 0。

### 验证

用模拟 SDK 目录实跑三种路径均符合预期：

1. `-a`：软链解引用正确（8 字节真实内容）、缺文件的树正常收录、清单不含自身、tar 内容完整；
2. `-a -m`：不含模块目录，且不留空的 `modules/`；
3. 缺 `update.img`：仍产出归档并 `exit 1` 提示。

脚本已同步到 `~/ztl/package.sh`（LF、保留执行位）。
## 19. `repack-dl.sh`：把补丁烘焙进 dl 压缩包

### 背景

第 13～17 节的修复都是 `buildroot/package/**` 下的永久补丁，Buildroot 解压后自动应用。
如果希望**压缩包本身就带修改**（不依赖打补丁这一步），可以用 `~/ztl/repack-dl.sh`
把补丁烘焙进 `buildroot/dl/<pkg>/<压缩包>` 并覆盖原包。

### 处理对象

| 包 | dl 文件 | 校验 | 烘焙的补丁目录 |
|---|---|---|---|
| strace | `dl/strace/strace-6.2.tar.xz` | sha256 | `package/strace`（`0001`～`0005`） |
| busybox | `dl/busybox/busybox-1.36.1.tar.bz2` | sha256 | `package/busybox`（`0001`～`0013`） |
| gcc | `dl/gcc/gcc-12.4.0.tar.xz` | **sha512** | `package/gcc/12.4.0`（`0001`～`0007`） |

补丁目录规则与 Buildroot 完全一致（`package/<pkg>/<版本>` 存在就只用它，
否则用 `package/<pkg>`），应用方式直接调用
`support/scripts/apply-patches.sh <源码目录> <补丁目录> '*.patch' '*.patch.<ARCH>'`。

### 每个包做的事

1. 原压缩包备份到 `buildroot/orig-backup/tarballs/<pkg>/`；
2. **从备份的原始包**解压（绝不用已重打包的 dl 包，避免二次打补丁）；
3. 按 Buildroot 同款方式应用该包全部补丁；
4. 清掉 `.applied_patches_list`、`.git`、`*.rej`、`*.orig` 等打补丁痕迹；
5. 重新打包（压缩格式、顶层目录名不变，`--owner=0 --group=0 --numeric-owner`）；
6. 自检：顶层目录正确、无残留文件；
7. 更新 `package/<pkg>/<pkg>.hash` 中该压缩包那一行；
8. 覆盖 `buildroot/dl/<pkg>/<压缩包>`；
9. 把补丁**移出** `package` 目录到 `buildroot/orig-backup/patches/...`
   （否则 Buildroot 会对已打过的源码重复打补丁）；
10. 删除 `output/*/build/` 下已解压目录，强制重新解压。

失败顺序刻意设计成"先改 .hash → 再覆盖 dl → 最后移补丁"：
中途失败只会是**校验不匹配**这种响亮错误，不会出现"补丁已移走但包还是旧的"静默错编。

### 用法

```bash
./repack-dl.sh              # 交互确认，处理全部三个包
./repack-dl.sh -p strace    # 只处理一个包（可重复 -p）
./repack-dl.sh -n           # dry-run
./repack-dl.sh -y           # 跳过确认
./repack-dl.sh -r           # 从备份还原（压缩包 / 补丁 / .hash 全回原样）
```

### 注意事项

- **gcc 会触发完整重编**（host + target 都要重新解压编译），耗时最长；
  建议先 `-p strace`、`-p busybox` 验证流程，最后再 `-p gcc`；
- 烘焙后 `package/<pkg>` 下不再有补丁文件。**以后要再加新补丁**，
  必须先 `./repack-dl.sh -r` 还原，再把新补丁放回 `package/<pkg>`，再重跑
  （脚本始终从备份的原始包重建，所以不会二次叠加）；
- 其他 gcc 版本目录（8.4.0 / 10.4.0 / 13.3.0 / 14.2.0）不受影响；
- 记录在 `buildroot/orig-backup/MANIFEST.txt`（原包/新包哈希、补丁数、时间）。

### 验证

用模拟 buildroot 实跑（真实 `apply-patches.sh` + 两条链式补丁 + 带 license 行的 `.hash`）：

1. 烘焙后：新包含补丁内容且无 `.applied_patches_list`，`.hash` 与实际文件一致、
   license 行保留，`package/strace` 下补丁已移走，备份齐全，解压目录被删；
2. 重复运行：识别完成标记并跳过；
3. `-r` 还原：dl 包哈希、`.hash`、补丁文件全部回到原样；
4. 还原后再烘焙：流程可重复。

> 本轮 WSL 命令行被安全策略拦截，脚本逻辑是在本地模拟目录验证的，
> 真实 SDK 上尚未执行。

## 20. OpenWrt 支持 RK3568 EVB1 V10

### 现状（改动前）

| 项 | 情况 |
|---|---|
| OpenWrt 树 | `~/ztl/openwrt`，main 分支，kernel 6.18，u-boot 2026.10 |
| 已配置目标 | `rockchip/armv8`，但设备是 `firefly_roc-rk3328-cc`（RK3328） |
| 工具链 | 已编好 `toolchain-aarch64_generic_gcc-15.3.0_musl`，feeds 已装 |
| 产物 | `bin/targets/rockchip/armv8/` 为空，目标侧尚未编出镜像 |
| rockchip target | 原生支持 rk3568，已有 9 个 3568 板型，但**没有** `rk3568-evb1-v10` |
| SDK 集成 | `device/rockchip/common/scripts/` 无任何 openwrt 支持 |

### 改动一：新增设备定义

`openwrt/target/linux/rockchip/image/armv8.mk` 末尾追加：

```make
define Device/rockchip_evb1-v10
  $(Device/rk3568)
  DEVICE_VENDOR := Rockchip
  DEVICE_MODEL := EVB1 V10
  DEVICE_DTS := rk3568-evb1-v10
  UBOOT_DEVICE_NAME := evb1-v10-rk3568
  SUPPORTED_DEVICES := rockchip,rk3568-evb1-v10
endef
TARGET_DEVICES += rockchip_evb1-v10
```

- DTS 用主线自带的 `rk3568-evb1-v10.dts`
  （`model = "Rockchip RK3568 EVB1 DDR4 V10 Board"`，与 SDK 板型一致）；
- `SUPPORTED_DEVICES` 填 DTS 的 `compatible`，sysupgrade 才能正确匹配；
- 设备名 `rockchip_evb1-v10` 决定了默认
  `DEVICE_DTS = rk3568-evb1-v10`、`UBOOT_DEVICE_NAME = evb1-v10-rk3568`，
  这里显式写出来避免以后改名踩坑。

### 改动二：新增 U-Boot 变体

`openwrt/package/boot/uboot-rockchip/Makefile`：

```make
define U-Boot/evb1-v10-rk3568
  $(U-Boot/rk3568/Default)
  NAME:=Rockchip EVB1 V10
  UBOOT_CONFIG:=evb-rk3568
  BUILD_DEVICES:= \
    rockchip_evb1-v10
endef
```

并把 `evb1-v10-rk3568` 加进 `UBOOT_TARGETS`。

要点：

- 变体名必须等于设备里的 `UBOOT_DEVICE_NAME`——镜像阶段按
  `$(STAGING_DIR_IMAGE)/$(UBOOT_DEVICE_NAME)-u-boot-rockchip.bin` 取文件；
- 主线 U-Boot **没有** `evb1-v10-rk3568_defconfig`，但有
  `evb-rk3568_defconfig`，其 `CONFIG_DEFAULT_DEVICE_TREE` 正是
  `rockchip/rk3568-evb1-v10`，所以用 `UBOOT_CONFIG:=evb-rk3568` 覆盖
  （`U-Boot/Init` 先把 `UBOOT_CONFIG` 设成变体名，变体体最后执行，可覆盖）；
- ATF/TPL 沿用 `rk3568/Default`：`rk3568_bl31_v1.45.elf` +
  `rk3568_ddr_1560MHz_v1.23.bin`（来自 `package/boot/rkbin`）。

### 改动三：defconfig

`openwrt/configs/ztl_rk3568_evb1_v10_defconfig`（最小集，只定目标与 rootfs 类型）：

```
CONFIG_TARGET_rockchip=y
CONFIG_TARGET_rockchip_armv8=y
CONFIG_TARGET_rockchip_armv8_DEVICE_rockchip_evb1-v10=y
CONFIG_TARGET_ROOTFS_EXT4FS=y
CONFIG_TARGET_ROOTFS_SQUASHFS=y
```

需要 LuCI 等额外包时，自行 `make menuconfig` 后重跑即可（脚本检测到
`.config` 已是自家板型就会复用，不会覆盖）。

### 改动四：接入 SDK `build.sh`

新增两个文件：

| 文件 | 作用 |
|---|---|
| `device/rockchip/common/scripts/mk-openwrt.sh` | 模块实现（usage / clean / build） |
| `device/rockchip/common/build-hooks/35-openwrt.sh` | 钩子入口，`source` 上面的脚本 |

```bash
./build.sh openwrt                          # 构建并收集产物
RK_OPENWRT_AS_ROOTFS=1 ./build.sh openwrt   # 额外把 OpenWrt rootfs 接到 firmware/rootfs.img
./build.sh clean-openwrt                    # 清理 output/openwrt 与 firmware/openwrt
```

可调环境变量：`RK_OPENWRT_DEFCONFIG`、`RK_OPENWRT_JOBS`、`RK_OPENWRT_VERBOSE=1`。

构建流程：

1. `.config` 已是 `rockchip_evb1-v10` 就复用；否则备份旧 `.config` 后套用 defconfig；
2. `make defconfig` → `make -j$(nproc)`；
3. 产物收集到 `output/openwrt/`，并符号链接到 `output/firmware/openwrt/`：
   - `bin/targets/rockchip/armv8/` 下全部文件（sysupgrade 镜像等）；
   - `evb1-v10-rk3568-u-boot-rockchip.bin`（idbloader + u-boot）；
   - `rootfs.ext4` / `rootfs.squashfs`（KDIR 里的纯 rootfs 分区镜像）；
4. `RK_OPENWRT_AS_ROOTFS=1` 时把 rootfs 镜像链接为 `output/firmware/rootfs.img`。

### 重要提醒

- **OpenWrt 镜像自带 U-Boot 与 6.18 内核**，与 SDK 的 `uboot.img` / `boot.img`
  （5.10 / 7.3.8 内核）**不能混用**。`RK_OPENWRT_AS_ROOTFS=1` 只换 rootfs，
  必须整套换成 OpenWrt 的 U-Boot + 内核才能启动；
- 默认**不**改动 `output/firmware/rootfs.img`，因此不会影响已验证的
  buildroot 链路，`./build.sh all` 行为不变；
- DDR 初始化用的 TPL 是通用 `rk3568_ddr_1560MHz_v1.23.bin`。若上板后
  DDR 起不来，需要换成 rkbin 里对应 EVB1 DDR4 的 blob。

### 未验证项

本轮 WSL 命令行仍被安全策略拦截，**没有实际跑过 `make`**。已完成的是：
文件写入、LF 校验、`bash -n` 语法检查、以及与现有 rk3568 板型/U-Boot 变体
写法逐项对照。另外 `openwrt/dl/linux-6.18.67.tar.xz` 当时仍在下载中
（`.dl` 未完成），首次构建会先补全下载。

## 21. OpenWrt：单独编译 / 单独 clean + 系统交叉工具链

### 单独编译与 all

```bash
./build.sh openwrt               # 全部（tools+toolchain+target+package）并收集产物
./build.sh openwrt-tools         # 只编 host 工具      -> make tools/compile
./build.sh openwrt-toolchain     # 只编工具链          -> make toolchain/compile
./build.sh openwrt-target        # 只编内核与目标镜像  -> make target/compile
./build.sh openwrt-package       # 只编软件包          -> make package/compile
./build.sh openwrt-collect       # 只收集已有产物，不构建
```

### 单独 clean 与 clean all

```bash
./build.sh clean-openwrt             # 全部：make dirclean + 清 SDK 侧产物
./build.sh clean-openwrt-tools       # make tools/clean
./build.sh clean-openwrt-toolchain   # make toolchain/clean
./build.sh clean-openwrt-target      # make target/clean
./build.sh clean-openwrt-package     # make package/clean
./build.sh clean-openwrt-artifacts   # 只清 output/openwrt 与 firmware/openwrt
```

`./build.sh cleanall` 行为不变，仍是整包 clean。

### build.sh 的改动

原 `clean-*` 只认 `mk-<模块>.sh`，无法表达"清理某模块的某个子项"。新增
`resolve_clean_module()`：把 `clean-<模块>-<子项>` 逐级去掉末尾 `-xxx`，
直到匹配到已存在的 `mk-<模块>.sh`，剩余部分作为子项参数传下去；
chip scripts 优先于 common（与原行为一致）。三处接入：

| 位置 | 作用 |
|---|---|
| 选项校验 `clean-*` 分支 | 用解析结果校验模块存在且含 `clean_hook` |
| 主分发 `clean-*` 分支 | `"$CLEAN_SCRIPT" clean $CLEAN_SUB` |
| `usage_clean()` | 读取模块里的 `CLEAN_SUBS=`，把子项也列进 `./build.sh help` |

现有 `clean-kernel`、`clean-rootfs` 等不受影响（子项为空）。

### mk-openwrt.sh 的改动

- `BUILD_CMDS` 扩展为 6 个命令，`build_hook` 按 `$1` 分发；
- `clean_hook [sub]` 支持子项，无参时才是全量；
- 新增 `openwrt_check_toolchain()`：PATH 里没有 `aarch64-linux-gnu-gcc` 就直接报错，
  `RK_OPENWRT_EXTERNAL_TOOLCHAIN=0` 可关闭检查（退回 OpenWrt 自编工具链）。

> **实现注意**：`clean-openwrt-*` 走的是 build.sh **直接执行**脚本的路径，
> 此时 `build-helper` 尚未加载，`notice` / `error` / `run_command` 全部不可用。
> 直接执行分支里补了这三个函数的最小实现，否则任何带 `make` 的 clean 子命令都会
> `command not found`。

### 系统交叉工具链

`openwrt/configs/ztl_rk3568_evb1_v10_defconfig` 新增：

```
CONFIG_EXTERNAL_TOOLCHAIN=y
CONFIG_TARGET_NAME="aarch64-linux-gnu"
CONFIG_TOOLCHAIN_PREFIX="aarch64-linux-gnu-"
CONFIG_TOOLCHAIN_ROOT="/usr"
CONFIG_EXTERNAL_TOOLCHAIN_LIBC_USE_GLIBC=y
CONFIG_TOOLCHAIN_BIN_PATH="./bin"
CONFIG_TOOLCHAIN_INC_PATH="./aarch64-linux-gnu/include"
CONFIG_TOOLCHAIN_LIB_PATH="./aarch64-linux-gnu/lib"
CONFIG_LIBGCC_ROOT_DIR="/usr/aarch64-linux-gnu/lib"
CONFIG_LIBGCC_FILE_SPEC="libgcc_s.so.*"
CONFIG_USE_STRIP=y
```

OpenWrt 不再自己编 binutils/gcc/musl，直接用宿主 `aarch64-linux-gnu-`。
系统工具链是 **glibc**，所以选 `EXTERNAL_TOOLCHAIN_LIBC_USE_GLIBC=y`，
并把 strip 方式改成标准 `strip`（`sstrip` 依赖 musl 的段布局，glibc 下不可用）。

### 已知风险（首次编译重点观察）

1. **glibc ≠ musl**：OpenWrt 大量包按 musl 假设编写，换 glibc 后可能大面积报错；
2. `TOOLCHAIN_LIBC=glibc` 会让 toolchain wrapper 传 `-mglibc`，
   而 aarch64 gcc 不认这个参数，可能需要把该值清空；
3. libgcc / libatomic 路径按 Ubuntu 布局写死，换发行版需要调整。

### 验证情况

本地模拟目录端到端实跑：6 条 clean 路径分发全部正确、非法子项正确报错并 `exit 1`；
`bash -n` 语法检查通过；文件纯 LF、保留执行位。
**未在真实 SDK 上执行过 `make`**（本轮 WSL 命令行仍被安全策略拦截）。

---

## 22. 删除 `openwrt/tools/` 之后的 host 工具兜底（修订）

### 22.1 更正：这些工具其实不来自 `tools/`

之前判断「`usign` / `fwtool` 缺失」是错的。它们由 `package/system/*` 各自
`HostBuild` 产出（`HOST_BUILD_PREFIX:=$(STAGING_DIR_HOST)`），与 `tools/` 无关：

| host 工具 | 来源 |
|---|---|
| `usign` | `package/system/usign` |
| `fwtool` | `package/system/fwtool` |
| `ucert` | `package/system/ucert` |
| `apk` | `package/system/apk`（依赖 `lua/host`） |
| `opkg` | `package/system/opkg`（依赖 `libubox/host`） |
| `iucode_tool` | `package/system/iucode-tool` |

所以 `include/image-commands.mk` 里 `append-metadata` 的「没有 fwtool 就跳过」
只是兜底，正常构建时 fwtool 会被编出来，sysupgrade 元数据照常写入。

### 22.2 真正来自 `tools/`、系统又没有的

| 工具 | 影响 | 处理 |
|---|---|---|
| `libdeflate-gzip` / `libdeflate-gunzip` | `unpack.mk`（**所有 `.tar.gz` 源码**）、`image.mk`、`kernel-defaults.mk`、`rootfs.mk`、`image-commands.mk` | 新增 `scripts/libdeflate-gzip.sh` 兼容层 |
| `make_ext4fs` | ext4 rootfs | defconfig 保持关闭 `CONFIG_TARGET_ROOTFS_EXT4FS` |
| `sstrip`（ELFkickers） | strip 方式 | **不需要装**：defconfig 用 `CONFIG_USE_STRIP=y`，`rules.mk` 走 `$(TARGET_CROSS)strip`；且 Kconfig 里 `USE_SSTRIP` 依赖 `!USE_GLIBC`，本工程走 glibc 本来就选不了。唯一无条件写死它的是 `target/imagebuilder/Makefile:142`（只有 `CONFIG_IB=y` 才构建，当前关闭），已改成 `$(or $(wildcard .../sstrip),$(TARGET_CROSS)strip)` 兜底 |
| `mksquashfs4` / `mksquashfs3-lzma` | squashfs rootfs | 别名到系统 `mksquashfs`（4.7.5，支持 `-nopad -noappend -root-owned -no-xattrs -block-readers -small-readers`） |
| `mklibs` | 仅 `CONFIG_USE_MKLIBS` 打开时 | 保持关闭 |
| `firmware-utils`（trx/mktplinkfw/…） | 仅个别板型 | rockchip armv8 不需要 |

`scripts/libdeflate-gzip.sh` 做的事：libdeflate-gzip 的 CLI
（`-LEVEL -c -d -f -h -k -n -q -S SUF -t -V`）与 GNU gzip 一致，只有压缩级别
支持到 12 而 gzip 最高 9，脚本把 `-10/-11/-12` 降级为 `-9`，其余参数按顺序原样透传
（逐个 `set -- "$@"` 搬运，路径含空格也不会被拆开）。
若 `staging_dir/host/bin/libdeflate-gzip` 里还留着删 tools 之前编出的真二进制，
`system-host-tools` 会优先保留它，不覆盖。

### 22.3 `SYSTEM_HOST_TOOLS` 扩充

`include/prereq-build.mk` 的 `system-host-tools` 现在除了 autotools 系，还覆盖
`gcc g++ cc c++ ld strip objcopy objdump ar ranlib nm make`、
`bash sh find grep egrep xargs install realpath seq stat getopt cp diff patch`、
`tar cpio gzip bzip2 lz4 lz4c xz zstd rsync wget git zip unzip`。
`prereq` 依赖顺序改为 `system-host-tools` 在 `mkhash` 之前，避免 `mkhash` 编译时
`$(STAGING_DIR_HOST)/bin/gcc` 还没链好。

仍然需要手动装的（系统里确实没有）：

```bash
sudo apt install libtool meson autopoint ccache
```

`quilt` / `patchelf` / `u-boot-tools`(mkimage) / `zstd` / `mksquashfs` / `cmake` / `ninja`
本机已装好；`sstrip`（apt 包名是 `elfkickers`）**不用装**，原因见 22.2 表格；
`gnulib-tool` 没有对应的 apt 包，只有个别包用到，缺了会在编到那个包时才报错。
想知道真实缺口，在 WSL 里跑：

```bash
for t in libtool libtoolize meson autopoint ccache gnulib-tool lzma fakeroot \
         pkg-config python3 quilt patchelf mkimage mksquashfs zstd flock; do
  command -v $t >/dev/null || echo "MISSING: $t"
done
```

### 22.4 `-mglibc` 的担心可以撤销

已核对 `aarch64-linux-gnu-gcc-15` 驱动串：`-mglibc` / `-mmusl` / `-mbionic` /
`-muclibc` 都在真实选项表里，`toolchain/wrapper/Makefile` 传的
`-m$(CONFIG_TOOLCHAIN_LIBC)`（= `-mglibc`）是被接受的。

### 22.5 调试串口

不需要额外配置，默认链路已经对上：

- `target/linux/rockchip/image/default.bootscript` 对 `rk3568`：
  `console=ttyS2,1500000 earlycon=uart8250,mmio32,0xfe660000`
- 内核 DTS `rk3568-evb1-v10.dts` 的 `chosen`：`stdout-path = "serial2:1500000n8"`
- `rk3568-evb1-v10.dtb` 主线 6.18 已自带（`arch/arm64/boot/dts/rockchip/Makefile` 里
  已有 `dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3568-evb1-v10.dtb`），无需额外补丁
- U-Boot 用 `evb-rk3568`（`dl/u-boot-2026.10.tar.bz2` 内含 `configs/evb-rk3568_defconfig`）

串口参数：**ttyS2，1500000 8N1**。

### 22.6 当前最硬的两个前置条件

1. **内核源码包没下完**：`dl/` 里只有 `linux-6.18.67.tar.xz.dl`（23 MB 分片）
   和空的 `linux-6.18.67.tar.xz.hash`，没有 `linux-6.18.67.tar.xz`。
   必须先 `make download`（`target/download` 仍在 `DOWNLOAD_DIRS` 里）。
2. **首次构建建议顺序**：

```bash
sudo apt install libtool meson autopoint ccache
cd ~/ztl/openwrt && make download -j4
cd ~/ztl && ./build.sh openwrt
```

`make download` 不会再碰 `tools/`（`DOWNLOAD_DIRS` 已去掉 `tools/download`，
`download` 目标也不再触发 `tools/flock/compile`、`tools/zstd/compile`）。

### 22.7 删掉 `tools/` 之后漏掉的一条规则（已修）

第一次实跑 `./build.sh openwrt` 时，`prereq` 通过、`toolchain/compile` 起来就挂，
最后只报 `make -r world: build failed`。根因是：

```make
# toolchain/Makefile:87
$(curdir)//compile = $(STAGING_DIR)/.prepared $(TOOLCHAIN_DIR)/info.mk
# target/Makefile:22 / package/Makefile:100 同样依赖它
```

`$(STAGING_DIR)/.prepared` 的**生成规则原本在 `tools/Makefile` 里**，
顶层 `include tools/Makefile` 一删，这条规则就没了，三个 Makefile 全部报
`No rule to make target '.../staging_dir/target-aarch64-linux-gnu_glibc/.prepared'`。
旁证：`staging_dir/target-aarch64_generic_musl/.prepared`（旧 musl 配置时代）还在，
新的 glibc staging 里只有 `stamp/.package_cleanup`、`stamp/.target_prereq`，
`build_dir/toolchain-aarch64-linux-gnu/`（wrapper 的构建目录）根本没被创建。

修法是在顶层 `Makefile` 的 `ifndef DUMP_TARGET_DB` 段、`$(BUILD_DIR)/.prepared` 之后补回：

```make
$(STAGING_DIR)/.prepared:
	@mkdir -p $(STAGING_DIR)/stamp
	@touch $@
```

### 22.8 外部工具链指向 `/usr` 的两个坑（`toolchain/wrapper`）

`scripts/ext-toolchain.sh` 的 `probe_cc()` 是这样找编译器的：

```sh
for bin in "bin" "usr/bin" "usr/local/bin"; do
    for cmd in "$TOOLCHAIN/$bin/"*-*cc*; do
        if [ -x "$cmd" ] && [ ! -h "$cmd" ]; then   # 注意：必须是真实文件，不能是符号链接
```

`CONFIG_TOOLCHAIN_ROOT="/usr"` 时命中 `/usr/bin/aarch64-linux-gnu-gcc-15`
（`aarch64-linux-gnu-gcc` 本身是符号链接，会被 `! -h` 跳过），顺序上正好排在
`arm-linux-gnueabihf-*` / `x86_64-linux-gnu-*` 之前，结果是对的。
但两个副作用要知道：

1. `wrap_bins()` 用 `"${CC%-*}-"*` 展开，CC 是 `...-gcc-15` 时只会包住
   `gcc-15 / gcc-ar-15 / gcc-nm-15 / gcc-ranlib-15` 四个，**不会**生成
   `aarch64-linux-gnu-gcc`、`-g++`、`-ld` 这些非带版本号的名字。
2. 更关键：`rules.mk:302` 只把 `TOOLCHAIN_BIN_DIRS`（= `/usr/bin`）加进 `TARGET_PATH`，
   `$(TOOLCHAIN_DIR)/bin`（wrapper 目录）**根本不在 PATH 上**，
   `TARGET_CROSS` 又是裸前缀 `aarch64-linux-gnu-`。所以包实际编译时用的是
   `/usr/bin/aarch64-linux-gnu-gcc` 原生驱动，wrapper 里注入的
   `-idirafter $STAGING_DIR/usr/include -L $STAGING_DIR/usr/lib -Wl,-rpath-link`
   **不会生效**。最小系统一般能过，链接 staging 库的包可能报错。
   真要用上 wrapper，把 `CONFIG_TOOLCHAIN_BIN_PATH` 指向 wrapper 目录的绝对路径即可
   （`$(patsubst ./%,...)` 只改写 `./` 开头的值，绝对路径原样透传）。

另外 `Host/SetToolchainInfo` 在 `/usr/info.mk` 不存在时会把 `GCC_VERSION` 写成
`$(CONFIG_GCC_VERSION)`，而当前是空串，info.mk 里会变成 `GCC_VERSION=`（空的）。

### 22.9 host 工具的**数据目录**也要兜底（`BISON_PKGDATADIR` 等）

`toolchain/compile` 过了之后，`target/linux` 在 kbuild 的 host 工具阶段挂掉，
报的是：

```
  YACC    scripts/kconfig/parser.tab.[ch]
bison: /home/user/ztl/openwrt/staging_dir/host/share/bison/m4sugar/m4sugar.m4: cannot open: No such file or directory
make[7]: *** [scripts/Makefile.host:17: scripts/kconfig/parser.tab.h] Error 1
make[6]: *** [Makefile:755: syncconfig] Error 2
```

**手动跑 `bison -o ... parser.y` 是成功的**（rc=0，bison 3.8.2 / m4 1.4.21），
所以问题不在 bison 本身，而在 `rules.mk` 硬导出的环境变量：

```make
# rules.mk:483-485
export BISON_PKGDATADIR:=$(STAGING_DIR_HOST)/share/bison
export HOST_GNULIB_SRCDIR:=$(STAGING_DIR_HOST)/share/gnulib
export M4:=$(STAGING_DIR_HOST)/bin/m4
```

`BISON_PKGDATADIR` 会**完全覆盖** bison 自己的 `/usr/share/bison` 推导，
而 `staging_dir/host/share/` 下面只有 `man`（`tools/bison` 被删后再没人往里装）。
同样的空路径还有：

| 引用点 | 需要的目录 |
|---|---|
| `rules.mk:483` `BISON_PKGDATADIR` | `share/bison`（`m4sugar/`、`skeletons/`） |
| `rules.mk:484` / `host-build.mk:71` | `share/gnulib` |
| `autotools.mk:49` `-B` | `share/aclocal` |
| `host-build.mk:170` `$(wildcard ...)` | `share/aclocal`、`share/aclocal-*` |

注意 `autoconf` / `libtoolize` / `autopoint` **不受影响**：它们把 `/usr/share/...`
写死在脚本里（`libtoolize:4563` `prefix="/usr"`、`autopoint:30` `prefix="/usr"`），
所以只要 `$(STAGING_DIR_HOST)/bin/` 下有能跑的二进制就行。`gnulib-tool` 会顺着
`$0` 反推 `gnulib_dir`（`gnulib-tool:128-137`），从 `/usr/share/gnulib/gnulib-tool`
链过去是安全的。

修法（**最终采用**：直接改主 Makefile 的环境配置，不建目录视图）：
把三处硬导出改成「staging 里真有才覆盖，否则完全不导出」，让工具走自带的
`/usr/share` 默认路径。

```make
# rules.mk
ifneq ($(wildcard $(STAGING_DIR_HOST)/share/bison/m4sugar),)
  export BISON_PKGDATADIR:=$(STAGING_DIR_HOST)/share/bison
endif
ifneq ($(wildcard $(STAGING_DIR_HOST)/share/gnulib/gnulib-tool),)
  export HOST_GNULIB_SRCDIR:=$(STAGING_DIR_HOST)/share/gnulib
endif
export M4:=$(if $(wildcard $(STAGING_DIR_HOST)/bin/m4),$(STAGING_DIR_HOST)/bin/m4,m4)
```

```make
# include/autotools.mk  (autoreconf 的 -B 就是 --prepend-include)
$(if $(wildcard $(STAGING_DIR_HOST)/share/aclocal),-B $(STAGING_DIR_HOST)/share/aclocal)

# include/host-build.mk  Host/Gnulib/Prepare
$(if $(wildcard $(STAGING_DIR_HOST)/share/gnulib/gnulib-tool),--local-dir=$(STAGING_DIR_HOST)/share/gnulib)
```

**不直接 `ln -s` 目录、也不往 `staging_dir/host/share` 里铺视图的原因**：
两套机制并存会互相干扰 —— 一旦建了目录，`rules.mk` 的条件就重新成立，又会把
`BISON_PKGDATADIR` 指回 staging 路径，等于绕回原点；而铺视图还会让以后 host 包
往 `staging_dir/host/share/xxx` 装文件时把写入落到 `/usr/share` 里。
`prereq-build.mk` 里的 `system-host-share` 因此保留为**空目标**（`@:`），
只为不破坏 `prereq` 的依赖声明。

已用最小 make 用例验证两种情形：staging 有目录 → 导出 staging 路径；
staging 空 → `BISON_PKGDATADIR` / `HOST_GNULIB_SRCDIR` 完全为空、`M4` 退回 `m4`、
`-B` 与 `--local-dir` 正确省略。
另外顺手补了 `gnulib-tool` 的兜底：系统没有 `/usr/bin/gnulib-tool` 时，
在 `system-host-tools` 里链 `/usr/share/gnulib/gnulib-tool`。

### 22.10 `tools/meson` 删除后的 `include/meson.mk` 兜底

**现象**：`toolchain/compile`、`target/linux/compile` 都过了，`package/compile` 第一批
host 包里的 `package/system/apk [host]` 失败：

```
bash: line 1: .../staging_dir/host/lib/meson/openwrt-native.txt.in: No such file or directory
make[2]: *** [Makefile:99: .../build_dir/hostpkg/apk-3.0.10_git20261208/.configured] Error 1
```

**原因**：`include/meson.mk` 依赖两样**只由 `tools/meson` 装出来**的东西：

| 依赖 | 原来源 | 用途 |
| --- | --- | --- |
| `$(STAGING_DIR_HOST)/lib/meson/openwrt-native.txt.in` | `tools/meson/files/` | 生成 host 的 `--native-file` |
| `$(STAGING_DIR_HOST)/lib/meson/openwrt-cross.txt.in` | `tools/meson/files/` | 生成 target 的 `--cross-file` |
| `$(STAGING_DIR_HOST)/bin/meson.py` | `tools/meson` 的 zipapp | `$(PYTHON_BIN) meson.py` 入口 |

`tools/` 删掉后这三样全没了，而 `SYSTEM_HOST_TOOLS` 里虽然链了 `meson`，
但 `meson.mk` 走的是 `bin/meson.py` + `lib/meson/*.txt.in`，两处都对不上。

**修法**（不恢复 `tools/`，继续用系统工具）：

1. 把两个模板随仓库放在 `scripts/meson/`（内容与原 `tools/meson/files/` **逐字节一致**，
   已用 `git show HEAD:tools/meson/files/...` diff 校验）。
2. `include/prereq-build.mk` 的 `system-host-tools` 里补三步：
   - `mkdir -p $(STAGING_DIR_HOST)/lib/meson`，用 `cmp -s` 判断后复制两个模板；
   - `$(STAGING_DIR_HOST)/bin/meson.py` 不存在时软链到系统 `meson`
     （`/usr/bin/meson` 本身就是 python 脚本，`meson.mk` 用 `$(PYTHON_BIN) meson.py`
     调用，软链后等价；系统缺失时打印 `sudo apt install meson` 的明确报错）。

```make
@mkdir -p "$(STAGING_DIR_HOST)/lib/meson"
@for f in openwrt-native.txt.in openwrt-cross.txt.in; do \
	if ! cmp -s "$(SCRIPT_DIR)/meson/$$f" "$(STAGING_DIR_HOST)/lib/meson/$$f"; then \
		cp "$(SCRIPT_DIR)/meson/$$f" "$(STAGING_DIR_HOST)/lib/meson/$$f"; \
	fi; \
done
@if [ ! -e "$(STAGING_DIR_HOST)/bin/meson.py" ]; then \
	msn=$$(command -v meson 2>/dev/null); \
	if [ -n "$$msn" ]; then \
		ln -sf "$$msn" "$(STAGING_DIR_HOST)/bin/meson.py"; \
	else \
		echo "ERROR: 系统没有 meson，而 tools/meson 已删除。"; \
	fi; \
fi
```

**版本与补丁差异（已知，非阻塞）**：

- 系统是 `meson 1.10.1`（`/usr/bin/meson` + `/usr/lib/python3/dist-packages/mesonbuild`），
  `tools/meson` 原本是 `1.11.2`。当前 `build_dir` 里已解压源码的 `meson_version` 最高要求
  是 `>=0.64`（apk），`package/` 下 5 个 `meson.mk` 使用者（apk / libtraceevent /
  util-linux / dtc / debugcc）都不需要 1.11 特性。
- 系统 meson **不带** OpenWrt 的两个补丁：
  - `101-01` 把 `can_run_host_binaries()` 从 interpreter 移到 `Environment`；
  - `101-02` 交叉编译时不再把外部库的**绝对 RPATH** 写进产物。
  缺 `101-02` 的后果是交叉编译出的包可能带构建目录绝对 RPATH，
  由 `scripts/rstrip.sh`（只保留 `/lib/*`、`/usr/lib/*`、`$ORIGIN`）在安装阶段剔除。

**验证**：`make package/compile -j1 V=s`（或整体 `build.sh openwrt`）。

### 22.11 外部工具链下 `GCC_VERSION` / `LIBC_VERSION` 为空 → apk mkpkg 报版本非法

**现象**：`package/system/apk [host]` 修好后，`package/libs/toolchain` 失败：

```
apk mkpkg --info "name:libgcc1" --info "version:-r5" ...
ERROR: info field 'version' has invalid value: package version is invalid
ERROR: failed to create package: package version is invalid
```

**根因链**：

1. `package/libs/toolchain/Makefile` 的版本是拼出来的：
   `VERSION:=$(LIBGCC_VERSION)-r$(PKG_RELEASE)`，而 `LIBGCC_VERSION:=$(GCC_VERSION)`；
   `Package/libc/Default` 同样是 `VERSION:=$(LIBC_VERSION)-r$(PKG_RELEASE)`。
2. 外部工具链下 `rules.mk` 走的是 `-include $(TOOLCHAIN_DIR)/info.mk`，
   `GCC_VERSION` / `LIBC_VERSION` **只来自 `info.mk`**。
3. `toolchain/wrapper/Makefile` 的 `Host/SetToolchainInfo` 只写了 `GCC_VERSION`：
   ```make
   $(SED) 's,GCC_VERSION=.*,GCC_VERSION=$(call qstrip,$(CONFIG_GCC_VERSION)),' ...
   ```
   而外部工具链下 `CONFIG_GCC_VERSION` 默认取 `EXTERNAL_GCC_VERSION`（未设置 → 空串），
   所以 `staging_dir/toolchain-aarch64-linux-gnu/info.mk` 里是 `GCC_VERSION=`（空），
   `LIBC_VERSION` 则停在模板里的 `unknown`。
4. 于是 `libgcc1` 的版本变成 `-r5`、`libc` 变成 `unknown-r5`。
   apk 的 `apk_version_validate()`（`libapk/version.c`）要求版本**首 token 必须是数字**
   （`token_first()` 直接 `token_parse_digits()`），`-r5` / `unknown-r5` 都判为 `TOKEN_INVALID`。

**修法**：探测逻辑**不能**写在 `Host/SetToolchainInfo` 的 `define` 里，
必须落到独立脚本 `scripts/set-toolchain-info.sh`，Makefile 只传参。

**踩坑**（第一版就是这么翻车的）：把 shell 逻辑内联进 `define Host/SetToolchainInfo`，
结果配方被 make 展开成：

```
gccv=""; if [ -z "ccv" ]; then gccv=; fi; if [ -z "ccv" ]; then echo "ERROR: ..."; exit 1; fi;
libcso=; libcv=""; if [ -n "ibcso" ]; then libcv=; ... libcv=+' "ibcso" ...
bash: -c: line 1: unexpected EOF while looking for matching `''
```

原因：`Host/Install` 里是 `$(call Host/SetToolchainInfo)`，`define` 体先被 `call` 展开一次，
展开结果再作为配方**被 make 二次展开**。于是

- `$$gccv` → `$gccv` → make 把 `$g` 当单字符变量（空）吃掉 → 剩 `ccv`；
- `$$($(TARGET_CROSS)gcc -dumpfullversion ...)` → `$()` 被吃掉 → `gccv=` 空；
- 单引号 `'s/^GLIBC_//'` 在吞掉 `$$()` 后与后续引号错位 → `unexpected EOF`。

**最终实现**：`scripts/set-toolchain-info.sh`（`bash -n` 通过，本地 mock 验证过：
`GCC_VERSION=15.2.0 LIBC_VERSION=2.41 LIBC_TYPE=glibc`），
`toolchain/wrapper/Makefile` 里只保留：

```make
define Host/SetToolchainInfo
	if [ -f $(CONFIG_TOOLCHAIN_ROOT)/info.mk ]; then \
		$(CP) $(CONFIG_TOOLCHAIN_ROOT)/info.mk $(TOOLCHAIN_DIR)/; \
	else \
		bash $(TOPDIR)/scripts/set-toolchain-info.sh \
			"$(TOOLCHAIN_DIR)/info.mk" \
			"$(CONFIG_TOOLCHAIN_ROOT)" \
			"$(TARGET_CROSS)" \
			"$(strip $(TOOLCHAIN_LIB_DIRS))" \
			"$(call qstrip,$(CONFIG_TOOLCHAIN_LIBC))" \
			"$(call qstrip,$(CONFIG_GCC_VERSION))"; \
	fi
endef
```

脚本职责：

- `GCC_VERSION`：`${CROSS}gcc -dumpfullversion`（回退 `-dumpversion`）；`CONFIG_GCC_VERSION` 显式设了仍优先；
  两者都探测不到 → `ERROR` 退出 1。
- `LIBC_VERSION` / `LIBC_SO_VERSION`：在 `TOOLCHAIN_LIB_DIRS`（这里是
  `/usr/aarch64-linux-gnu/lib`）里找 `libc.so.6`，用 `${CROSS}readelf -V` 取最大
  `GLIBC_x.y`（回退 `LC_ALL=C grep -aoE` 直接扫二进制）；
- 顺带写 `LIBC_TYPE=$(CONFIG_TOOLCHAIN_LIBC)`、`LIBC_URL=http://www.gnu.org/software/libc/`；
- 探测不到 glibc 版本时打 WARNING 并退回 `0`（保证 apk 版本合法）。

**生效方式**：`Host/Install` 只在 stamp 失效时重跑，而 `make package/compile`
**不会**回头重建 toolchain，所以必须显式重建一次：

```bash
cd ~/ztl/openwrt
rm -f staging_dir/toolchain-aarch64-linux-gnu/stamp/.wrapper_installed \
      staging_dir/toolchain-aarch64-linux-gnu/stamp/.toolchain_compile
make toolchain/compile V=s
cat staging_dir/toolchain-aarch64-linux-gnu/info.mk   # 应看到 GCC_VERSION=15.x / LIBC_VERSION=2.x
make package/compile -j1 V=s
```

（`HOST_STAMP_INSTALLED` = `$(TOOLCHAIN_DIR)/stamp/.wrapper_installed`，删掉它就会重跑
`Host/Install`，即 `ext-toolchain.sh --wrap` + 新的 `Host/SetToolchainInfo`；
`.toolchain_compile` 一起删是为了让 `toolchain/compile` 的 stampfile 不被
`timestamp.pl -n` 短路。`$(TOOLCHAIN_DIR)/info.mk` 本身不用删 —— wrapper 是**原地 sed**
它，而 `toolchain/Makefile` 的重建规则是 `grep GCC_VERSION $@ || install 模板`，
文件在就不会被覆盖回 `unknown`。
注意**不要**用 `toolchain/wrapper/clean`：`Host/Clean` 会 `rm -rf $(TOOLCHAIN_DIR)/bin`。）

**注意**：这只解决 `libgcc1` / `libc` / `libpthread` / `librt` 这几个
`package/libs/toolchain` 包的版本字符串；`unknown-r5` 这种非法版本在
`package-pack.mk` 的 `--info "version:$(VERSION)"` 路径上对**任何**包都会炸，
所以以后遇到同类报错先看 `$(VERSION)` 的来源。



### 22.12 `Package X is missing dependencies for the following libraries: libc.so.6`

**现象**（`package/libs/toolchain` 的版本修好之后，下一个包炸了）：

```
Package libnl-tiny is missing dependencies for the following libraries:
libc.so.6
make[2]: *** [Makefile:59: .../libnl-tiny1-2025.12.02~40493a65-r1.apk] Error 1
```

`apt install libnl-tiny` 没用 —— 这是 **target 侧** 的依赖检查，跟宿主系统无关。

**根因链**：

1. `include/package-pack.mk` 的 `CheckDependencies`（`PKG_NAME != toolchain` 时启用）
   会对 `IDIR_$(1)` 跑 `scripts/gen-dependencies.sh` 取出所有 `NEEDED` 库，
   再逐个 `grep -qxF` 去 `$(PKG_INFO_DIR)/$(1).provides` 里找，找不到就写进
   `$(1).missing` 并 `false`。
2. `libnl-tiny` 的 `NEEDED` 里必然有 `libc.so.6`，它由 **libc 包**提供，
   所以要 `staging_dir/target-*/pkginfo/libc.provides` 里有这一行。
3. 实测 `pkginfo/libc.provides` 只有 `libgcc_s.so.1`，**没有 `libc.so.6`** ——
   即 libc 包是**空的**。
4. 空的根因在 `.config`：

   ```
   CONFIG_LIBC_ROOT_DIR="/usr"                # ← Kconfig 默认 = TOOLCHAIN_ROOT
   CONFIG_LIBC_FILE_SPEC="./lib/ld{*.so*,-linux*.so.*} ./lib/lib{anl,c,...}{-*.so,.so.*,.so}"
   ```

   拼起来是 `/usr/./lib/libc.so.*`，而系统交叉 glibc 在 **`/usr/aarch64-linux-gnu/lib/`**，
   `/usr/lib` 下什么都没有。
5. `package/libs/toolchain/Makefile` 外部工具链分支的 `Package/libc/install`
   结尾是 **`exit 0`**，`$(CP)` 失败不会中断循环，也不会让配方失败 ——
   于是**静默产出空 libc 包**，一路错到下游才暴露。

对比：`CONFIG_LIBGCC_ROOT_DIR` 之前被手工设成了 `/usr/aarch64-linux-gnu/lib`
（FILE_SPEC 也相应改成不带 `./lib/` 的 `libgcc_s.so.*`），所以 libgcc 是好的；
libc / libpthread / librt 三项忘了改，仍是 Kconfig 默认的 `/usr`。

**修法**：把三项 `*_ROOT_DIR` 指到 `/usr/aarch64-linux-gnu`，`FILE_SPEC` 的 `./lib/` 前缀保留。
已同时写进 `.config` 和 `configs/ztl_rk3568_evb1_v10_defconfig`（否则下次
`make defconfig` 会被 Kconfig 默认值覆盖回去）。

在该 ROOT_DIR 下实测 FILE_SPEC 的展开匹配结果（`ls` 核对过）：

```
./lib/ld-linux-aarch64.so.1
./lib/libanl.so.1   ./lib/libc.so.6   ./lib/libc.so
./lib/libdl.so.2    ./lib/libm.so.6   ./lib/libm.so
./lib/libnsl.so.1   ./lib/libnss_dns.so.2   ./lib/libnss_files.so.2
./lib/libresolv.so.2   ./lib/libutil.so.1
libpthread: ./lib/libpthread.so.0
librt:      ./lib/librt.so.1
```

（`libcidn` 新版 glibc 已移除、`libcrypt` 在 `CONFIG_USE_GLIBC` 下被 `continue` 跳过，
两者不匹配任何文件，不影响。）

**必须重建 libc 包**（`.config` 改了但 stamp 还在，`make package/compile` 不会重打）：

```bash
cd ~/ztl/openwrt
make package/libs/toolchain/clean
rm -f staging_dir/target-aarch64-linux-gnu_glibc/pkginfo/{libc,libc-any,libpthread,libpthread-any,librt,librt-any}.provides
make package/compile -j1 V=s 2>&1 | tail -60
cat staging_dir/target-aarch64-linux-gnu_glibc/pkginfo/libc.provides   # 应含 libc.so.6
```

**通用排查口诀**：再遇到 `missing dependencies for the following libraries: libXXX.so.N`，
先 `cat staging_dir/target-*/pkginfo/<提供方>.provides` 看那一行在不在；
不在就说明提供方包是空的，去查它的 `Package/<name>/install` 抄的源路径对不对
—— 外部工具链下所有 `*_ROOT_DIR` 默认都是 `TOOLCHAIN_ROOT`（`/usr`），
而 Ubuntu/Debian 的交叉库在 `/usr/<triple>/lib`，这个默认值几乎总是错的。
### 22.13 系统 GCC 默认 `--as-needed` → `-llua` 写在 `.o` 之前导致全量 undefined reference

**现象**（libc 修好之后，`package/utils/lua` 炸了）：

```
/usr/bin/aarch64-linux-gnu-ld.bfd: lua.c:(.text+0x770): undefined reference to `lua_getfield'
/usr/bin/aarch64-linux-gnu-ld.bfd: lua.c:(.text+0x884): undefined reference to `luaL_newstate'
... （几十条 lua_* / luaL_* 全部 undefined）
collect2: error: ld returned 1 exit status
make[5]: *** [Makefile:64: lua5.1] Error 1
```

注意：`liblua.so.5.1.5` **是存在的**（`od` 校验头 4 字节 = `7f 45 4c 46`，ELF 正常），
`liblua.a` 也在，`lua.o` 也在 —— 不是没编出来，是**链接时没被采用**。

**根因**：`package/utils/lua/patches/020-shared_liblua.patch` 把链接规则从

```make
$(CC) -o $@ $(MYLDFLAGS) $(LUA_O) $(LUA_A) $(LIBS)   # 静态库在 .o 之后
```

改成了

```make
$(CC) -o $@ -L. -llua $(MYLDFLAGS) $(LUA_O) $(LIBS)   # -llua 在 lua.o 之前
```

上游 OpenWrt 用**自建** gcc/ld，**不默认 `--as-needed`**，所以 `-llua` 写在前面也能解析
（共享库符号表会进全局表，后面 `lua.o` 的未定义符号仍可回填）。

而 **Ubuntu / Debian 的 GCC 默认在 specs 里带 `-Wl,--as-needed`**：
ld 处理到 `-llua` 时当前**没有任何未定义符号**，判定该库"不需要" → 直接丢弃 →
等后面 `lua.o` 出现 `lua_getfield` 等未定义符号时，已经没有任何库能提供 → 全量 undefined。

**为什么只有 target 挂、host 没事**：`patches-host/` 里**没有** `020-shared_liblua.patch`，
host 走的是 `$(LUAC_T)-host` / `$(LUA_A)`，静态库在 `.o` 之后，顺序正确。

**修法**：新增 `package/utils/lua/patches/021-link-order.patch`，把 `-L. -llua` 挪到 `.o` 之后
（`patch -p1 --dry-run` 已验证能干净应用在 `020`+`040` 之后的结果上）：

```make
$(LUA_T): $(LUA_O) $(LUA_SO)
-	$(CC) -o $@ -L. -llua $(MYLDFLAGS) $(LUA_O) $(LIBS)
+	$(CC) -o $@ $(MYLDFLAGS) $(LUA_O) -L. -llua $(LIBS)

$(LUAC_T): $(LUAC_O) $(LUA_SO)
-	$(CC) -o $@ -L. -llua $(MYLDFLAGS) $(LUAC_O) $(LIBS)
+	$(CC) -o $@ $(MYLDFLAGS) $(LUAC_O) -L. -llua $(LIBS)
```

**注意**：不能靠往 `TARGET_LDFLAGS` 里塞 `-Wl,--no-as-needed` 解决 ——
`--as-needed` / `--no-as-needed` 是**位置相关**的，而 lua 的 `MYLDFLAGS` 正好排在
`-llua` **之后**，对已经处理过的 `-llua` 无效。只能改链接顺序。

```bash
cd ~/ztl/openwrt
make package/utils/lua/clean      # 让 patch 重新应用
make package/compile -j1 V=s 2>&1 | tail -60
```

**系统性风险**：这是"用系统 GCC 顶替 OpenWrt 自建工具链"带来的**语义差异**，不是 lua 独有。
凡是上游 Makefile 把 `-lfoo` 写在 `.o` 之前的（历史遗留写法，在自建工具链下合法），
在本环境都会以「全量 undefined reference」的形式炸掉。

排查口诀：看到一整屏 `undefined reference to <某库符号>`，而那个库明明刚编出来，
先看链接命令行里 `-l<库>` 是不是排在引用它的 `.o` **前面**。
如果后面频繁撞同类问题，再考虑在 `rules.mk` 顶部用
`TARGET_LDFLAGS:=-Wl,--no-as-needed $(TARGET_LDFLAGS)` 兜底
（必须放**最前**，放后面同样无效）—— 但这会让所有显式 `-l` 都进 DT_NEEDED，
体积略增，属于"还原 OpenWrt 自建工具链语义"的取舍，按需决定。
### 22.14 host `pkg-config` wrapper 丢失 → `-I/usr/include/json-c`

**现象**（lua 修好之后，`package/libs/libubox` 炸了）：

```
/usr/bin/aarch64-linux-gnu-gcc ... -I/usr/include/json-c ... -c blobmsg_json.c
blobmsg_json.c:20:10: fatal error: json.h: No such file or directory
   20 | #include <json.h>
ninja: build stopped: subcommand failed.
```

`apt install` 什么都没用 —— 这是 **staging 路径没重写**，跟宿主缺包无关。

**根因链**：

1. staging 里 `staging_dir/target-*/usr/include/json-c/json.h` **是存在的**；
   宿主 `/usr/include/json-c` **不存在**。所以是 `-I` 指错了地方。
2. `staging_dir/target-*/usr/lib/pkgconfig/json-c.pc` 内容：

   ```
   prefix=/usr
   exec_prefix=/usr
   libdir=${exec_prefix}/lib
   includedir=${prefix}/include
   Cflags: -I${includedir} -I${includedir}/json-c
   ```

   安装前缀就是 `/usr`，所以 pkg-config 原样吐出 `-I/usr/include -I/usr/include/json-c`。
3. 上游靠 **`tools/pkgconf/files/pkg-config` 这个 wrapper 脚本**重写：

   ```sh
   ${STAGING_DIR_HOST}/bin/pkg-config.real \
   --keep-system-cflags --keep-system-libs \
   --define-variable=prefix="${STAGING_PREFIX}" \
   --define-variable=prefix_host="${STAGING_DIR_HOST}" \
   --define-variable=prefix_hostpkg="${STAGING_DIR_HOSTPKG}" \
   --define-variable=exec_prefix="${STAGING_PREFIX}" \
   --define-variable=bindir="${STAGING_PREFIX}/bin" \
   $PKG_CONFIG_EXTRAARGS "$@"
   ```

   而 `tools/pkgconf/Makefile` 的 `Host/Install` 做了两步：
   `mv bin/pkgconf bin/pkg-config.real` + `$(INSTALL_BIN) ./files/pkg-config bin/pkg-config`。
4. 我们删掉 `tools/` 后，`SYSTEM_HOST_TOOLS` 把系统 `pkgconf` **直接软链**成了
   `$(STAGING_DIR_HOST)/bin/pkg-config` —— wrapper 没了，重写也没了。

`STAGING_PREFIX` 本身是有的：`include/package.mk` export `$(STAGING_DIR)/usr`，
`include/host-build.mk` export `$(HOST_BUILD_PREFIX)`。只是没人消费它了。

**修法**：

1. 新增 `openwrt/scripts/pkg-config`（wrapper，LF 行尾，`bash -n` 通过）。
   相对上游多一处防御：**`STAGING_PREFIX` 为空时不传 `--define-variable`**，
   否则 prefix 会被定义成空串，产出 `-I/include` 之类的垃圾（prereq /
   `scripts/config` 等阶段没有 export 它）。
2. `include/prereq-build.mk`：
   - 从 `SYSTEM_HOST_TOOLS` 里 **去掉 `pkg-config`**（保留 `pkgconf`），
     避免通用循环又把它软链回去；
   - 在 `system-host-tools` 末尾加一段：`command -v pkgconf/pkg-config` →
     软链成 `bin/pkg-config.real` → 把 `scripts/pkg-config` 装成 `bin/pkg-config`
     （`cmp -s` 不同才替换，幂等）。

已确认系统 pkgconf 支持 `--define-variable` 与 `--keep-system-cflags`（二进制内各匹配 2 处），
本地用 mock 验证 wrapper 的参数透传与 `STAGING_PREFIX` 有/无两条分支均正确。

**必须重建 libubox**（CMake 的 `PKG_CONFIG_EXECUTABLE` 会缓存上次找到的路径）：

```bash
cd ~/ztl/openwrt
make package/libs/libubox/clean
make package/compile -j1 V=s 2>&1 | tail -60
```

**排查口诀**：编译行里出现 `-I/usr/...` 或 `-L/usr/...` 而报错说找不到头/库，
先确认 `$(STAGING_DIR_HOST)/bin/pkg-config` 是不是 wrapper（`file` 看是不是 shell 脚本，
`head -1` 应是 `#!/bin/sh`）而不是指向 `/usr/bin/pkgconf` 的软链。
### 22.15 外部工具链 wrapper 完全没生效 → `cannot find -lnl-tiny`（netifd）

**现象**（libubox 修好之后，`package/network/config/netifd` 炸了）：

```
... /staging_dir/target-*/usr/lib/libucode.so  -lnl-tiny && :
/usr/bin/aarch64-linux-gnu-ld.bfd: cannot find -lnl-tiny: No such file or directory
```

`libnl-tiny.so` 在 staging 里**是存在的**。链接行里其它库都是 CMake 给的绝对路径，
只有 `-lnl-tiny` 是裸 `-l`（`netifd/Makefile` 写死 `CMAKE_OPTIONS += -DLIBNL_LIBS=-lnl-tiny`），
裸 `-l` 必须靠 `-L` 搜索路径。

**根因**：**外部工具链 wrapper 从来就没被用上过**，两个条件同时断了。

1. `TARGET_PATH` 里**没有 wrapper 目录**。`rules.mk` 外部工具链分支只做：

   ```make
   TOOLCHAIN_BIN_DIRS:=$(patsubst ./%,$(TOOLCHAIN_ROOT_DIR)/%,$(call qstrip,$(CONFIG_TOOLCHAIN_BIN_PATH)))
   ...
   TARGET_PATH:=$(subst $(space),:,$(TOOLCHAIN_BIN_DIRS)):$(TARGET_PATH)
   ```

   这里 `TOOLCHAIN_BIN_DIRS` = `/usr/bin`（宿主真实工具链），而 wrapper 装在
   `$(TOOLCHAIN_DIR)/bin`（`toolchain/wrapper/Makefile` 的 `--wrap "$(TOOLCHAIN_DIR)/bin"`）。
   于是 PATH 里 `/usr/bin` 优先，`$(TARGET_CROSS)gcc` 直接命中宿主裸 gcc。

   实测 `netifd` 的 `CMakeCache.txt`：
   `CMAKE_C_COMPILER:STRING=/usr/bin/aarch64-linux-gnu-gcc`、
   `CMAKE_EXE_LINKER_FLAGS:STRING=-L/usr/aarch64-linux-gnu/lib -fuse-ld=bfd ...`
   —— **完全没有 `-L$(STAGING_DIR)/usr/lib`**。

2. 即使 PATH 修了，**裸名 wrapper 也没生成**。`ext-toolchain.sh` 的 `probe_cc` 有
   `[ ! -h "$cmd" ]`（跳过符号链接），而 Ubuntu 的 `/usr/bin/aarch64-linux-gnu-gcc`
   正是指向 `aarch64-linux-gnu-gcc-15` 的软链 → 被跳过 → `CC` 落到 `aarch64-linux-gnu-gcc-15`。
   接着 `wrap_bins` 用 `for cmd in "${CC%-*}-"*` 展开，`${CC%-*}` = `/usr/bin/aarch64-linux-gnu-gcc`，
   glob 出来只有 **gcc 家族**。实测 `staging_dir/toolchain-aarch64-linux-gnu/bin/` 只有：

   ```
   aarch64-linux-gnu-gcc-15   aarch64-linux-gnu-gcc-ar      aarch64-linux-gnu-gcc-ar-15
   aarch64-linux-gnu-gcc-ar.bin   aarch64-linux-gnu-gcc-nm   aarch64-linux-gnu-gcc-nm-15
   aarch64-linux-gnu-gcc-nm.bin   aarch64-linux-gnu-gcc-ranlib   aarch64-linux-gnu-gcc-ranlib-15
   aarch64-linux-gnu-gcc-ranlib.bin
   ```

   `aarch64-linux-gnu-gcc` / `g++` / `ld` / `strip` / `objcopy` **一个都没有** ——
   而 make 拼出来要用的恰恰是这些裸名。

**wrapper 本该补的东西**（`wrap_bin_cc` / `wrap_bin_ld`，靠 `${STAGING_DIR:+...}` 生效）：

```sh
-idirafter "$STAGING_DIR/usr/include" -L "$STAGING_DIR/usr/lib" -Wl,-rpath-link,"$STAGING_DIR/usr/lib"
```

**修法（两处都要改）**：

1. `rules.mk` 外部工具链分支，把 wrapper 目录**前置**到 `TOOLCHAIN_BIN_DIRS`：

   ```make
   TOOLCHAIN_BIN_DIRS:=$(TOOLCHAIN_DIR)/bin $(TOOLCHAIN_BIN_DIRS)
   ```

   必须放在 `TOOLCHAIN_BIN_DIRS` 之前，否则 `/usr/bin` 仍然优先。

2. `scripts/ext-toolchain.sh` 的 `probe_cc`：第一轮（跳过符号链接）找不到时，
   **再扫一轮允许符号链接**。glob 排序保证 `aarch64-linux-gnu-gcc` 排在
   `aarch64-linux-gnu-gcc-15` 之前，拿到的是规范名，`${CC%-*}` 变成
   `/usr/bin/aarch64-linux-gnu`，`"*"` 就能覆盖全部裸名工具。

**这解释了前面一串「路径没重写」类问题的共同上游根因** —— 全量 target 编译一直
在用宿主裸 gcc，只是多数包因为 CMake 传绝对路径（`find_library` 结果）而侥幸通过，
一旦遇到裸 `-lfoo`（`CMAKE_OPTIONS += -DLIBNL_LIBS=-lnl-tiny` 这类）就露馅。

**生效（必须清掉旧 wrapper，`wrap_bins` 的 `mv "$out" "$out.bin"` 重入逻辑会搬走旧文件）**：

```bash
cd ~/ztl/openwrt
rm -rf staging_dir/toolchain-aarch64-linux-gnu/bin
rm -f staging_dir/toolchain-aarch64-linux-gnu/stamp/.wrapper_installed \
      staging_dir/toolchain-aarch64-linux-gnu/stamp/.toolchain_compile
make toolchain/compile V=s
ls staging_dir/toolchain-aarch64-linux-gnu/bin/     # 应出现裸名 aarch64-linux-gnu-gcc / g++ / ld / strip
head -3 staging_dir/toolchain-aarch64-linux-gnu/bin/aarch64-linux-gnu-gcc   # 应含 STAGING_DIR
make package/network/config/netifd/clean
make package/compile -j1 V=s 2>&1 | tail -60
```

**验证 PATH 顺序**：

```bash
make -C ~/ztl/openwrt DUMP=1 2>/dev/null | grep -m1 '^TARGET_PATH'
# 期望 staging_dir/toolchain-aarch64-linux-gnu/bin 出现在 /usr/bin 之前
```

**排查口诀**：`cannot find -lfoo` 但 staging 里 `libfoo.so` 明明在 →
先看 `CMakeCache.txt` 的 `CMAKE_C_COMPILER` 是 `/usr/bin/...` 还是 wrapper 路径，
再看 `CMAKE_EXE_LINKER_FLAGS` 里有没有 `-L$(STAGING_DIR)/usr/lib`。
两者缺一就是 wrapper 没生效。

### 22.16 22.15 的修法不完整：裸名 wrapper 仍然一个都没生成

按 22.15 改完、`make toolchain/compile` 之后，`staging_dir/toolchain-aarch64-linux-gnu/bin/`
里**依旧只有** `aarch64-linux-gnu-gcc-15 / gcc-ar / gcc-ar-15 / gcc-nm / gcc-nm-15 /
gcc-ranlib / gcc-ranlib-15`，netifd 继续报 `cannot find -lnl-tiny`。

**为什么 22.15 第 2 条没用**：`probe_cc` 加的「第二轮允许符号链接」是**死代码** ——
第一轮 glob `*-*cc*` 按字典序先遇到 `aarch64-linux-gnu-gcc-15`（它是**真文件**，
不是软链），`[ ! -h ]` 直接通过并 `return 0`，第二轮永远跑不到。
所以 `CC` 一直是 `/usr/bin/aarch64-linux-gnu-gcc-15`。

**真正的修法**：不去动 `probe_cc` 的选名逻辑（动它有选错架构的风险），
改成让 `wrap_bins` **自己把版本后缀剥掉**，按 `<triple>-` 前缀 glob 整个工具链目录：

```bash
base="${CC##*/}"                       # aarch64-linux-gnu-gcc-15
case "$base" in
    *-gcc-[0-9]*|*-g++-[0-9]*|*-cc-[0-9]*|*-cpp-[0-9]*) base="${base%-*}" ;;
esac                                   # aarch64-linux-gnu-gcc
prefix="${base%-*}-"                   # aarch64-linux-gnu-
for cmd in "$ccdir/${prefix}"*; do ... done
```

前缀 glob 恒等于上游 `"${CC%-*}-"*` 的**超集**，所以只 glob 一次即可；
同时把 case 分支补全（`*-gcc-*` / `*-g++-*` / `*-cpp-*` 走 `wrap_bin_cc`，
`*-gcc-ar-*` / `*-gcc-nm-*` / `*-gcc-ranlib-*` 走 `wrap_bin_other`，
新增 `*-ld.*` 让 `aarch64-linux-gnu-ld.bfd` 也拿到 staging `-L`）。

**顺带修掉的一个自递归 bug**：上游判断「输出目录里已有真二进制」的写法是
`if [ -x "$out" ] && ! grep -q STAGING_DIR "$out"`，而 `wrap_bin_other` 生成的脚本
**里根本没有 `STAGING_DIR`** —— 于是重跑（或两个 glob 重叠）时会把上一轮的 wrapper
误判成真二进制，`mv` 成 `.bin` 再包一层，套娃（实测 `gcc-ar` / `gcc-ar-15` /
`gcc-nm*` / `gcc-ranlib*` 全被套了一层）。
现在三个 `wrap_bin_*` 统一写一行标记 `# openwrt-ext-toolchain-wrapper`，
判定改成 `! grep -q 'openwrt-ext-toolchain-wrapper' "$out"`。

**mock 验证**（构造 `aarch64-linux-gnu-gcc` → `gcc-15` 软链的假工具链目录）：
裸名 `gcc / g++ / cpp / ld / ld.bfd / strip / objcopy / as / ar / nm / ranlib / readelf`
全部生成；重跑两次目录不变（无 `.bin`）；
带 `-lnl-tiny` 的链接命令注入
`-idirafter $STAGING_DIR/usr/include -L $STAGING_DIR/usr/lib -Wl,-rpath-link,$STAGING_DIR/usr/lib`，
纯编译命令只注入 `-idirafter`，未设 `STAGING_DIR` 时原样透传。

**再加一层兜底**（`rules.mk` 外部工具链分支，`TOOLCHAIN_BIN_DIRS` 那一行后面）：

```make
TARGET_LDFLAGS+= -L$(STAGING_DIR)/usr/lib
TARGET_CPPFLAGS+= -idirafter $(STAGING_DIR)/usr/include
```

上游只靠 wrapper 注入这两项，任何绕过 wrapper 的构建系统（写死编译器绝对路径、
内核 kbuild、自己拼命令行的包）都会退回去宿主 `/usr` 下找头库。
显式放进 `TARGET_LDFLAGS`/`TARGET_CPPFLAGS` 后，`cmake.mk` 的
`-DCMAKE_EXE_LINKER_FLAGS:STRING="$(TARGET_LDFLAGS)"` 也一并带上 staging `-L`，
`cannot find -lfoo` 这一类问题不会再随包而异。
（`-idirafter` 排在系统头之后，只做兜底，不会抢工具链自带头文件。）

**生效**：

```bash
cd ~/ztl/openwrt
# 旧 wrapper 没有标记行，会被搬成 .bin，务必先清空
rm -rf staging_dir/toolchain-aarch64-linux-gnu/bin
rm -f staging_dir/toolchain-aarch64-linux-gnu/stamp/.wrapper_installed \
      staging_dir/toolchain-aarch64-linux-gnu/stamp/.toolchain_compile
make toolchain/compile V=s
ls staging_dir/toolchain-aarch64-linux-gnu/bin/   # 必须能看到裸名 gcc / g++ / ld / strip
make package/network/config/netifd/clean           # CMakeCache 里还缓存着 /usr/bin/...gcc
make package/compile -j$(nproc) V=s
```

**注意**：此前已编完的包（apk / toolchain / lua / libubox / netifd 之前的那些）
都是在「没有 staging `-L` / `-idirafter`」的状态下编出来的，只是碰巧通过。
wrapper 修好后应做一次全量重编再出镜像：

```bash
make package/clean && make package/compile -j$(nproc) V=s
```

### 22.17 wrapper 注入 `$CFLAGS` 把内核头文件顶掉 → `u8` 变成函数（内核全量编译失败）

22.16 把 wrapper 目录前置到 PATH 之后，**内核编译立刻全量炸掉**：

```
arch/arm64/include/asm/percpu.h:58: error: expected expression before ')' token
    58 |  return READ_ONCE(*(u##sz *)ptr);
arch/arm64/include/asm/percpu.h:84: error: called object 'u8' is not a function or function pointer
    84 |  : [val] "r" ((u##sz)(val)));
include/linux/bitfield.h:237: note: declared here
   237 | ____MAKE_OP(u8,u8,,)
```

**根因**：上游 `wrap_bin_cc` 写的是 `exec "$bin" $CFLAGS ...`，而
`toolchain/wrapper/Makefile` 的 `toolchain_util` 把这些塞进了 `$CFLAGS`：

```
--cflags $(CONFIG_TARGET_OPTIMIZATION)
--cflags "-mglibc ..."
--cflags "-I$(TOOLCHAIN_ROOT_DIR)/aarch64-linux-gnu/include"
--cflags "-L$(TOOLCHAIN_ROOT_DIR)/aarch64-linux-gnu/lib"
```

wrapper 命中的是 PATH 里排第一的 `$(TOOLCHAIN_DIR)/bin`，**内核编译
（`target/linux` 的 `CROSS_COMPILE=$(TARGET_CROSS)`）同样走 wrapper**，而这些 `-I`
是插在命令行**最前面**的。于是内核的 `#include <linux/types.h>` / `<asm/types.h>`
命中了 `/usr/aarch64-linux-gnu/include/` 下的 **userspace 版**，
`u8/u16/u32/u64` 这些**内核专用 typedef 全部消失**，
`include/linux/bitfield.h` 的 `____MAKE_OP(u8,u8,,)` 就把 `u8` 当成标识符声明成函数，
表现为满屏 `called object 'u8' is not a function` / `expected ';' before 'tmp'` /
`statement with no effect`。

`include/asm-generic/rwonce.h`、`compiler_types.h` 的 note 只是连锁反应，不是真凶。

同理，wrapper 里注入 `-idirafter "$STAGING_DIR/usr/include"` 也不允许：内核是带
`-nostdinc` 编的（kernel `Makefile`：`NOSTDINC_FLAGS += -nostdinc`），
此时 `-idirafter` 目录会变成内核**唯一**的「系统头兜底目录」，
staging 里的 ncurses/lua/json-c/mbedtls/libubox/libnl-tiny 头文件全变成候选，
还可能让 kbuild 的 `cc-option` 探测翻转 → `include/config/auto.conf` 变化 → 全量重编。

**修法**：`wrap_bin_cc` 的 exec 行**不再带 `$CFLAGS`，也不带 `-idirafter`**，
只在命令里出现 `-l*|-L*|-shared|-static` 时补 `-L` + `-Wl,-rpath-link`：

```sh
#!/bin/sh
# openwrt-ext-toolchain-wrapper
for arg in "$@"; do
 case "$arg" in -l*|-L*|-shared|-static)
  exec "/usr/bin/aarch64-linux-gnu-gcc" ${STAGING_DIR:+-L "$STAGING_DIR/usr/lib" -Wl,-rpath-link,"$STAGING_DIR/usr/lib"} "$@" ;;
 esac
done
exec "/usr/bin/aarch64-linux-gnu-gcc" "$@"
```

包编译需要的路径已经由 `rules.mk` 统一注入（内核不用这两个变量，正好不受影响）：

```make
TARGET_CPPFLAGS += -idirafter $(STAGING_DIR)/usr/include   # + TOOLCHAIN_INC_DIRS
TARGET_LDFLAGS  += -L$(STAGING_DIR)/usr/lib                # + TOOLCHAIN_LIB_DIRS
```

`$CFLAGS` 只用于 `ext-toolchain.sh` 自己的 probe/test（`test_c` / `find_libs` 等），
不需要带进 wrapper。丢掉的 `-mglibc` 无影响：Ubuntu 交叉 gcc 默认就是 glibc，
`CONFIG_TARGET_OPTIMIZATION` 本来就在 `TARGET_CFLAGS` 里。

**验证**（mock 工具链 + `--cflags "-Os -pipe" --cflags "-I/usr/aarch64-linux-gnu/include"`）：

```
编译命令: [-c] [a.c] [-o] [a.o]                    ← 没有任何注入
链接命令: [-L] [/staging/usr/lib] [-Wl,-rpath-link,...] [a.o] [-lnl-tiny] [-o] [netifd]
```

**生效**（内核那次失败已经污染了 `include/config/auto.conf` 和部分 `.o`，必须 clean）：

```bash
cd ~/ztl/openwrt
rm -rf staging_dir/toolchain-aarch64-linux-gnu/bin
rm -f staging_dir/toolchain-aarch64-linux-gnu/stamp/.wrapper_installed \
      staging_dir/toolchain-aarch64-linux-gnu/stamp/.toolchain_compile
make toolchain/compile V=s
cat staging_dir/toolchain-aarch64-linux-gnu/bin/aarch64-linux-gnu-gcc   # 最后一行必须是 exec "..." "$@"

make target/linux/clean
make target/linux/compile -j$(nproc) V=s
make package/network/config/netifd/clean
make package/compile -j$(nproc) V=s
```

**排查口诀**：外部工具链 + wrapper 之后突然出现「内核专用类型/宏失效」
（`u8`/`u32` 变成未知标识符或函数、`__KERNEL__` 语义错乱）→
**先把 wrapper 的 exec 行清空**，确认没有 `-I<toolchain>/include` 排在 kbuild 的 `-I` 之前。
`make target/linux/compile -j1 V=1 2>&1 | head -30` 能直接看到完整命令行。


---

## 22.18 下载卡死（openssl.org 几 KB/s）与 clean 不删 dl

### 现象

```
+ curl -f --connect-timeout 5 --retry 3 --location https://www.openssl.org/source/old/3.5/openssl-3.5.10.tar.gz
100    169 100    169   0     0     64      0  00:02   00:02             64
  1 50.86M   1 919.0k   0     0   6886      0 2:09:05   02:16 2:06:49   4239
Download failed.
```

50 MB 的包要 2 小时，且最后还是失败。

### 根因

`scripts/download.pl` 的 curl 参数只有
`curl -f --connect-timeout 5 --retry 3 --location`：

- `--connect-timeout` **只管建连**，连上之后被限速到几 KB/s 也照等，
  `--retry 3` 在这种情况下根本不触发；
- `PKG_SOURCE_URL` 把 `https://www.openssl.org/source/` 排在**第一位**，
  `download.pl` 只有当前镜像**失败**才换下一个 —— 慢但没断就一直耗着。

实测（8 秒采样）：

| 源 | 速度 |
|---|---|
| `https://www.openssl.org/source/old/3.5/openssl-3.5.10.tar.gz` | **47 B/s**（只有 169 字节重定向页） |
| `https://sources.cdn.openwrt.org/openssl-3.5.10.tar.gz` | **282 KB/s** |

国内镜像（tuna / aliyun / tencent / ustc 的 `/openwrt/sources/`）**都没有**
`openssl-3.5.10.tar.gz`（404），只有 OpenWrt 官方 CDN 有。

### 修法

**1. `scripts/download.pl` 给 curl 加限速熔断**

```perl
return (qw(curl -f --connect-timeout 5 --retry 3 --location),
    '--speed-limit', '20480', '--speed-time', '30',
    '--retry-max-time', '60',
    $check_certificate ? () : '--insecure',
    shellwords($ENV{CURL_OPTIONS} || ''),
    $url);
```

- `--speed-limit 20480 --speed-time 30`：速度低于 20 KB/s 且持续 30 秒 → 放弃当前镜像，
  `download.pl` 立刻换下一个；
- `--retry-max-time 60`：避免「慢镜像 × 4 次重试」把单个镜像拖到几分钟；
- 需要调阈值用 `CURL_OPTIONS`（curl 后出现的同名选项优先）。

**2. `.config` / defconfig 配本地镜像优先**

```text
CONFIG_LOCALMIRROR="https://sources.cdn.openwrt.org"
```

`download.pl` 的 `localmirrors()` 会把 `CONFIG_LOCALMIRROR`（`;` 分隔可多个）
放在**整个镜像列表最前面**，先于 `PKG_SOURCE_URL` 和 `@OPENWRT`。

### 一次性补救（当前这个包）

```bash
cd ~/ztl/openwrt
rm -f dl/openssl-3.5.10.tar.gz.dl dl/openssl-3.5.10.tar.gz.hash
# 直接手动从 CDN 拉到 dl/，哈希对得上 build 就不会再下
curl -fL -o dl/openssl-3.5.10.tar.gz https://sources.cdn.openwrt.org/openssl-3.5.10.tar.gz
sha256sum dl/openssl-3.5.10.tar.gz
# 应为 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
```

`dl/<包名>.dl` / `.hash` 是下载中的临时文件，失败时 `cleanup()` 会删；
若进程被 Ctrl-C 强杀会残留，**下次 build 前先手动删掉**，否则 hash 校验会读旧文件。

### clean 不再删 dl

上游 `include/toplevel.mk` 的 `distclean` 会 `rm -rf ... dl ...`，
把几百 MB 已下好的源码包一起删掉（`clean` / `dirclean` 本来就不动 `dl`，只有 `distclean` 动）。

已把 `dl` 从 `distclean` 里摘出来，新增独立目标：

```make
distclean:
	rm -rf bin build_dir .ccache .sccache .config* feeds key-build* logs \
	       package/feeds target/linux/feeds staging_dir tmp
	@$(_SINGLE)$(SUBMAKE) -C scripts/config clean

dlclean:
	rm -rf dl
```

| 命令 | 删 build_dir/staging | 删 toolchain | 删 dl |
|---|---|---|---|
| `make clean` | ✅ | ❌ | ❌ |
| `make targetclean` | ✅ | ✅ | ❌ |
| `make dirclean` | ✅ | ✅ | ❌ |
| `make distclean` | ✅ | ✅ | ❌（已改） |
| `make dlclean` | ❌ | ❌ | ✅ |

**注意**：`.config` 里 `CONFIG_DOWNLOAD_FOLDER=""` 时 `DL_DIR` 是 `$(TOPDIR)/dl`，
仍会被 `git clean -xdf` 删掉；想彻底放到树外，把
`CONFIG_DOWNLOAD_FOLDER` 设成树外的绝对路径即可（`rules.mk:153`）。

---

## 22.19 aria2c 下载 + 国内镜像源

### aria2c（已装 1.37.0，`/usr/bin/aria2c`）

`.config` / defconfig 已设 `CONFIG_DOWNLOAD_TOOL_CUSTOM="aria2c"`。
`download.pl` 的 aria2c 分支实测用到的选项本机 man 手册全部存在：

| 选项 | man 行 | 说明 |
|---|---|---|
| `--stderr` | 1889 | 默认 `false`，脚本显式打开，避免进度条污染 stdout 管道 |
| `--server-stat-of` / `-if` | 373 / 381 | 服务器测速缓存 |
| `--daemon` / `--no-conf` | 1515 / 1925 | |
| `--check-certificate` | 537 | `CONFIG_DOWNLOAD_CHECK_CERTIFICATE=y` 时不传 `=false` |
| `-c` `-x2` `-s10` `-j10` `-k1M` | 133/233/397/258 | 续传、每服务器 2 连接、10 分片、1MB 分片 |

**不要设 `--lowest-speed-limit`**：它是「速度低于阈值立刻断连」，**没有持续时间宽限**，
正常慢速下载会被误杀。它和我给 curl 加的 `--speed-limit/--speed-time`（30 秒宽限）不是一回事。

想更激进：`export ARIA2C_OPTIONS="-x8 -s16 -k1M --file-allocation=none"`

### 国内镜像：只有部分源类型有

实测结论（**别照抄网上教程**）：

| 源类型 | 国内镜像 | 结论 |
|---|---|---|
| OpenWrt 源码包 `sources/` | 清华/阿里/腾讯/中科大 | **全部没有**（404/403），只有 `sources.cdn.openwrt.org` |
| `@GNU` | 清华/阿里 ✅ 中科大 403 | 有，已前置 |
| `@APACHE` | 清华/阿里 ✅ | 有，已前置 |
| `@DEBIAN` | 清华/阿里/中科大 ✅ | 有，已前置 |
| `@KERNEL` | **只有中科大** `mirrors.ustc.edu.cn/kernel.org` | 清华 `/kernel/` 目录结构是 `v6.x/` 而非 `linux/kernel/v6.x/`，**与 download.pl 的路径拼接不兼容**，已排除 |
| `@GITHUB` / `@SF` / `@GNOME` / `@SAVANNAH` | 无 | 保持上游 |

`scripts/projectsmirrors.json` 已按上表重排（国内优先，原镜像全部保留作兜底）。
注意 `download.pl` 是**顺序尝试**，国内源 404 会自动落到下一个，不会卡住。

### 板端 apk 源：`sed` 改 ustc 没用

网上常见的 `sed -i 's|https://downloads.openwrt.org|https://mirrors.ustc.edu.cn/openwrt|g'
/etc/apk/repositories.d/distfeeds.list && apk update` —— **对这个固件无效**：

1. **ustc 的 `snapshots/` 是 301 跳转回官方**，不是真镜像：
   ```
   $ curl -sI https://mirrors.ustc.edu.cn/openwrt/snapshots/packages/aarch64_generic/base/packages.adb
   HTTP/1.1 301 Moved Permanently
   Location: https://downloads.openwrt.org/snapshots/packages/aarch64_generic/base/packages.adb
   ```
   本固件 `CONFIG_VERSION_REPO` 未设 → `version.mk:36` 默认
   `https://downloads.openwrt.org/snapshots`，**正好落在跳转目录里**，改完还是回官方。

2. ustc 的 `releases/24.10.8` 是**真镜像但只有 `.ipk`、没有 `packages.adb`**（apk 索引 404）——
   那是 opkg 时代的产物。`25.12.6` 才有 `packages.adb`（实测 200）。

3. **最关键**：本固件是 glibc 2.43 + 自建包，而官方 snapshots 的 base 里是
   **`musl-fts-1.2.7-r1.apk`**（musl 体系），本机自建的是
   `libc-2.43-r5.apk / libpthread-2.43-r5.apk / librt-2.43-r5.apk / libgcc1-15.2.0-r5.apk`。
   **混用会直接 ABI 不兼容**。

**正确做法**：板子只从自己构建产物装包。`bin/` 下已有：

```
bin/packages/aarch64_generic/base/     29 个 apk
bin/targets/rockchip/armv8/packages/   libc/libpthread/librt/libgcc1/kmod/fwtool
```

把这些目录用 HTTP 暴露出来（`python3 -m http.server` 或 nginx），
再把 `distfeeds.list` 指向自己的服务器；或直接 `scp` apk 到板子 `apk add --allow-untrusted xxx.apk`。
当前 `bin/` 里**还没有 `packages.adb`**（`make package/index` 才会生成），所以 `apk update` 暂时无源可用。

---

## 22.20 `autoreconf` 静默失败 → `aclocal-1.16: command not found`

### 现象

`make package/compile` 报 `package/libs/libmnl failed to build`，真实错误只有一行：

```
build-aux/missing: line 81: aclocal-1.16: command not found
make[3]: *** [Makefile:433: aclocal.m4] Error 127
```

宿主 `autoreconf` 2.72 / `aclocal` 1.18.1 正常（`staging_dir/host/bin/*` 都是指向 `/usr/bin` 的软链）。

### 根因

`include/autotools.mk` 的 `autoreconf` 定义以 `|| true` 结尾，把 autoreconf 的失败静默吞掉。删掉 `tools/` 改用系统工具后，`autoreconf_target` 仍无条件把这些**不存在的目录**作为 `-I` 传给 aclocal：

```make
$(STAGING_DIR)/host/share/aclocal $(STAGING_DIR_HOSTPKG)/share/aclocal $(STAGING_DIR)/usr/share/aclocal $(PKG_MACRO_PATHS)
```

`staging_dir/hostpkg` / `staging_dir/<target>/host` / `staging_dir/<target>/usr/share/aclocal` 都不存在，
aclocal 遇到不存在的 `-I` 目录直接 `exit 1`：

```
aclocal: error: couldn't open directory '.../staging_dir/hostpkg/share/aclocal': No such file or directory
```

失败被吞 → `aclocal.m4` 没有重新生成，`configure`/`Makefile.in` 仍停留在 tarball 里 2022 年 automake 1.16 生成的版本，
而 `ACLOCAL = missing aclocal-1.16`，宿主只有 1.18 → 编译到 maintainer 规则时 `command not found`。

补充：`autotools.mk:87` 的 `PKG_REMOVE_FILES?=aclocal.m4` 每次 Configure 前都会 `rm -f aclocal.m4`，
所以 autoreconf 一旦失败，旧 `Makefile.in` 再也配不上宿主 automake。

### 修复（`include/autotools.mk`）

1. `autoreconf_target` 用 `$(wildcard ...)` 过滤不存在的 `-I` 目录：

```make
$(wildcard $(STAGING_DIR)/host/share/aclocal) $(wildcard $(STAGING_DIR_HOSTPKG)/share/aclocal) $(wildcard $(STAGING_DIR)/usr/share/aclocal) $(PKG_MACRO_PATHS)
```

2. 去掉 `autoreconf` 定义末尾的 `|| true`，让 autoreconf 失败当场中止并暴露真实错误。

### 验证

```sh
rm -f build_dir/target-aarch64-linux-gnu_glibc/libmnl-1.0.5/.configured_*
make package/libs/libmnl/compile V=s -j1 2>&1 | tail -60
```

autoreconf 重新生成 `aclocal.m4`/`configure`/各 `Makefile.in`（automake 1.18 写入 `aclocal-1.18`），libmnl 编译通过。
该修复同时解决其余 30+ 个 `PKG_FIXUP:=autoreconf` 包（iptables、ethtool、libnl、gmp、strace、elfutils 等）。

---

## 22.21 `package/compile` 两个余留失败：mtd 链接顺序 + u-boot 缺 `python3-dev`

### mtd：`LDFLAGS += -lubox` 排在 objects 之前

- 现象：`package/system/mtd` 失败；`mtd.o/jffs2.o/crc32.o/md5.o` 都有，**没有 `mtd` 二进制**。
- 根因：`package/system/mtd/src/Makefile` 写 `LDFLAGS += -lubox`，make 内置规则是
  `$(LINK.o) $^ $(LOADLIBES) $(LDLIBS) -o $@`，`LDFLAGS` 排在所有 `.o` 前；Ubuntu gcc 默认
  `-Wl,--as-needed`，`-lubox` 此时无未定义符号 → 被丢弃 → `mtd.c` 的 `md5_begin/md5_hash/md5_end`
  （`<libubox/md5.h>`）全部 undefined reference。与 §22.13 lua 同一类问题。
- 修法：改 `LDLIBS += -lubox`（放到 objects 之后），并在 Makefile 里留注释说明原因。

### u-boot-rockchip：缺 `python3-dev`

- 现象：`package/boot/uboot-rockchip`（variant `evb1-v10-rk3568`）失败。
- 证据：`scripts/dtc/pylibfdt/libfdt_wrap.c`（swig 生成）存在，但 `build/temp.linux-x86_64-cpython-314/`
  为空、找不到 `_libfdt*.so`；系统 `/usr/include/python3.*`、`python3.14-config`、`python3-config` 全无。
  `include/u-boot.mk:36-45` 的 `TestHostCommand,python3-dev` 正是查这个。
- 修法：`sudo apt install -y python3-dev`，随后
  `make package/boot/uboot-rockchip/clean && make package/boot/uboot-rockchip/compile V=s -j1`。

### 结果

- mtd 产出 33,336 字节 `mtd`；u-boot 产出 `u-boot-rockchip.bin`（9,435,136 字节），
  并复制到 `staging_dir/target-.../image/evb1-v10-rk3568-u-boot-rockchip.bin`（同目录还有
  `rk3568_bl31_v1.45.elf`、`rk3568_ddr_1560MHz_v1.23.bin`）。
- `Image 'simple-bin' is missing optional external blobs but is still functional: tee-os`
  只是警告：simple-bin 里 BL31 已包含，OP-TEE 为可选；最小系统不需要。
- `build_dir/target-aarch64-linux-gnu_glibc/` 已无 `.built_check` 有而无 `.built` 的包，
  `make package/compile` 通过：`bin/packages/aarch64_generic/base/` 37 个 apk，
  `bin/targets/rockchip/armv8/packages/` 8 个 apk。
- 下一步：`make`（进入 target/linux/install + package/index + image 阶段），
  另需 `make package/index` 生成 `packages.adb` 供板端 apk 使用。

---

## 22.22 `target/linux/install` 失败：`mksquashfs: Unrecognised compressor option -Xpreset`

### 现象

```
/home/user/ztl/openwrt/staging_dir/host/bin/mksquashfs4 .../root-rockchip .../root.squashfs \
  -nopad -noappend -root-owned -comp xz -Xpreset 9 -Xe -Xlc 0 -Xlp 2 -Xpb 2 -b 256k \
  -p '/dev d 755 0 0' ... -no-xattrs -block-readers 4 -small-readers 4
mksquashfs: Unrecognised compressor option -Xpreset
make[4]: *** [include/image.mk:422: .../root.squashfs] Error 1
make[3]: *** [Makefile:20: install] Error 2   # target/linux/rockchip
```

### 根因

`include/image.mk:102` 写死：

```make
LZMA_XZ_OPTIONS := -Xpreset 9 -Xe -Xlc 0 -Xlp 2 -Xpb 2
```

这些是 OpenWrt 自带 `tools/squashfs4`（打了 xz preset/extreme 补丁）才有的选项。
删掉 `tools/` 后 `mksquashfs4` 软链到系统的 `squashfs-tools 4.7.5`，它只支持
`-Xbcj` 和 `-Xdict-size`（`-Xpreset/-Xe/-Xlc/-Xlp/-Xpb` 均不认识，二进制里无这些字符串）。
前缀参数 `-nopad -noappend -root-owned -no-xattrs -block-readers -small-readers` 在 4.7.5 中都支持。

### 修法

`include/image.mk` 把 `LZMA_XZ_OPTIONS` 清空（保留下面的 `-Xbcj` 逻辑，rockchip arm64 不触发）：

```make
LZMA_XZ_OPTIONS :=
```

`target/linux/qoriq/image/Makefile` 也引用了同一变量，清空后一并安全。
代价只是 xz 用默认 preset（非 extreme、无自定义 lc/lp/pb），压缩率略低，不影响功能。

### 后续

```sh
make target/linux/install V=s -j1 2>&1 | tail -40
```

---

## 22.23 `Build/lzma` 失败：`lzma: invalid option -- 'p'`

### 现象

squashfs 通过后，同一个 `target/linux/install` 在压缩内核到 FIT 时失败：

```
cache-run.sh .../rockchip_evb1-v10-kernel.bin.lzma ... \
  staging_dir/host/bin/lzma e .../rockchip_evb1-v10-kernel.bin -lc1 -lp2 -pb2 .../rockchip_evb1-v10-kernel.bin.new
staging_dir/host/bin/lzma: invalid option -- 'p'
make[4]: *** [Makefile:62: .../rockchip_evb1-v10-kernel.bin] Error 1
```

### 根因

OpenWrt 的 `include/image-commands.mk` `Build/lzma`（以及 `kernel-defaults.mk:256` 的 initrd lzma）
用的是 LZMA SDK (7-Zip) 的 `lzma` 语法：

```
lzma e <in> [-lc1 -lp2 -pb2] <out>
lzma e [-lc1 -lp2 -pb2] <in> <out>     # kernel-defaults.mk 里是选项在前
```

删 `tools/` 后 `staging_dir/host/bin/lzma` 指向系统的 xz-utils `lzma`（本质是 xz 软链），
不接受开头 `e`/`d` 子命令，也不认 `-lc1 -lp2 -pb2` 这种连写，报 `invalid option -- 'p'`。

### 修法（沿用 pkg-config / libdeflate-gzip 的包装层做法）

1. 新增 `openwrt/scripts/lzma`：POSIX sh 翻译器，两种参数顺序都支持——
   - `e`：`xz --format=lzma --lzma1=lc=N,lp=N,pb=N[,dict=...] --stdout -- <in> > <out>`
   - `d`：`xz --format=lzma --decompress --stdout -- <in> > <out>`
   默认 lc=3 lp=0 pb=2（SDK 默认值），从 `-lcN/-lpN/-pbN/-dN` 取值（-d 是字典大小）。
   已用桩程序验证两种顺序与解码分支的命令行翻译正确。
2. `include/prereq-build.mk` `SYSTEM_HOST_TOOLS` 去掉 `lzma`（避免通用软链覆盖）；
   在 `system-host-tools` 末尾加块：系统 `lzma`/`xz` 软链成 `staging_dir/host/bin/lzma.real`，
   再 `cp scripts/lzma → staging_dir/host/bin/lzma && chmod +x`（`cmp -s` 幂等）。

### 验证

```sh
make prereq
make target/linux/install V=s -j1 2>&1 | tail -40
```

`cache-run.sh` 只在命令成功后才写缓存（`"$@" || exit`），且缓存 key 含 tool 的 sha256，
不会复用刚才失败的产物。

---

## 22.24 `gen_image_generic.sh` 报 arithmetic expression：缺 host `ptgen`

### 现象

lzma 通过后，`target/linux/install` 走到 `rockchip_evb1-v10-squashfs-sysupgrade.img.gz` 生成时失败：

```
scripts/gen_image_generic.sh: 26: arithmetic expression: expecting primary:
  "/.../tmp/openwrt-rockchip-armv8-rockchip_evb1-v10-squashfs-sysupgrade.img.gz / 512"
```

### 根因

`gen_image_generic.sh:24`：

```sh
set $(ptgen -o "$OUTPUT" -h $head -s $sect ... -p "${KERNELSIZE}m" -t 83 -p "${ROOTFSSIZE}m" ...)
```

`ptgen` 往 stdout 打印每个分区的「起始字节偏移 / 大小(字节)」共 4 行，`set` 后
`$1..$4` 供下面算 `KERNELOFFSET=$1/512` 等。系统里**没有 `ptgen`**（它原本由
`tools/firmware-utils` 编译，已随 `tools/` 删除；`package/utils/firmware-utils`
只构建板端 `oseama/otrx`，不产出 host ptgen）。`ptgen` 命令不存在 → 命令替换为空 →
POSIX `set` 不带参数不改变位置参数 → `$1` 仍是脚本参数 `$OUTPUT`（镜像路径）
→ `$1 / 512` 算术报错。

### 修法

不恢复 `tools/`，利用 `dl/firmware-utils-*.tar.*`（`package/utils/firmware-utils`
的源码包）现编：

1. 新增 `openwrt/scripts/build-host-ptgen.sh`：在 `dl/` 找 `firmware-utils-*.tar.*`，
   解压出 `src/ptgen.c`、`cyg_crc32.c`、`cyg_crc.h`，用宿主 `gcc -O2` 编译到
   `staging_dir/host/bin/ptgen`（`FW_UTIL(ptgen src/cyg_crc32.c)`：只需这两个 .c）。
2. `include/prereq-build.mk` 末尾（lzma 块之后）加：`staging_dir/host/bin/ptgen`
   不可执行时调用该脚本，失败仅告警。

### 验证

```sh
cd ~/ztl/openwrt
make prereq                       # 应打印 build-host-ptgen: built .../ptgen
ls -la staging_dir/host/bin/ptgen
make target/linux/install V=s -j1 2>&1 | tail -40
```

说明：`ptgen` 输出 4 行（kernel 起始字节 / kernel 大小 / rootfs 起始字节 / rootfs 大小），
`gen_image_generic.sh` 用它们算分区位置；不要用 `dd` 手工模拟。

---

## 22.25 `make_ext4fs: not found`（gen_image_generic.sh:57）

### 现象

ptgen 正常（分区偏移/大小已算出、根分区 dd 写入），随后：

```
+ make_ext4fs -J -L kernel -l 16777216 -T 1797339434 \
    .../...squashfs-sysupgrade.img.gz.kernel .../...img.gz.boot
scripts/gen_image_generic.sh: 57: make_ext4fs: not found
```

### 根因

`make_ext4fs` 是 AOSP `ext4_utils` 工具，OpenWrt 原由 `tools/make_ext4fs` 编译，删 `tools/` 后缺失；
Ubuntu 默认不提供它。`scripts/gen_image_generic.sh:57`（无 GUID 分支）用它把 kernel 分区
（`$@.boot` 目录）做成 ext4；`include/image.mk:323` 的 ext4 rootfs 也用同一个工具。

### 修法

新增 `openwrt/scripts/make_ext4fs`，用系统 e2fsprogs（Ubuntu `1.47.2`）的 `mke2fs -d` 实现：

| make_ext4fs 选项 | 映射 |
|---|---|
| `-l <len>` | 支持字节或 K/M/G 后缀，`truncate -s` 出定长文件 |
| `-b <block>` | `-b`（默认 4096） |
| `-m <pct>` | `-m` |
| `-L <label>` | `-L` |
| `-J` | `-O '^has_journal'`（make_ext4fs 里 `-J` 就是「不建 journal」，image.mk:326 即 `$(if $(CONFIG_TARGET_EXT4_JOURNAL),,-J)`） |
| `-T <epoch>` | `E2FSPROGS_FAKE_TIME=<epoch>`（e2fsprogs 的可复现时间戳支持） |
| 其余 `-a -g -i -I -P -B -S -V -w -c -z -s -f -j` | 忽略 |

`include/prereq-build.mk` 在 ptgen 块之后补：若系统已有 `make_ext4fs` 直接软链；否则把
`scripts/make_ext4fs` 拷到 `staging_dir/host/bin/make_ext4fs` 并 `chmod +x`。
属主限制：非 root 构建时 `mke2fs -d` 写入的文件属主取源文件 uid（1000），kernel 分区只被
U-Boot `ext4load` 读取，不受影响；若将来启用 ext4 rootfs 需另行处理（目前 CONFIG_TARGET_ROOTFS_EXT4FS 关闭）。

已用桩 `mke2fs` 验证参数翻译（`-J/-L/-l/-b/-m/-T`、前缀 `-l32M`、截断尺寸）……

### 验证

```sh
cd ~/ztl/openwrt
make prereq
make target/linux/install V=s -j1 2>&1 | tail -40
```

---

## 22.26 首次出镜像成功（2026-12-16 23:43）

`make prereq` 打印：

```
NOTE: pkg-config wrapper 已装（real=/usr/bin/pkgconf）
NOTE: lzma wrapper 已装（real=/usr/bin/lzma）
build-host-ptgen: built .../staging_dir/host/bin/ptgen from firmware-utils-2026.12.07~97cc2ff9.tar.zst
NOTE: make_ext4fs wrapper (mke2fs) 已装
```

`make target/linux/install V=s -j1` 通过，链路依次完成：

1. `ptgen -h 16 -s 63 -t 83 -p 16m -t 83 -p 104m -l 32768` → 输出
   `33554432 16777216 67108864 109051904` → `KERNELOFFSET=65536`、`ROOTFSOFFSET=131072`、`ROOTFSSIZE=212992`（扇区）
2. dd 根分区（104 MB）+ 写入 4,316,782 字节 `root.squashfs`
3. `make_ext4fs -J -L kernel -l 16777216 -T 1797339434` → mke2fs 1.47.2 建 16 MB ext4（4096 块 × 4k）
4. `dd u-boot-rockchip.bin seek=64`（9,435,136 字节，18428 扇区）
5. `libdeflate-gzip -12`（兼容层降级为 gzip -9）、`fwtool -I` 写入元数据、`usign` 签名
6. `bin/targets/rockchip/armv8/openwrt-rockchip-armv8-rockchip_evb1-v10-squashfs-sysupgrade.img.gz`
   10,109,474 字节；同目录 `.manifest` 2,564 字节

收尾：`make -j$(nproc)` 跑完 world 的 `package/index`、`json_overview_image_info`、`checksum`，
全部成功（23:44）：

- `bin/targets/rockchip/armv8/sha256sums`，镜像 sha256
  `ccea309a0708ef3277bd8ceb9b8707120ff6474cb8404c4e6b3164725445431f`（10,109,474 字节）
- `bin/targets/rockchip/armv8/profiles.json`（`supported_devices: ["rockchip,rk3568-evb1-v10"]`、
  kernel 6.18.67、vermagic `e644b1eb78406a55af061315522187a0`、默认包 30 个）
- `bin/packages/aarch64_generic/base/packages.adb`（12,351 字节）
- `bin/targets/rockchip/armv8/packages/packages.adb`（5,113 字节）

板端 apk 源：把 `bin/packages/aarch64_generic` 与 `bin/targets/rockchip/armv8` 用 HTTP 暴露，
板子 `distfeeds.list`/`customfeeds.list` 指向自己即可（`packages.adb` 已就绪）。

---

## 22.28 SDK `build.sh` 与 OpenWrt 的三个集成点

涉及脚本：

- `device/rockchip/common/scripts/mk-openwrt.sh`
- `device/rockchip/common/scripts/mk-all.sh`
- `device/rockchip/common/build-hooks/35-openwrt.sh`（source mk-openwrt.sh）

### 1. `./build.sh openwrt` 全量编译

`openwrt_build` 无参数时显式调用 `make -C openwrt world`（之前是无目标，效果相同但不直观）：

```
toolchain/compile → package/compile（.config 中选中全部包）
→ target/linux/compile → package/install → target/linux/install
→ package/index → json_overview_image_info → checksum
```

随后 `openwrt_collect` 收产物到 `output/openwrt` + `output/firmware/openwrt`。

顺带修掉 collect 的告警：OpenWrt 根文件系统文件名是 `root.<fstype>`（如 `root.squashfs`），
原脚本只找 `rootfs.ext4` 导致每次提示 `rootfs.ext4 not found`。现在同时匹配
`rootfs.<type>`/`root.<type>`，默认 ext4 找不到时回退 `root.squashfs`。

### 2. `./build.sh all` 也编 OpenWrt

`mk-all.sh` 的 `build_all()` 里在 `mk-firmware.sh` 之前新增：

```bash
	if [ "$RK_OPENWRT" != 0 ] && [ -d "$RK_SDK_DIR/openwrt" ]; then
		"$RK_COMMON_DIR/build-hooks/35-openwrt.sh" build openwrt
	fi
```

通过 hook 入口调用（而不是直接执行 mk-openwrt.sh，脚本有防直接执行保护）；
`RK_OPENWRT=0` 可跳过。`build.sh all` 的 23:49 日志里 0 次出现 openwrt，确认此前缺失。

### 3. `./build.sh cleanall` 清掉 OpenWrt 全部构建产物

`clean_hook()` 全量分支在 `make -C openwrt dirclean` 之后补删 dirclean 之外的自生成内容：

```bash
		rm -rf "$OPENWRT_DIR/bin" "$OPENWRT_DIR/build_dir" \
			"$OPENWRT_DIR/staging_dir" "$OPENWRT_DIR/tmp" \
			"$OPENWRT_DIR/logs"
		rm -f "$OPENWRT_DIR"/key-build* \
			"$OPENWRT_DIR"/private-key.pem \
			"$OPENWRT_DIR"/public-key.pem \
			"$OPENWRT_DIR"/.config.old
```

保留 `dl/`（已下载源码包，与 §22.18「clean 不删 dl」一致）和 `.config`。
`build.sh cleanall` 还会在最后 `rm -rf output rockdev`，output/openwrt、firmware/openwrt 一并消失。

### 3b. cleanall 后重建报 `No rule to make target .../bin/targets/rockchip/armv8`（已永久修）

`cleanall` 删掉 `bin/` 后 `./build.sh openwrt` 失败（`-j16` 下报错被静默，需 `-j1 V=s world` 才看得到）：

```
make[2]: *** No rule to make target '/home/user/ztl/openwrt/bin/targets/rockchip/armv8',
          needed by 'target/linux/compile'.  Stop.
make[1]: *** [target/Makefile:25: .../stamp/.target_compile] Error 2
```

根因：`target/Makefile:22` 的 `$(curdir)//compile = $(STAGING_DIR)/.prepared $(BIN_DIR)` 把
`BIN_DIR`（`rules.mk:155` = `$(OUTPUT_DIR)/targets/$(BOARD)/$(SUBTARGET)`）当普通依赖，
但上游**没有给这个目录定规则**——全靠 `world` 的 `prepare` 阶段（`diffconfig/buildinfo` 里的
`mkdir -p $(BIN_DIR)`）顺手创建。`-j` 并行时 `target/compile` 抢在 `prepare` 前开工就 stop；
以前能过只是因为 `bin/targets/...` 残留着。

永久修法（`openwrt/rules.mk` 末尾、`endif #__rules_inc` 之前）：

```make
ifneq ($(BOARD),)
$(BIN_DIR):
	mkdir -p $@
endif
```

缺了自动建目录、已存在则 up-to-date；`package/compile` 同样依赖 `$(BIN_DIR)`，一并覆盖。
以后任意 `cleanall` / `dirclean` / `clean` 后直接 `./build.sh openwrt` 或 `./build.sh all` 即可。

另：按用户要求，`mk-openwrt.sh` 的 `clean_hook` 现在**只做 dirclean + 清理 output 收集副本**，
不再删 `key-build*` / `private-key.pem` / `public-key.pem` / `.config.old` —— 配置文件/密钥一律保留。

### 3c. `cleanall` 报 `tee ... No such file or directory (os error 2)`（已修）

`99-all-clean_*.log: No such file or directory (os error 2)` +
`ERROR: ... 99-all.sh - try_func failed! exit code 1 from line 63: tee -a "$LOG_FILE"`。

根因：`mk-all.sh` 的 `clean_hook` 原为 `rm -rf "$RK_OUTDIR" "$RK_OUTDIR"/releases`。
`build.sh cleanall` 的 `run_build_hooks clean` 正把 hook 输出 `tee -a $RK_OUTDIR/sessions/.../99-all-clean_*.log`，
99-all 自己把 `$RK_OUTDIR` 删了（与 tee 抢跑），tee 打开失败 → try_func 以 ERROR 收场（最后仍打印 succeeded）。

修法（`mk-all.sh`）：`clean_hook()` 只 `rm -rf "$RK_OUTDIR"/releases`，
整个 `$RK_OUTDIR` 留给 `build.sh:783` 在 hooks 全部跑完后统一删除。
其他 hook 无影响（`mk-config` 只删 output/*config*、`mk-kernel` 只删 kernel-modules-*、`mk-firmware` 只删 firmware/rockdev）。

---

## 22.29 feeds/video 的 qt5/qt6 Kconfig recursive dependency（已修）

`make defconfig` 会报两组：

```
feeds/video/frameworks/qt5/qt5base/Config.in:18: error: recursive dependency detected!
  choice <choice> contains symbol PACKAGE_qt5base-gui
  symbol PACKAGE_qt5base-gui depends on BUILD_qt5base-gui_OPENGL_OPENGLES2
  symbol BUILD_qt5base-gui_OPENGL_OPENGLES2 is part of choice <choice>

feeds/video/frameworks/qt6/qt6base/Config_qt6base-gui.in:1: error: recursive dependency detected!
  symbol PACKAGE_qt6base-plugin-platforms-eglfs depends on BUILD_qt6base-gui_DRM
  symbol BUILD_qt6base-gui_DRM depends on PACKAGE_qt6base-gui
  symbol PACKAGE_qt6base-gui is selected by PACKAGE_qt6base-opengl
  symbol PACKAGE_qt6base-opengl is selected by PACKAGE_qt6base-plugin-platforms-eglfs
```

### 根因

上游 video feed 的 kconfig 写法自相矛盾：
- qt5base-gui 的 DEPENDS 里有 `+BUILD_qt5base-gui_OPENGL_OPENGLES2:libmesa`（Makefile:104），
  生成的 `PACKAGE_qt5base-gui` 因此 depends on choice 成员；choice 又 `depends on PACKAGE_qt5base-gui`。
- qt6：`BUILD_qt6base-gui_DRM/UDEV` `depends on PACKAGE_qt6base-gui`；
  eglfs 包依赖 `BUILD_qt6base-gui_DRM/UDEV`，且 eglfs 又 select `qt6base-opengl` → select `qt6base-gui`，闭环。

### 修法（直接改 feed 里两个配置文件，不再让 choice/symbol 反向依赖包）

1. `feeds/video/frameworks/qt5/qt5base/Config.in`：删掉 choice 的 `depends on PACKAGE_qt5base-gui`。
2. `feeds/video/frameworks/qt6/qt6base/Config_qt6base-gui.in`：删掉
   `BUILD_qt6base-gui_DRM` 与 `BUILD_qt6base-gui_UDEV` 的 `depends on PACKAGE_qt6base-gui`。
   （choice 那处上游早已注释掉，说明是已知问题）

两处都加了中文注释说明为什么不能加回去。效果：`make defconfig` 不再报 recursive dependency，
`.config` 无变化。我们最小系统不选任何 qt5/qt6 包，这些 BUILD_* 符号只影响 qt 包自身构建。

注意：feed 是 git 工作区，`scripts/feeds update -a` 会重置这些改动；需要长期保留时应另存补丁/或不再 update。

### 22.30 RKDevTool 烧录：用 OpenWrt 产物打一个 update.img

**问题**：`bin/targets/rockchip/armv8/openwrt-...-squashfs-sysupgrade.img.gz` 解压后是**一个**带 MBR 的整盘
镜像，用 7-Zip/分区工具打开会看到**两个 img**（对应 MBR 两个分区），但它们不是 RKDevTool
「升级固件」要的 `update.img`（RKFW=RKAF 包 + loader）。

OpenWrt 整盘布局（`update-parameter.txt` 会按实际 MBR 动态生成）：

| 扇区 | 偏移 | 内容 |
|---|---|---|
| 0x40 | 32 KB | `u-boot-rockchip.bin`（idbloader，之后 0x4000 处是 u-boot.itb） |
| 0x4000 | 8 MB | u-boot.itb（FIT，Rockchip SPL 固定从该扇区读） |
| 0x10000 | 32 MB | **分区1** kernel：16 MB ext4（`kernel.img` + `boot.scr`） |
| 0x20000 | 64 MB | **分区2** rootfs：104 MB squashfs |

**做法**（`device/rockchip/common/scripts/mk-openwrt.sh` 的 `openwrt_pack_updateimg`，
`openwrt_collect` 末尾自动调用，参考 `mk-updateimg.sh` 的 afptool + rkImageMaker 流程）：

- `bootloader` = SDK 的 `MiniLoaderAll.bin`（或 `u-boot/rk356x_spl_loader_*.bin`）：ddr+usbplug+spl，负责 USB 烧写与引导；
- `uboot` = 从 raw 镜像扇区 0x4000 取 2 MB 的 u-boot.itb；
- `kernel` / `rootfs` = 从 raw 镜像 MBR 解析出分区 1/2 的起始与扇区数，kernel 原样 dd，rootfs 用 `root.squashfs`（小得多）；
- `parameter.txt`（MBR）：`mtdparts=rk29xxnand:0x1000@0x4000(uboot),0x8000@0x10000(kernel),0x34000@0x20000(rootfs)`
  —— **uboot 第 1、kernel 第 2、rootfs 第 3**；afptool 要求分区偏移递增且不重叠
  （`Error:<PackImage> uboot was overlapped in the partition table!`），所以 uboot 只能排最前。
  相应地 OpenWrt 的 `target/linux/rockchip/image/default.bootscript` 改成兼容两种布局：
  `load ${devtype} ${devnum}:1 ... kernel.img` 成功（原生 raw 镜像，1=kernel/2=rootfs）→ `rootpart=2`；
  失败（update.img 布局，1=uboot/2=kernel/3=rootfs）→ 改从 `:2` 加载、`rootpart=3`，再 `part uuid ...:${rootpart}`；
- `afptool -pack ./ update.raw.img` → `rkImageMaker -RK3568 MiniLoaderAll.bin update.raw.img update.img -os_type:androidos`
  （tag 由 loader 第 21 字节起的 4 字节反序得到 `RK3568`）。

**产物**：`output/openwrt/update.img`（`output/firmware/openwrt/update.img` 符号链接）、
`output/openwrt/update-parameter.txt`。`RK_OPENWRT_UPDATEIMG=0` 可跳过。只重新打包：
`./build.sh openwrt-collect`。

**一键**：`mk-updateimg.sh` 的 `build_updateimg()` 末尾会调
`"$RK_COMMON_DIR/build-hooks/35-openwrt.sh" build openwrt-collect`（与上面等价，`RK_OPENWRT=0` 跳过），
所以 `./build.sh updateimg` 一条命令同时产出 SDK 的 `output/firmware/update.img` 与 OpenWrt 的 `output/openwrt/update.img`。

**烧录**：板子进 Maskrom/Loader 模式 → RKDevTool「升级固件」→ 固件选 `update.img` → 升级；
或「下载镜像」页把解压后的 raw `.img` 写到地址 `0x00000000`（等价整盘裸写）。

**注意**：loader 用的是 SDK 的 Rockchip SPL（`CONFIG_SYS_MMCSD_RAW_MODE_U_BOOT_SECTOR=0x4000`，
`CONFIG_SPL_KERNEL_BOOT` 未开），它按扇区 0x4000 读 FIT、靠它自己的 usbplug 烧写；
OpenWrt 镜像里 0x4000 处是主线 u-boot.itb（`config-1`: firmware=atf-1 / loadables=u-boot,atf-2..6 / fdt=fdt-1，
节点名与 SDK FIT 对应）。若烧后串口起不到 U-Boot，先确认 loader 与 u-boot.itb 版本匹配，或改用「下载镜像」裸写整盘 img。

### 22.31 build all 里的两处“假错误”

1. **`error: error: invalid value for one of the arguments`**（紧跟 `mk-fitimage.sh` 之后，每个内核树一次）

   不是 mkimage 报的。WSL 的 coreutils 是 **uutils（Rust 版）**，它里面的 `realpath` 对**空参数**会
   按 clap 风格打印这条信息；来源是 `mk-fitimage.sh` 里 `$(realpath -q "$RAMDISK_IMG")` —— 无 ramdisk 时
   `$6` 为空。`boot.its` 里并没有 `@RAMDISK_IMG@` 占位符，替换结果为空也无影响，mkimage 照常出 FIT 并继续，
   00:39 那次 `build all` 就是带着这条信息跑完成功的。
   已在 `mk-fitimage.sh` 的 4 个 `realpath` 调用后加 `2>/dev/null`，输出里不再出现。

2. **`gzip: ... decompression OK, trailing garbage ignored` 后 `解压失败:` 退出**

   这是**真失败**但只是判断过严：`sysupgrade.img.gz` 尾部被 `append-metadata`（fwtool）追加过元数据，
   `gzip -dc` 解压出完整 raw 镜像后返回 **退出码 2**（警告，不是错误）。
   修法（`mk-openwrt.sh` 的 `openwrt_pack_updateimg`）：捕获 gzip 退出码，只接受 `0`/`2`，其它才算失败：

   ```bash
   local gz_rc=0
   gzip -dc "$img_gz" > "$raw" 2>/dev/null || gz_rc=$?
   if [ "$gz_rc" -ne 0 ] && [ "$gz_rc" -ne 2 ]; then
       error "解压失败: $img_gz (gzip rc=$gz_rc)"; return 1
   fi
   ```

   验证：`gzip -dc ...img.gz > raw.img; echo $?` → `2`，`raw.img` 为 168 MiB 的完整整盘镜像。
   改完后先 `./build.sh openwrt-collect` 单独确认打包，再 `./build.sh all` 从断点续跑。

### 22.32 afptool 拒绝非递增分区表：uboot 必须排第 1

- 报错：`Error:<PackImage> uboot was overlapped in the partition table!` / `FAILED(ret=-8)`
- 原因：之前把 `uboot`（偏移 0x4000）排在 kernel(0x10000)、rootfs(0x20000) 之后，
  afptool 校验分区表时按 mtdparts 顺序要求**偏移递增且不重叠**，0x4000 落在前面已划走的大区间里被判定重叠。
- 修法：
  1. `mk-openwrt.sh` 的 parameter 改为
     `mtdparts=rk29xxnand:0x1000@0x4000(uboot),0x8000@0x10000(kernel),0x34000@0x20000(rootfs)`；
  2. `openwrt/target/linux/rockchip/image/default.bootscript` 兼容两套编号：
     先 `load ${devtype} ${devnum}:1 ${kernel_addr_r} kernel.img`，
     成功（原生 raw 镜像 1=kernel,2=rootfs）→ `rootpart=2`；
     失败（update.img 1=uboot,2=kernel,3=rootfs）→ 从 `:2` 加载、`rootpart=3`；
     最后 `part uuid ${devtype} ${devnum}:${rootpart} uuid` 再拼 `root=PARTUUID=${uuid}`。
- 生效需要重打 OpenWrt 镜像（boot.scr 变了）：`./build.sh openwrt`（world 增量）或直接 `./build.sh all`；
  `./build.sh openwrt-collect` 只重打包、不会重新生成 boot.scr。

### 22.33 BIOS（EDK2 UEFI）纳入 SDK `build.sh`：bios / all / updateimg / cleanall

目标：`./build.sh bios` 编译 edk2，`./build.sh all` 里自动编 BIOS 并在最后调 updateimg，
`./build.sh updateimg` 最后把 BIOS 打成可烧录镜像，`./build.sh cleanall` 清掉 BIOS 的固件与 `.o`。

- 新增 `device/rockchip/common/scripts/mk-bios.sh`（+ 入口 `build-hooks/34-bios.sh`）：
  - 环境变量由 `mk-bios.sh` 的 `bios_setup_env()` 显式设置后再调平台脚本：`WORKSPACE=BIOS`、
    `PACKAGES_PATH=BIOS/edk2:BIOS/edk2-platforms`、`GCC_AARCH64_PREFIX=aarch64-linux-gnu-`（可外部覆盖）、
    `PYTHON_COMMAND=python3`，`unset EDK_TOOLS_PATH EDK_TOOLS_BIN CONF_PATH` 后 `. edk2/edksetup.sh`
    （得到 `EDK_TOOLS_PATH`/`CONF_PATH` 并把 `BaseTools/BinWrappers/PosixLike` 加入 `PATH`）。
  - `BUILD_CMDS="bios bios-updateimg"`，`./build.sh bios` → 调平台 `BIOS/.../Scripts/build.sh uefi` 编 EDK2；
    若 `edk2/BaseTools` 的 `BinWrappers/PosixLike/build`、`Source/C/bin/{GenFv,GenFw,BrotliCompress}` 缺失
    （例如被 cleanall 清过），先自动 `make -C BaseTools -j$(nproc)`。
  - `bios-updateimg` → 平台 `Scripts/build.sh itb` + `updateimg`（拆 BL31、FIT、afptool/rkImageMaker），
    把 `BIOS/out/update.img` 拷成 `output/firmware/updateimg.img`（flashable，RKDevTool「升级固件」）。
  - `clean_hook`：删 `BIOS/Build`（`.o/.d/.fd/.fv/.a`）、`BIOS/out`（`*.itb`/`update.img`）、
    `output/firmware/updateimg.img`，并 `make -C edk2/BaseTools clean`（清 BaseTools 宿主工具与 `.o/.a/bin`）；
    源码 / `edk2/Conf` / `BIOS/doc` 不动。`./build.sh clean-bios` 可单独清。
- `mk-all.sh` 的 `build_all()`：OpenWrt 之后调用 `34-bios.sh build bios`；`RK_UPDATE= mk-firmware.sh`
  避免 firmware 阶段内部先打一次 update.img；**最后**执行 `mk-updateimg.sh updateimg`。
- `mk-updateimg.sh` 的 `build_updateimg()`：末尾调用 `34-bios.sh build bios-updateimg`，
  产出 `output/firmware/updateimg.img`（失败会报错并提示先 `./build.sh bios`；`RK_BIOS=0` 跳过）。
- 环境变量：`RK_BIOS=0`、`RK_BIOS_DIR`、`RK_BIOS_PLATFORM`、`RK_BIOS_BUILD_TYPE`、
  `RK_BIOS_PACK_NAME`（默认 `updateimg.img`）、`RK_BIOS_JOBS`。
- 文档：`~/ztl/BIOS/doc/简易环境搭建/readme.md` §3.1 已记录命令表与文件表。
- 现象 `34-bios.sh: Permission denied` → `Unhandled option: bios`：Windows 侧创建的脚本在 WSL 里
  可执行位不生效，`build.sh` 原先直接 `"$hook" "$@"` 执行不通过，`parse-cmds` 也就收不到 `bios`。
  修法（不依赖 +x）：
  - `build.sh` 的 `do_run_hooks` 改 `bash "$hook" "$@"`、`clean-*` 改 `bash "$CLEAN_SCRIPT" clean ...`；
    `mk-all.sh`/`mk-updateimg.sh` 直接调用 hook 处统一加 `bash`，存在性判断由 `-x` 改 `-f`。
  - 脚本解析缓存 `output/.parsed_cmds` 因 scripts 有更新会自动重解析（仍报 Unhandled option 可删该文件）。
- 脚本均过 `bash -n`；`34-bios.sh parse-cmds` 实测输出 `RK_BUILD_CMDS="$RK_BUILD_CMDS bios bios-updateimg"`。
- `./build.sh bios` 实跑首个 EDK2 报错：`error 4000: library class [PlatformHookLib] is not found`
  （`BaseSerialPortLib16550` ← `BaseDebugLibSerialPort`）。DSC `[LibraryClasses.common]` 补：
  `PlatformHookLib|MdeModulePkg/Library/BasePlatformHookLibNull/BasePlatformHookLibNull.inf`、
  `PciLib|MdePkg/Library/BasePciLibPciExpress/BasePciLibPciExpress.inf`、
  `PciExpressLib|MdePkg/Library/BasePciExpressLib/BasePciExpressLib.inf`；
  并删除不存在的 `gEfiMdePkgTokenSpaceGuid.PcdFirmwareVendor`（已有 MdeModule 版本）。
  静态审计（组件 INF + 库 INF 的 LibraryClasses，展开 MdeLibs.dsc.inc；DSC/FDF PCD 名）无剩余缺项。
- 再跑 `./build.sh bios` 报 `[NetLib] is not found`（`Shell.inf` 的 `NULL|UefiShellNetwork1CommandsLib` 依赖）：
  DSC 删除 Shell 组件里的 `UefiShellNetwork1CommandsLib` NULL 库（最小系统不接网络栈），并把
  `BcfgCommandLib|ShellPkg/Library/UefiShellBcfgCommandLib/UefiShellBcfgCommandLib.inf` 提到
  `[LibraryClasses.common]`（Debug1/Install1 子库也消费）。递归审计（组件 INF＋组件覆盖 NULL 库＋
  DSC NULL 库＋传递依赖，51 组件含 FDF）ALL OK。BIOS doc §6.7。
- 再跑报 `MdePkg.dec(33): error 000E File/directory not found`（`Library/MipiSysTLib/mipisyst/library/include`
  子模块未拉）：注释 `MdePkg.dec` 该行、`SecurityPkg.dec` 的 `DeviceSecurity/SpdmLib/libspdm/include` 行；
  DEC 加载闭包仅 8 个包（CryptoPkg/TcgTpmPkg/RedfishPkg 不被加载，无需处理）。BIOS doc §6.8。
- 再跑报 `error 3000 PcdBootDiscoveryPolicy type FixedAtBuild != PatchableInModule`：DSC 把它从
  `[PcdsFixedAtBuild.common]` 移到新 `[PcdsPatchableInModule]`（值仍 0）；全量 PCD 节类型 vs DEC 类型
  审计脚本比对后不匹配数 0。BIOS doc §6.9。
- 进入 C 编译后报 `static assertion failed: "PcdDefaultTerminalType must be TTYTERM"`（PlatformBm.c:769）：
  ArmPkg PlatformBootManagerLib 静态断言要求 `PcdDefaultTerminalType == 4`（TTYTERM，同时固定
  `gEfiTtyTermGuid`；1=VT100 不合法），DSC 改为 4；`PcdUartDefaultParity=1`、`StopBits=1` 已满足断言。BIOS doc §6.10。
- `./build.sh bios` **编译成功**（21:50）：FD `RK3568_EVB1_V10.fd` 2,031,616 B（0x1F0000），
  FVMAIN 99% 满、FVMAIN_COMPACT 28% 满，耗时约 18s（增量）。
- 提前检查 SPL FIT 要求（`u-boot/common/spl/spl_fit.c`：loadable `os=U-Boot` 时必调
  `spl_fit_append_fdt()`，无 `fdt` 节点返回 `-FDT_ERR_NOTFOUND`）：平台 `Scripts/build.sh` 的
  `uefi.its` 在 `uboot` 后新增 `fdt` 节点（`board.dtb`，无 `load`，SPL 落到 0xC00000 作 BL33 x0）。
  `DTB_FILE` 默认 `Platform/Rockchip/RK3568Evb1V10/Resources/rk3568-evb1-v10.dtb`（从 kernel-7.3.8
  拷入 64,873 B），`RK_BIOS_DTB` 可覆盖。确认 rkbin mkimage 无 `CONFIG_FIT_SIGNATURE`（signature
  节点忽略）但 `-E`/`-p` 无条件可用，`-E` 抽 atf/fdt 到 data-offset、uboot 手写 data-position 保留。
- BIOS doc §6.11 / §3 已记；下一步 `./build.sh updateimg` 产出 `output/firmware/updateimg.img` 后烧录。
- 烧录反馈：RKDevTool「下载固件失败、校验未过、未擦 eMMC」。对比 `output/update/Image/update.img` 头：
  RKFW/RKAF/loader/md5 尾均同构（0x14 字节是生成秒数；loaders md5 同为 8491396ca005）。差异在
  `parameter.txt`：SDK 全用 `TYPE: GPT` + `mtdparts=:`，BIOS 用了 legacy `TYPE: MBR`+`rk29xxnand`，
  且 uboot.img 0x2f0000 未补到分区 4MB。已改 `Scripts/build.sh::do_updateimg` 生成 GPT 参数
  （`TYPE: GPT / GROW_ALIGN: 0 / CMDLINE: mtdparts=:0x00002000@0x00004000(uboot)`），uboot.img 补 0
  到 0x2000*512。BIOS doc §6.13。需重跑 `./build.sh bios-updateimg` 再烧，若仍失败要 RKDevTool 日志原文。
- 未实际编译（无法在 WSL 执行），待用户跑 `./build.sh bios` → `./build.sh all` → `./build.sh updateimg` → `./build.sh cleanall` 验证。

- 烧录成功（改用 GPT 参数表后 RKDevTool 能进 SPL），串口：
  `Trying fit image at 0x4000 sector` → `## Verified-boot: 0` → `## Checking atf-1 0x00040000 ... sha256(b5946ac63d...) + OK`
  → `## Checking uboot 0x00a00000 ... OK` → 之后直接 `SPL: failed to boot from all boot devices`。
  根因：`uefi.its` 的 `configurations/conf` 缺 `fdt = "fdt";`（SDK SPL `spl_fit.c` 在加载 `os=U-Boot` 的
  loadable 后调用 `spl_fit_append_fdt()`，按 conf 的 `fdt` 属性取设备树，缺属性返回 `-EINVAL`）。
  修复：`Scripts/build.sh` 生成 conf 时补 `fdt = "fdt";`（`sign-images` 同步补 `"fdt"`）；fdt 无 `load`，
  SPL 落在 `0xA00000 + 0x200000 = 0xC00000`，TF-A 透传 x0 给 BL33。BIOS doc §6.14。需重跑
  `./build.sh bios-updateimg` 重打 itb/updateimg 再烧。

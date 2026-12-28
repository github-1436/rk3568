# SPDX-License-Identifier: GPL-2.0
# ztl-panel/C —— 路线 C 完全自写 panel 驱动（由顶层 Makefile 按 PANEL_ROUTE=C 挂入）
# 本目录下所有 .c 自动编进内核（built-in），无需改动本文件。
#
# 路线互斥：路线 A 的自建驱动（drivers/gpu/drm/panel/panel-ztl-ili9881c.c）
# 由 CONFIG_DRM_PANEL_ZTL_ILI9881C 控制。切到 C（或 B）时必须先关掉它，
# 否则 A 与 C 会各编一个驱动去匹配同一个 compatible（ztl,ili9881c-800x1280）。
ifdef CONFIG_DRM_PANEL_ZTL_ILI9881C
$(error PANEL_ROUTE=$(ZTL_PANEL_ROUTE) conflicts with CONFIG_DRM_PANEL_ZTL_ILI9881C=y (route A driver). Disable CONFIG_DRM_PANEL_ZTL_ILI9881C in defconfig/.config first.)
endif

ccflags-y += -I$(src)

ztl_panel_srcs := $(wildcard $(src)/*.c)
ifneq ($(strip $(ztl_panel_srcs)),)
obj-y += $(patsubst $(src)/%.c,%.o,$(ztl_panel_srcs))
endif

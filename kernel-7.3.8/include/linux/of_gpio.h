/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * include/linux/of_gpio.h - legacy OF GPIO helpers for out-of-tree drivers
 *
 * The legacy of_get_named_gpio() / of_get_named_gpio_flags() API was removed
 * from the mainline kernel.  Rockchip's vendor drivers copied from the 5.10
 * reference kernel (net/rfkill/rfkill-wlan.c, rfkill-bt.c, ...) still use it,
 * so provide a small compatibility shim backed by the GPIO descriptor core
 * (see of_get_named_gpio_flags() in drivers/gpio/gpiolib-of.c).
 */
#ifndef _LINUX_OF_GPIO_H
#define _LINUX_OF_GPIO_H

#include <linux/errno.h>
#include <linux/types.h>

struct device_node;

enum of_gpio_flags {
	OF_GPIO_ACTIVE_LOW = 0x1,
	OF_GPIO_SINGLE_ENDED = 0x2,
	OF_GPIO_OPEN_DRAIN = 0x4,
	OF_GPIO_TRANSITORY = 0x8,
	OF_GPIO_PULL_UP = 0x10,
	OF_GPIO_PULL_DOWN = 0x20,
	OF_GPIO_PULL_DISABLE = 0x40,
};

int of_get_named_gpio_flags(const struct device_node *np,
			    const char *propname, int index,
			    enum of_gpio_flags *flags);

static inline int of_get_named_gpio(const struct device_node *np,
				    const char *propname, int index)
{
	return of_get_named_gpio_flags(np, propname, index, NULL);
}

#endif /* _LINUX_OF_GPIO_H */

/* SPDX-License-Identifier: GPL-2.0-only */
/* include/linux/wakelock.h - legacy Android wakelock shim for 7.3.8
 * Ported from reference kernel include/linux/wakelock.h.
 * Modern kernels keep struct wakeup_source private; use wakeup_source_register().
 */
#ifndef _LINUX_WAKELOCK_H
#define _LINUX_WAKELOCK_H

#include <linux/ktime.h>
#include <linux/device.h>
#include <linux/pm_wakeup.h>
#include <linux/jiffies.h>

enum {
	WAKE_LOCK_SUSPEND,
	WAKE_LOCK_TYPE_COUNT
};

struct wake_lock {
	struct wakeup_source *ws;
};

static inline void wake_lock_init(struct wake_lock *lock, int type,
				  const char *name)
{
	lock->ws = wakeup_source_register(NULL, name);
}

static inline void wake_lock_destroy(struct wake_lock *lock)
{
	if (lock->ws) {
		__pm_relax(lock->ws);
		wakeup_source_unregister(lock->ws);
		lock->ws = NULL;
	}
}

static inline void wake_lock(struct wake_lock *lock)
{
	if (lock->ws)
		__pm_stay_awake(lock->ws);
}

static inline void wake_lock_timeout(struct wake_lock *lock, long timeout)
{
	if (lock->ws)
		pm_wakeup_ws_event(lock->ws, jiffies_to_msecs(timeout), false);
}

static inline void wake_unlock(struct wake_lock *lock)
{
	if (lock->ws)
		__pm_relax(lock->ws);
}

static inline int wake_lock_active(struct wake_lock *lock)
{
	return lock->ws && lock->ws->active;
}

#endif

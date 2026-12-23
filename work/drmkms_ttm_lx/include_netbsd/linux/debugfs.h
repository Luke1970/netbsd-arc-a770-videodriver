/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/debugfs.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/debugfs.h and adds the few creators the TTM pool
 * uses. NetBSD has no debugfs; these are prototypes for no-op glue (debugfs is
 * optional and compiled only under CONFIG_DEBUG_FS).
 * Upstream: Linux include/linux/debugfs.h.
 */
#ifndef _TTMSHIM_LINUX_DEBUGFS_H_
#define _TTMSHIM_LINUX_DEBUGFS_H_

#include_next <linux/debugfs.h>
#include <linux/atomic.h>	/* atomic_t for debugfs_create_atomic_t */

struct dentry *debugfs_create_dir(const char *name, struct dentry *parent);
void debugfs_remove(struct dentry *dentry);
void debugfs_create_atomic_t(const char *name, unsigned short mode,
    struct dentry *parent, atomic_t *value);

#endif /* _TTMSHIM_LINUX_DEBUGFS_H_ */

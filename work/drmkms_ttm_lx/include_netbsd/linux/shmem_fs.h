/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/shmem_fs.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own header via #include_next and adds shmem_file_setup and
 * fput, used by the TTM swap path. struct file is only an opaque handle for a
 * uvm_object (uao) here; see ttm_glue_netbsd.c.
 * Upstream: Linux include/linux/shmem_fs.h and include/linux/fs.h.
 */
#ifndef _TTMSHIM_LINUX_SHMEM_FS_H_
#define _TTMSHIM_LINUX_SHMEM_FS_H_

#include_next <linux/shmem_fs.h>

struct file *shmem_file_setup(const char *name, loff_t size, unsigned long flags);
void fput(struct file *file);
int ttm_nb_swap_copy(struct file *file, unsigned long i, struct page *page,
    bool out);

#endif /* _TTMSHIM_LINUX_SHMEM_FS_H_ */

/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/scatterlist.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/scatterlist.h and adds sg_next, which it lacks.
 * Implementation in the glue C file. Upstream: Linux include/linux/scatterlist.h.
 */
#ifndef _TTMSHIM_LINUX_SCATTERLIST_H_
#define _TTMSHIM_LINUX_SCATTERLIST_H_

#include_next <linux/scatterlist.h>

struct scatterlist *sg_next(struct scatterlist *sg);

#endif /* _TTMSHIM_LINUX_SCATTERLIST_H_ */

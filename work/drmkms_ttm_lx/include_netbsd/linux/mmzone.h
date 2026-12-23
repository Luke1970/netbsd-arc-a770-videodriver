/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/mmzone.h - NetBSD shim for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see notes/fase2-ttm-shim-gap.md.
 *
 * Upstream reference: Linux include/linux/mmzone.h. NetBSD is non-NUMA (see
 * <linux/numa.h>), so a single node with a single managed memory zone is
 * modelled. Only the subset the TTM page pool (drm/ttm/ttm_pool.c) needs is
 * provided: the page-order limits, and enough of pg_data_t / struct zone to
 * compute the total number of managed pages (used to size the pool).
 */

#ifndef _LINUX_MMZONE_H
#define _LINUX_MMZONE_H

#include <linux/mm_types.h>
#include <linux/nodemask.h>
#include <linux/notifier.h> /* via memory_hotplug.h */
#include <linux/numa.h>

#define MAX_PAGE_ORDER	10
#define NR_PAGE_ORDERS	(MAX_PAGE_ORDER + 1)
/* Linux 6.6 MAX_ORDER is the inclusive maximum allocation order. */
#define MAX_ORDER	MAX_PAGE_ORDER
#define pfn_to_nid(x)	0

/*
 * Memory zones. Linux splits a node into DMA/DMA32/NORMAL/... zones; NetBSD's
 * uvm has no such split, so a single zone per node is enough here.
 */
#define MAX_NR_ZONES	1

struct zone {
	unsigned long	managed_pages;	/* pages under uvm management in this zone */
};

static inline unsigned long
zone_managed_pages(struct zone *zone)
{
	return zone->managed_pages;
}

/*
 * Per-node data. Single node, so one static instance suffices. The instance
 * (linux_numa_node0) is defined by the shim C file, which fills
 * node_zones[0].managed_pages from uvmexp.npages at init; ttm_pool.c reads it
 * via NODE_DATA(nid)->node_zones[] to derive the default pool size.
 */
typedef struct pglist_data {
	struct zone	node_zones[MAX_NR_ZONES];
} pg_data_t;

extern pg_data_t linux_numa_node0;

#define NODE_DATA(nid)	(&linux_numa_node0)

#endif

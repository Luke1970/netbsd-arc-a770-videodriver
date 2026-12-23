/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/numa.h - NetBSD non-NUMA shim for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see
 * notes/fase2-ttm-shim-gap.md and notes/route-A-werkplan.md.
 *
 * Upstream reference: Linux include/linux/numa.h.
 *
 * NetBSD's uvm does not model NUMA nodes, so the whole machine is treated as a
 * single memory node (node 0). The TTM page pool (drm/ttm/ttm_pool.c) uses
 * these to size per-node arrays and to pick a node id; with one node every id
 * collapses to 0, so the per-node arrays have a single valid slot.
 *
 * Unlike the earlier throwaway probe stubs, this header is intended to become
 * part of NetBSD's drm2 Linux-compat shim as-is.
 */
#ifndef _LINUX_NUMA_H_
#define _LINUX_NUMA_H_

/* "no particular node" sentinel (Linux: NUMA_NO_NODE == -1). */
#define NUMA_NO_NODE		(-1)

/* Single-node system: exactly one node, id 0. */
#define MAX_NUMNODES		1
#define numa_node_id()		0
#define first_online_node	0

struct device;
struct page;

/*
 * Node of a device / of a page. Single-node system:
 *   - dev_to_node() returns NUMA_NO_NODE, matching Linux on a device with no
 *     node affinity; callers (e.g. ttm_device.c) normalise that to a real id.
 *   - page_to_nid() returns 0 (the only node).
 */
static inline int
dev_to_node(struct device *dev)
{
	return NUMA_NO_NODE;
}

static inline int
page_to_nid(const struct page *page)
{
	return 0;
}

#endif /* _LINUX_NUMA_H_ */

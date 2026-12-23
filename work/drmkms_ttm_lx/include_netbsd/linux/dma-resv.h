/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/dma-resv.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/dma-resv.h (the older exclusive/shared +_rcu API)
 * via #include_next and adds the Linux 6.x "usage" API the new TTM bo layer
 * uses: the dma_resv_usage enum, the unified add/reserve/wait/test functions,
 * and the unlocked fence iterator. Prototypes only; implementations map onto
 * NetBSD's existing reservation primitives in the glue C file.
 * Upstream reference: Linux include/linux/dma-resv.h.
 */
#ifndef _TTMSHIM_LINUX_DMA_RESV_H_
#define _TTMSHIM_LINUX_DMA_RESV_H_

#include_next <linux/dma-resv.h>

struct dma_fence;

/*
 * Fence "usage" levels, strongest first. Replaces the old exclusive/shared
 * split: KERNEL > WRITE > READ > BOOKKEEP. Upstream: enum dma_resv_usage.
 */
enum dma_resv_usage {
	DMA_RESV_USAGE_KERNEL,
	DMA_RESV_USAGE_WRITE,
	DMA_RESV_USAGE_READ,
	DMA_RESV_USAGE_BOOKKEEP,
};

int dma_resv_reserve_fences(struct dma_resv *obj, unsigned int num_fences);
void dma_resv_add_fence(struct dma_resv *obj, struct dma_fence *fence,
    enum dma_resv_usage usage);
long dma_resv_wait_timeout(struct dma_resv *obj, enum dma_resv_usage usage,
    bool intr, unsigned long timeout);
bool dma_resv_test_signaled(struct dma_resv *obj, enum dma_resv_usage usage);

/* Unlocked fence iterator. */
struct dma_resv_iter {
	struct dma_resv		*obj;
	enum dma_resv_usage	usage;
	struct dma_fence	*fence;
	enum dma_resv_usage	fence_usage;
	unsigned int		index;
	struct dma_fence	**fences;	/* snapshot, referenced */
	unsigned int		nfences;
};

void dma_resv_iter_begin(struct dma_resv_iter *cursor, struct dma_resv *obj,
    enum dma_resv_usage usage);
void dma_resv_iter_end(struct dma_resv_iter *cursor);
struct dma_fence *dma_resv_iter_first_unlocked(struct dma_resv_iter *cursor);
struct dma_fence *dma_resv_iter_next_unlocked(struct dma_resv_iter *cursor);

#define dma_resv_for_each_fence_unlocked(cursor, fence)			\
	for ((fence) = dma_resv_iter_first_unlocked(cursor); (fence);	\
	     (fence) = dma_resv_iter_next_unlocked(cursor))

#endif /* _TTMSHIM_LINUX_DMA_RESV_H_ */

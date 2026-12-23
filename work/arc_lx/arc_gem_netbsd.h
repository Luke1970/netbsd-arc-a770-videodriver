/*
 * arc_gem_netbsd.h - /dev/arc3d: the part of Linux's i915 interface that Mesa's iris
 * driver needs on the Arc. Included by arc_lx_netbsd.c after arc_rcs_netbsd.h.
 *
 * Structures and numbers: Linux include/uapi/drm/i915_drm.h (copy in
 * third-party/mesa-24.0.9) and drm.h. Page tables: gen8_ppgtt.c
 * (gen12_pte_encode, xehpsdv_ppgtt_insert_huge).
 *
 * Every open file has one address space. Buffers must be placed by the program
 * (EXEC_OBJECT_PINNED); there are no relocations. EXECBUFFER2 only queues the
 * batch (arc_sched_netbsd.h); buffers, syncobjs and contexts remember the number of the
 * last batch that uses them. One lock covers everything here. It may be held
 * while waiting for the GPU, but only in rare cases.
 */
#include <sys/conf.h>
#include <sys/condvar.h>
#include <sys/file.h>
#include <sys/filedesc.h>
#include <sys/mutex.h>
#include <sys/stat.h>
#include <uvm/uvm.h>
#include <uvm/uvm_object.h>
#include <uvm/uvm_fault.h>

#include <drm/drm.h>
#include <drm-uapi/i915_drm.h>

#define	GEM_GGTT	(ARC_GGTT_SLOT + 0x18000000)	/* the contexts */
#define	GEM_MAXCTX	64
#define	GEM_MAXH	65536
#define	GEM_VA		((1ULL << 48) - 1)
#define	GEM_MMAP_SHIFT	36			/* offset: handle, position */
#define	SZ_PT		((size_t)PAGE_SIZE)
/* pmap_enter is a weak alias of this, which the module loader cannot find. */
int	pmap_enter_default(pmap_t, vaddr_t, paddr_t, vm_prot_t, u_int);
#define	pmap_enter	pmap_enter_default
#ifndef DRM_IOCTL_NR
#define	DRM_IOCTL_NR(c)	((unsigned int)(c) & 0xff)
#endif

struct gem_bo {
	struct uvm_object uobj;		/* first; holds the reference count */
	size_t		size;
	struct ttm_buffer_object *bo;	/* video memory, or: */
	bus_dma_segment_t *segs;	/* system memory */
	int		nsegs, maxsegs;
	volatile uint64_t seq;		/* last batch that uses it */
};

/* A handle: one program's use of a buffer, and where its GPU sees it. */
struct gem_ref {
	struct gem_bo	*b;
	bool		bound;
	uint64_t	va;		/* valid if bound */
	uint64_t	seq;		/* last batch of this program */
	LIST_ENTRY(gem_ref) link;	/* in the address space */
};

/* A page table, or the shadow of it: VRAM is slow to read. */
struct gem_pt {
	uint64_t	pa;
	volatile uint64_t *va;
	struct gem_pt	*child[512];
};

struct gem_chunk {
	struct ttm_buffer_object *bo;
	volatile uint8_t *va;
	size_t		used;
	SLIST_ENTRY(gem_chunk) link;
};

struct gem_ctx {
	struct rcs_ctx	x;
	struct ttm_buffer_object *bo;
	unsigned int	slot;
	volatile bool	banned;
	bool		copy[I915_EXEC_RING_MASK + 1];
	bool		engines;
	uint64_t	seq;		/* its last batch */
};

struct gem_sync {
	bool		signalled;
	uint64_t	seq;		/* or: the batch that signals it */
};
#define	GEM_AHEAD	8		/* batches a program may have queued */

struct gem_file {
	SLIST_HEAD(, gem_chunk) chunks;
	struct gem_pt	*root;
	uint64_t	scratch[4];	/* [0]: page; [n]: table of level n - 1 */
	LIST_HEAD(, gem_ref) bound;
	void		**h[3];		/* handle tables: buffers, contexts, */
	unsigned int	nh[3];		/* syncobjs */
	volatile uint64_t recent[GEM_AHEAD];	/* its last batches */
	unsigned int	nrecent;
	volatile uint64_t vbl;		/* ARCVBL_ARM */
	uint64_t	seq;
};
enum { H_BO, H_CTX, H_SYNC };

static struct {
	kmutex_t	lock;
	kcondvar_t	cv;		/* a syncobj was signalled or used */
	bool		up;
	devmajor_t	bmaj, cmaj;
	unsigned int	users;
	volatile unsigned int nbo;
	uint64_t	sysbytes;	/* system memory in buffers */
	uint64_t	saved[GEM_MAXCTX * X_BYTES / 4096];
	struct gem_ctx	*slots[GEM_MAXCTX];
} gem;

static void gem_vram_free(struct ttm_buffer_object *);

/* ---- buffers ------------------------------------------------------------ */

static void
gem_bo_free(struct gem_bo *b)
{
	if (b->bo != NULL)
		gem_vram_free(b->bo);
	if (b->segs != NULL) {
		if (b->nsegs > 0) {
			bus_dmamem_free(arc.dmat, b->segs, b->nsegs);
			atomic_add_64(&gem.sysbytes, -(int64_t)b->size);
		}
		kmem_free(b->segs, b->maxsegs * sizeof(*b->segs));
	}
	uvm_obj_destroy(&b->uobj, true);
	kmem_free(b, sizeof(*b));
	atomic_dec_uint(&gem.nbo);
}

static void
gem_bo_reference(struct uvm_object *u)
{
	atomic_inc_uint(&u->uo_refs);
}

static void
gem_bo_detach(struct uvm_object *u)
{
	membar_release();
	if (atomic_dec_uint_nv(&u->uo_refs) > 0)
		return;
	membar_acquire();
	gem_bo_free(container_of(u, struct gem_bo, uobj));
}

/* Physical address at an offset, and how many bytes follow without a gap. */
static paddr_t
gem_bo_pa(struct gem_bo *b, size_t off, size_t *run)
{
	int i;

	if (b->bo != NULL) {
		struct i915_ttm_buddy_resource *br =
		    to_ttm_buddy_resource(b->bo->resource);
		struct drm_buddy_block *k;

		list_for_each_entry(k, &br->blocks, link) {
			size_t sz = drm_buddy_block_size(br->mm, k);

			if (off < sz) {
				*run = sz - off;
				return drm_buddy_block_offset(k) + off;
			}
			off -= sz;
		}
	} else {
		for (i = 0; i < b->nsegs; i++) {
			if (off < b->segs[i].ds_len) {
				*run = b->segs[i].ds_len - off;
				return b->segs[i].ds_addr + off;
			}
			off -= b->segs[i].ds_len;
		}
	}
	panic("%s: outside the buffer", __func__);
}

static int
gem_bo_fault(struct uvm_faultinfo *ufi, vaddr_t vaddr, struct vm_page **pps,
    int npages, int centeridx, vm_prot_t access_type, int flags)
{
	struct vm_map_entry *entry = ufi->entry;
	struct uvm_object *u = entry->object.uvm_obj;
	struct gem_bo *b = container_of(u, struct gem_bo, uobj);
	const vm_prot_t prot = entry->protection;
	size_t off = entry->offset + (vaddr - entry->start), run;
	int i, err = UVM_ET_ISCOPYONWRITE(entry) ? EIO : 0;
	paddr_t pa;

	for (i = 0; i < npages && err == 0; i++, off += PAGE_SIZE,
	    vaddr += PAGE_SIZE) {
		if (((flags & PGO_ALLPAGES) == 0 && i != centeridx) ||
		    pps[i] == PGO_DONTCARE)
			continue;
		if (off >= b->size) {
			err = i == centeridx ? EIO : 0;
			continue;
		}
		pa = gem_bo_pa(b, off, &run);
		if (b->bo != NULL)
			pa += arc.vram_pa;
		if (pmap_enter(ufi->orig_map->pmap, vaddr, pa, prot,
		    PMAP_CANFAIL | prot |
		    (b->bo != NULL ? PMAP_WRITE_COMBINE : 0)) != 0)
			err = ENOMEM;
	}
	pmap_update(ufi->orig_map->pmap);
	uvmfault_unlockall(ufi, entry->aref.ar_amap, u);
	return err;
}

static const struct uvm_pagerops gem_bo_ops = {
	.pgo_reference = gem_bo_reference,
	.pgo_detach = gem_bo_detach,
	.pgo_fault = gem_bo_fault,
};

static struct ttm_buffer_object *
gem_vram(size_t size, bool contig, int *errp)
{
	struct ttm_buffer_object *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	struct ttm_placement pl = mkpl(contig ? &pl_contig : &pl_vram);

	bo->base.size = size;
	dma_resv_init(&bo->base._resv);
	drm_vma_node_reset(&bo->base.vma_node);
	atomic_inc_uint(&arc.live);
	/* 64 KiB: the smallest page the GPU uses for local memory. */
	*errp = -ttm_bo_init_validate(&arc.bdev, bo, ttm_bo_type_kernel, &pl,
	    SZ_64K / PAGE_SIZE, false, NULL, NULL, arc_bo_destroy);
	if (*errp)
		return NULL;
	/* There is no eviction yet: page tables point to it. */
	ttm_bo_reserve(bo, false, false, NULL);
	ttm_bo_pin(bo);
	ttm_bo_unreserve(bo);
	return bo;
}

static void
gem_vram_free(struct ttm_buffer_object *bo)
{
	ttm_bo_reserve(bo, false, false, NULL);
	ttm_bo_unpin(bo);
	ttm_bo_unreserve(bo);
	ttm_bo_put(bo);
}

/* A new buffer, filled with zeroes. */
static int
gem_bo_new(uint64_t size, bool vram, struct gem_bo **bp)
{
	struct gem_bo *b;
	size_t off, run;
	void *va;
	int err;

	if (size == 0 || size > arc.vram_size)
		return EINVAL;
	size = roundup2(size, vram ? SZ_64K : PAGE_SIZE);
	b = kmem_zalloc(sizeof(*b), KM_SLEEP);
	uvm_obj_init(&b->uobj, &gem_bo_ops, true, 1);
	atomic_inc_uint(&gem.nbo);
	b->size = size;
	if (vram) {
		b->bo = gem_vram(size, false, &err);
		if (err)
			goto fail;
		for (off = 0; off < size; off += PAGE_SIZE) {
			va = io_mapping_map_local_wc(&arc.iomap,
			    gem_bo_pa(b, off, &run));
			memset(va, 0, PAGE_SIZE);
			io_mapping_unmap_local(va);
		}
		wmb();
	} else {
		if (gem.sysbytes + size > ctob((uint64_t)physmem) / 2) {
			err = ENOMEM;
			goto fail;
		}
		b->maxsegs = size / PAGE_SIZE;
		b->segs = kmem_alloc(b->maxsegs * sizeof(*b->segs), KM_SLEEP);
		err = bus_dmamem_alloc(arc.dmat, size, PAGE_SIZE, 0, b->segs,
		    b->maxsegs, &b->nsegs, BUS_DMA_WAITOK);
		if (err) {
			b->nsegs = 0;
			goto fail;
		}
		atomic_add_64(&gem.sysbytes, size);
		err = bus_dmamem_map(arc.dmat, b->segs, b->nsegs, size, &va,
		    BUS_DMA_WAITOK);
		if (err)
			goto fail;
		memset(va, 0, size);
		bus_dmamem_unmap(arc.dmat, va, size);
	}
	*bp = b;
	return 0;
fail:
	gem_bo_free(b);
	return err;
}

/* ---- handles ------------------------------------------------------------ */

static void *
h_get(struct gem_file *f, int t, uint32_t h)
{
	return h > 0 && h < f->nh[t] ? f->h[t][h] : NULL;
}

static int
h_new(struct gem_file *f, int t, void *p, uint32_t *hp)
{
	unsigned int i, n = f->nh[t];
	void **nt;

	for (i = 1; i < n; i++)
		if (f->h[t][i] == NULL)
			break;
	if (i >= n) {
		if (n >= GEM_MAXH)
			return EMFILE;
		n = MAX(n * 2, 64);
		nt = kmem_zalloc(n * sizeof(void *), KM_SLEEP);
		if (f->nh[t] > 0) {
			memcpy(nt, f->h[t], f->nh[t] * sizeof(void *));
			kmem_free(f->h[t], f->nh[t] * sizeof(void *));
		}
		i = MAX(f->nh[t], 1);
		f->h[t] = nt;
		f->nh[t] = n;
	}
	f->h[t][i] = p;
	*hp = i;
	return 0;
}

/* ---- address spaces ----------------------------------------------------- */

static int
pt_page(struct gem_file *f, uint64_t *pa, volatile uint64_t **va, size_t size)
{
	struct gem_chunk *c = SLIST_FIRST(&f->chunks);
	int err;

	if (c == NULL || roundup2(c->used, size) + size > SZ_2M) {
		c = kmem_zalloc(sizeof(*c), KM_SLEEP);
		c->bo = gem_vram(SZ_2M, true, &err);
		if (err) {
			kmem_free(c, sizeof(*c));
			return err;
		}
		c->va = ioremap_wc(arc.vram_pa +
		    arc_res_offset(c->bo->resource, 0), SZ_2M);
		SLIST_INSERT_HEAD(&f->chunks, c, link);
		if (c->va == NULL)
			panic("%s: ioremap", __func__);
	}
	c->used = roundup2(c->used, size);
	*pa = arc_res_offset(c->bo->resource, 0) + c->used;
	*va = (volatile uint64_t *)(c->va + c->used);
	c->used += size;
	return 0;
}

static void
pt_fill(volatile uint64_t *va, uint64_t e)
{
	unsigned int i;

	for (i = 0; i < 512; i++)
		va[i] = e;
}

/* The table below "p" (level 3 = root, 0 = pages); made when missing. */
static struct gem_pt *
pt_child(struct gem_file *f, struct gem_pt *p, unsigned int i, int level)
{
	struct gem_pt *t = p->child[i];

	if (t != NULL)
		return t;
	t = kmem_zalloc(sizeof(*t), KM_SLEEP);
	if (pt_page(f, &t->pa, &t->va, SZ_PT) != 0) {
		kmem_free(t, sizeof(*t));
		return NULL;
	}
	pt_fill(t->va, f->scratch[level]);
	wmb();
	p->child[i] = t;
	p->va[i] = t->pa | 3;
	return t;
}

/*
 * Write the entries for a range, or with b == NULL, point them to the scratch
 * page. Clearing visits the same tables, which exist by then.
 */
static int
gem_map(struct gem_file *f, uint64_t va, size_t size, struct gem_bo *b)
{
	struct gem_pt *pd, *pt;
	uint64_t e = 0, pa = 0;
	size_t off = 0, run = 0, step;
	unsigned int i, n;

	while (off < size) {
		pd = pt_child(f, f->root, va >> 39 & 511, 2);
		if (pd != NULL)
			pd = pt_child(f, pd, va >> 30 & 511, 1);
		if (pd == NULL)
			return ENOMEM;
		n = va >> 21 & 511;
		if (b != NULL) {
			pa = gem_bo_pa(b, off, &run);
			/* Local: uncached (PAT 3); system: write-back, snooped. */
			e = pa | 3 | (b->bo != NULL ? __BIT(11) | __BIT(3) |
			    __BIT(4) : 0);
		}
		if (((va | pa) & (SZ_2M - 1)) == 0 && size - off >= SZ_2M &&
		    (b == NULL || (b->bo != NULL && run >= SZ_2M))) {
			if (b != NULL)
				pd->va[n] = e | __BIT(7);
			else {
				pt = pd->child[n];
				if (pt != NULL)
					pt_fill(pt->va, f->scratch[0]);
				pd->va[n] = pt != NULL ? pt->pa | 3 :
				    f->scratch[1];
			}
			step = SZ_2M;
		} else {
			pt = pt_child(f, pd, n, 0);
			if (pt == NULL)
				return ENOMEM;
			step = PAGE_SIZE;
			if (((va | pa) & (SZ_64K - 1)) == 0 &&
			    size - off >= SZ_64K &&
			    (b == NULL || run >= SZ_64K)) {
				step = SZ_64K;
				e |= __BIT(8);		/* GEN12_PTE_PS64 */
			} else
				KASSERT(b == NULL || b->bo == NULL);
			for (i = 0; i < step / PAGE_SIZE; i++)
				pt->va[(va >> 12 & 511) + i] = b == NULL ?
				    f->scratch[0] : e + i * PAGE_SIZE;
		}
		va += step;
		off += step;
	}
	return 0;
}

static void
gem_unbind(struct gem_file *f, struct gem_ref *r)
{
	if (!r->bound)
		return;
	/* The GPU may still be using it. Callers try to wait before this. */
	(void)asched_wait(r->seq, -1, false);
	(void)gem_map(f, r->va, r->b->size, NULL);
	LIST_REMOVE(r, link);
	r->bound = false;
}

static int
gem_bind(struct gem_file *f, struct gem_ref *r, uint64_t va)
{
	struct gem_ref *o, *next;
	struct gem_bo *b = r->b;
	int err;

	if (r->bound && r->va == va)
		return 0;
	if ((va & ((b->bo != NULL ? SZ_64K : PAGE_SIZE) - 1)) != 0 ||
	    va + b->size > GEM_VA)
		return EINVAL;
	gem_unbind(f, r);
	LIST_FOREACH_SAFE(o, &f->bound, link, next)
		if (o->va < va + b->size && va < o->va + o->b->size)
			gem_unbind(f, o);
	r->va = va;
	r->bound = true;
	LIST_INSERT_HEAD(&f->bound, r, link);
	err = gem_map(f, va, b->size, b);
	if (err)
		gem_unbind(f, r);
	return err;
}

/* A new handle; takes over the caller's reference, also on failure. */
static int
gem_ref_new(struct gem_file *f, struct gem_bo *b, uint32_t *hp)
{
	struct gem_ref *r = kmem_zalloc(sizeof(*r), KM_SLEEP);
	int err;

	r->b = b;
	err = h_new(f, H_BO, r, hp);
	if (err) {
		gem_bo_detach(&b->uobj);
		kmem_free(r, sizeof(*r));
	}
	return err;
}

/* ---- buffers as file descriptors ----------------------------------------- */

static int
gem_buf_close(struct file *fp)
{
	struct gem_bo *b = fp->f_data;

	fp->f_data = NULL;
	gem_bo_detach(&b->uobj);
	return 0;
}

static int
gem_buf_mmap(struct file *fp, off_t *offp, size_t len, int prot, int *flagsp,
    int *advicep, struct uvm_object **uobjp, int *maxprotp)
{
	struct gem_bo *b = fp->f_data;

	if (*offp < 0 || (size_t)*offp > b->size ||
	    roundup2(len, PAGE_SIZE) > b->size - *offp)
		return EINVAL;
	gem_bo_reference(&b->uobj);
	*uobjp = &b->uobj;
	*maxprotp = prot;
	*advicep = UVM_ADV_RANDOM;
	return 0;
}

static int
gem_buf_stat(struct file *fp, struct stat *st)
{
	struct gem_bo *b = fp->f_data;

	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFREG | 0600;
	st->st_size = b->size;
	st->st_ino = (uintptr_t)b >> 4;
	return 0;
}

/* Programs ask for the size with SEEK_END. */
static int
gem_buf_seek(struct file *fp, off_t delta, int whence, off_t *newp, int flags)
{
	struct gem_bo *b = fp->f_data;

	if (delta != 0 || (whence != SEEK_END && whence != SEEK_SET))
		return EINVAL;
	if (newp != NULL)
		*newp = whence == SEEK_END ? b->size : 0;
	return 0;
}

static int
gem_buf_ioctl(struct file *fp, u_long cmd, void *d)
{
	struct gem_bo *b = fp->f_data;

	if (cmd == ARCBUFIO_WAIT)
		return asched_wait(b->seq, -1, true);
	return cmd == FIONBIO || cmd == FIOASYNC ? 0 : ENOTTY;
}

static const struct fileops gem_buf_fileops = {
	.fo_name = "arcbuf",
	.fo_read = fbadop_read,
	.fo_write = fbadop_write,
	.fo_ioctl = gem_buf_ioctl,
	.fo_fcntl = fnullop_fcntl,
	.fo_poll = fnullop_poll,
	.fo_stat = gem_buf_stat,
	.fo_close = gem_buf_close,
	.fo_kqfilter = fnullop_kqfilter,
	.fo_restart = fnullop_restart,
	.fo_mmap = gem_buf_mmap,
	.fo_seek = gem_buf_seek,
};

static int
gem_export(struct gem_file *f, struct drm_prime_handle *a)
{
	struct gem_ref *r = h_get(f, H_BO, a->handle);
	struct file *fp;
	int fd, err;

	if (r == NULL)
		return ENOENT;
	err = fd_allocfile(&fp, &fd);
	if (err)
		return err;
	gem_bo_reference(&r->b->uobj);
	fp->f_type = DTYPE_MISC;
	fp->f_flag = FREAD | FWRITE;
	fp->f_ops = &gem_buf_fileops;
	fp->f_data = r->b;
	fd_set_exclose(curlwp, fd, true);
	fd_affix(curproc, fp, fd);
	a->fd = fd;
	return 0;
}

static int
gem_import(struct gem_file *f, struct drm_prime_handle *a)
{
	struct file *fp = fd_getfile(a->fd);
	struct gem_ref *r;
	struct gem_bo *b;
	unsigned int i;
	int err = 0;

	if (fp == NULL)
		return EBADF;
	if (fp->f_ops != &gem_buf_fileops) {
		fd_putfile(a->fd);
		return EINVAL;
	}
	b = fp->f_data;
	/* The same buffer has the same handle, or batches would list it twice. */
	for (i = 1; i < f->nh[H_BO]; i++) {
		r = f->h[H_BO][i];
		if (r != NULL && r->b == b)
			break;
	}
	if (i < f->nh[H_BO])
		a->handle = i;
	else {
		gem_bo_reference(&b->uobj);
		err = gem_ref_new(f, b, &a->handle);
	}
	fd_putfile(a->fd);
	return err;
}

static void
pt_free(struct gem_pt *t)
{
	unsigned int i;

	for (i = 0; i < 512; i++)
		if (t->child[i] != NULL)
			pt_free(t->child[i]);
	kmem_free(t, sizeof(*t));
}

static void
vm_fini(struct gem_file *f)
{
	struct gem_chunk *c;

	if (f->root != NULL)
		pt_free(f->root);
	while ((c = SLIST_FIRST(&f->chunks)) != NULL) {
		SLIST_REMOVE_HEAD(&f->chunks, link);
		iounmap(__UNVOLATILE(c->va));
		gem_vram_free(c->bo);
		kmem_free(c, sizeof(*c));
	}
}

static int
vm_init(struct gem_file *f)
{
	volatile uint64_t *va;
	uint64_t pa;
	unsigned int i;
	int err;

	/* What no buffer covers reads as zero, as with Linux. */
	err = pt_page(f, &pa, &va, SZ_64K);
	if (err)
		return err;
	memset(__UNVOLATILE(va), 0, SZ_64K);
	f->scratch[0] = pa | 3 | __BIT(11) | __BIT(3) | __BIT(4);
	for (i = 1; i < 4; i++) {
		err = pt_page(f, &pa, &va, SZ_PT);
		if (err)
			return err;
		pt_fill(va, f->scratch[i - 1]);
		f->scratch[i] = pa | 3;
	}
	f->root = kmem_zalloc(sizeof(*f->root), KM_SLEEP);
	err = pt_page(f, &f->root->pa, &f->root->va, SZ_PT);
	if (err)
		return err;
	pt_fill(f->root->va, f->scratch[3]);
	wmb();
	return 0;
}

/* ---- contexts ----------------------------------------------------------- */

/*
 * After this the engine has saved, and forgotten, every other context: it is
 * running, or has run, the driver's own one.
 */
static void
gem_quiesce(void)
{
	asched_hold();
	rcs_begin(&rcs.k);
	if (rcs_run(&rcs.k, 1000) != 0) {
		printf("arc: gem: engine does not answer; reset\n");
		rcs_context(&rcs.k);
		rcs.k.tail = rcs.k.seqno = 0;
		XREF(&rcs.k, X_FENCE) = 0;
		(void)rcs_engine_init();
	}
	asched_release();
}

static void
gem_ctx_free(struct gem_ctx *c)
{
	const uint32_t gg = GEM_GGTT + c->slot * X_BYTES;
	unsigned int i;

	(void)asched_wait(c->seq, -1, false);
	gem_quiesce();
	for (i = 0; i < X_BYTES / PAGE_SIZE; i++)
		ggtt_write(gg + i * PAGE_SIZE,
		    gem.saved[c->slot * (X_BYTES / PAGE_SIZE) + i]);
	ggtt_flush(gg);
	iounmap(__UNVOLATILE(c->x.va));
	gem_vram_free(c->bo);
	gem.slots[c->slot] = NULL;
	kmem_free(c, sizeof(*c));
}

static int
gem_ctx_new(struct gem_file *f, struct gem_ctx **cp)
{
	struct gem_ctx *c;
	uint64_t pa;
	unsigned int i, s;
	uint32_t gg;
	int err;

	for (s = 0; s < GEM_MAXCTX && gem.slots[s] != NULL; s++)
		continue;
	if (s == GEM_MAXCTX)
		return ENOSPC;
	c = kmem_zalloc(sizeof(*c), KM_SLEEP);
	c->bo = gem_vram(X_BYTES, true, &err);
	if (err)
		goto fail;
	pa = arc_res_offset(c->bo->resource, 0);
	c->x.va = ioremap_wc(arc.vram_pa + pa, X_BYTES);
	if (c->x.va == NULL) {
		gem_vram_free(c->bo);
		err = ENOMEM;
		goto fail;
	}
	memset(__UNVOLATILE(c->x.va), 0, X_BYTES);
	gg = GEM_GGTT + s * X_BYTES;
	for (i = 0; i < X_BYTES / PAGE_SIZE; i++) {
		gem.saved[s * (X_BYTES / PAGE_SIZE) + i] =
		    ggtt_read(gg + i * PAGE_SIZE);
		ggtt_write(gg + i * PAGE_SIZE, (pa + i * PAGE_SIZE) |
		    GGTT_PRESENT | GGTT_LM);
	}
	ggtt_flush(gg);
	c->slot = s;
	c->x.gg = gg;
	c->x.pml4 = f->root->pa;
	c->x.id = 3 + s;
	gem.slots[s] = c;
	rcs_context(&c->x);
	asched_hold();
	err = rcs_context_wa(&c->x);
	if (err)
		(void)rcs_engine_init();
	asched_release();
	if (err) {
		gem_ctx_free(c);
		return EIO;
	}
	*cp = c;
	return 0;
fail:
	kmem_free(c, sizeof(*c));
	return err;
}

static int
gem_ctx_param(struct gem_ctx *c, const struct drm_i915_gem_context_param *p)
{
	struct i915_engine_class_instance e[I915_EXEC_RING_MASK + 1];
	unsigned int i, n;
	int err;

	switch (p->param) {
	case I915_CONTEXT_PARAM_RECOVERABLE:
	case I915_CONTEXT_PARAM_PRIORITY:
		return 0;
	case I915_CONTEXT_PARAM_VM:
		return p->value == 1 ? 0 : ENOENT;
	case I915_CONTEXT_PARAM_PROTECTED_CONTENT:
		return p->value ? ENODEV : 0;
	case I915_CONTEXT_PARAM_ENGINES:
		if (p->size < sizeof(uint64_t) ||
		    (p->size - sizeof(uint64_t)) % sizeof(e[0]) != 0)
			return EINVAL;
		n = (p->size - sizeof(uint64_t)) / sizeof(e[0]);
		if (n > __arraycount(e))
			return EINVAL;
		err = copyin((char *)(uintptr_t)p->value + sizeof(uint64_t), e,
		    n * sizeof(e[0]));
		for (i = 0; i < n && err == 0; i++) {
			if (e[i].engine_instance != 0 ||
			    (e[i].engine_class != I915_ENGINE_CLASS_RENDER &&
			    e[i].engine_class != I915_ENGINE_CLASS_COPY))
				return EINVAL;
			c->copy[i] = e[i].engine_class ==
			    I915_ENGINE_CLASS_COPY;
		}
		c->engines = true;
		return err;
	default:
		return EINVAL;
	}
}

/* ---- running a batch ----------------------------------------------------- */

static int
gem_exec(struct gem_file *f, struct drm_i915_gem_execbuffer2 *a)
{
	const unsigned int ring = a->flags & I915_EXEC_RING_MASK;
	struct drm_i915_gem_exec_object2 *o = NULL;
	struct drm_i915_gem_exec_fence *fe = NULL;
	struct gem_ctx *c = h_get(f, H_CTX, a->rsvd1 & 0xffffffff);
	const size_t on = a->buffer_count;
	const size_t fn = a->flags & I915_EXEC_FENCE_ARRAY ?
	    a->num_cliprects : 0;
	struct gem_sync *sy;
	struct gem_ref *r;
	uint64_t start, seq;
	unsigned int i;
	int err;

	if (c == NULL)
		return ENOENT;
	if (c->banned)
		return EIO;
	if (on == 0 || on > GEM_MAXH || fn > GEM_MAXH ||
	    !(a->flags & I915_EXEC_NO_RELOC) || (a->flags &
	    (I915_EXEC_FENCE_IN | I915_EXEC_FENCE_OUT | I915_EXEC_SECURE |
	    I915_EXEC_USE_EXTENSIONS)))
		return EINVAL;
	if (c->engines ? c->copy[ring] : ring == I915_EXEC_BLT) {
		printf("arc: gem: batch for the copy engine refused\n");
		return EINVAL;
	}
	o = kmem_alloc(on * sizeof(*o), KM_SLEEP);
	err = copyin((void *)(uintptr_t)a->buffers_ptr, o, on * sizeof(*o));
	if (err)
		goto out;
	if (fn > 0) {
		fe = kmem_alloc(fn * sizeof(*fe), KM_SLEEP);
		err = copyin((void *)(uintptr_t)a->cliprects_ptr, fe,
		    fn * sizeof(*fe));
		if (err)
			goto out;
	}
	for (i = 0; i < fn; i++) {
		sy = h_get(f, H_SYNC, fe[i].handle);
		if (sy == NULL || ((fe[i].flags & I915_EXEC_FENCE_WAIT) &&
		    !sy->signalled && sy->seq == 0)) {
			err = sy == NULL ? ENOENT : EINVAL;
			goto out;
		}
	}
	for (i = 0; i < on; i++) {
		r = h_get(f, H_BO, o[i].handle);
		if (r == NULL || o[i].relocation_count != 0 ||
		    !(o[i].flags & EXEC_OBJECT_PINNED)) {
			err = r == NULL ? ENOENT : EINVAL;
			goto out;
		}
		err = gem_bind(f, r, o[i].offset & GEM_VA);
		if (err)
			goto out;
	}
	i = a->flags & I915_EXEC_BATCH_FIRST ? 0 : on - 1;
	r = h_get(f, H_BO, o[i].handle);
	start = r->va + a->batch_start_offset;
	if ((start & 7) || a->batch_start_offset >= r->b->size ||
	    a->batch_len > r->b->size - a->batch_start_offset ||
	    !r->bound) {
		err = EINVAL;
		goto out;
	}
	wmb();
	(void)f->root->va[0];		/* the page tables reach VRAM first */
	seq = asched_add(&c->x, &c->banned, start);
	c->seq = f->seq = seq;
	f->recent[f->nrecent++ % GEM_AHEAD] = seq;
	for (i = 0; i < on; i++) {
		r = h_get(f, H_BO, o[i].handle);
		r->seq = r->b->seq = seq;
	}
	for (i = 0; i < fn; i++) {
		if (!(fe[i].flags & I915_EXEC_FENCE_SIGNAL))
			continue;
		sy = h_get(f, H_SYNC, fe[i].handle);
		sy->signalled = false;
		sy->seq = seq;
	}
	cv_broadcast(&gem.cv);
out:
	if (fe != NULL)
		kmem_free(fe, fn * sizeof(*fe));
	kmem_free(o, on * sizeof(*o));
	return err;
}

/* ---- questions ----------------------------------------------------------- */

static int
gem_getparam(int param, int *v)
{
	uint32_t r;

	switch (param) {
	case I915_PARAM_CHIPSET_ID:
		*v = 0x56a0;
		return 0;
	case I915_PARAM_REVISION:
		*v = 8;
		return 0;
	case I915_PARAM_MMAP_GTT_VERSION:
		*v = 4;
		return 0;
	case I915_PARAM_EU_TOTAL:
		*v = popcount32(rcs.dss) * popcount32(rcs.eu) * 2;
		return 0;
	case I915_PARAM_SLICE_MASK:
		*v = 1;
		return 0;
	case I915_PARAM_CS_TIMESTAMP_FREQUENCY:
		/* intel_gt_clock_utils.c, gen11_read_clock_frequency() */
		r = rd(0xd00);
		*v = (const int[]){ 24000000, 19200000, 38400000, 25000000 }
		    [r >> 3 & 3] >> (3 - (r >> 1 & 3));
		return 0;
	case I915_PARAM_HAS_CONTEXT_ISOLATION:
	case I915_PARAM_HAS_EXEC_SOFTPIN:
	case I915_PARAM_HAS_EXEC_NO_RELOC:
	case I915_PARAM_HAS_EXEC_HANDLE_LUT:
	case I915_PARAM_HAS_EXEC_BATCH_FIRST:
	case I915_PARAM_HAS_EXEC_FENCE_ARRAY:
	case I915_PARAM_HAS_EXEC_ASYNC:
	case I915_PARAM_HAS_EXEC_CAPTURE:
	case I915_PARAM_HAS_WAIT_TIMEOUT:
		*v = 1;
		return 0;
	case I915_PARAM_PXP_STATUS:
		return ENODEV;
	default:
		return EINVAL;
	}
}

/*
 * What Mesa must know of this card and cannot read itself: { key, length, value }.
 * Linux gets the table from the GuC firmware (intel_guc_hwconfig.c), which is not
 * used here. These are the values it gives for this card (8086:56a0, GuC 70.83.0),
 * without those that Mesa does not use; keys: Mesa, intel_hwconfig_types.h.
 * Without the table Mesa takes 768 KB of URB, 288 KB more than there is.
 */
static const uint32_t gem_hwconfig[] = {
	3, 1, 16,		/* EUs per dual subslice */
	15, 1, 8,		/* threads per EU */
	16, 1, 546,		/* threads: vertex */
	17, 1, 336,		/* geometry */
	18, 1, 336,		/* hull */
	19, 1, 546,		/* domain */
	21, 1, 192,		/* pixel */
	68, 1, 480,		/* URB, KB per slice */
	29, 1, 64,		/* URB entries, least and most: vertex */
	30, 1, 3832,
	33, 1, 0,		/* hull */
	34, 1, 1548,
	35, 1, 2,		/* geometry */
	36, 1, 1536,
	37, 1, 34,		/* domain */
	38, 1, 3576,
};

static int
gem_query(struct drm_i915_query_item *q)
{
	union {
		struct drm_i915_query_topology_info t;
		struct drm_i915_query_engine_info e;
		struct drm_i915_query_memory_regions m;
		uint8_t b[512];
	} *u;
	uint8_t *d;
	size_t n;
	unsigned int i;
	int err = 0;

	u = kmem_zalloc(sizeof(*u), KM_SLEEP);
	switch (q->query_id) {
	case DRM_I915_QUERY_TOPOLOGY_INFO:
	case DRM_I915_QUERY_GEOMETRY_SUBSLICES:
		/* One slice of 32, as intel_sseu.c describes this card. */
		u->t.max_slices = 1;
		u->t.max_subslices = 32;
		u->t.max_eus_per_subslice = 16;
		u->t.subslice_offset = 1;
		u->t.subslice_stride = 4;
		u->t.eu_offset = 5;
		u->t.eu_stride = 2;
		d = u->t.data;
		d[0] = 1;
		memcpy(d + 1, &rcs.dss, 4);
		for (i = 0; i < 32 * 16; i++)
			if ((rcs.dss >> (i / 16) & 1) &&
			    (rcs.eu >> (i % 16 / 2) & 1))
				d[5 + i / 8] |= 1 << (i % 8);
		n = sizeof(u->t) + 5 + 64;
		break;
	case DRM_I915_QUERY_ENGINE_INFO:
		/* No copy engine: Mesa then does everything with this one. */
		u->e.num_engines = 1;
		u->e.engines[0].engine.engine_class = I915_ENGINE_CLASS_RENDER;
		n = sizeof(u->e) + sizeof(u->e.engines[0]);
		break;
	case DRM_I915_QUERY_HWCONFIG_BLOB:
		CTASSERT(sizeof(gem_hwconfig) <= sizeof(*u));
		memcpy(u, gem_hwconfig, sizeof(gem_hwconfig));
		n = sizeof(gem_hwconfig);
		break;
	case DRM_I915_QUERY_MEMORY_REGIONS:
		u->m.num_regions = 2;
		u->m.regions[0].region.memory_class = I915_MEMORY_CLASS_SYSTEM;
		u->m.regions[0].probed_size = ctob((uint64_t)physmem) / 2;
		u->m.regions[0].unallocated_size = ~0ULL;
		u->m.regions[1].region.memory_class = I915_MEMORY_CLASS_DEVICE;
		u->m.regions[1].probed_size = arc.vram_size;
		u->m.regions[1].unallocated_size = ~0ULL;
		u->m.regions[1].probed_cpu_visible_size = arc.vram_size;
		u->m.regions[1].unallocated_cpu_visible_size = ~0ULL;
		n = sizeof(u->m) + 2 * sizeof(u->m.regions[0]);
		break;
	default:
		n = 0;
		q->length = -EINVAL;
		break;
	}
	KASSERT(n <= sizeof(*u));
	if (n > 0 && q->length != 0 && (size_t)q->length < n)
		q->length = -EINVAL;
	else if (n > 0) {
		if (q->length != 0)
			err = copyout(u, (void *)(uintptr_t)q->data_ptr, n);
		q->length = n;
	}
	kmem_free(u, sizeof(*u));
	return err;
}

static int
gem_sync_wait(struct gem_file *f, struct drm_syncobj_wait *w)
{
	struct timespec now;
	struct gem_sync *s;
	uint32_t *h, i, first = 0, n, none;
	uint64_t seq;
	int64_t left;
	bool all;
	int err;

	if (w->count_handles == 0 || w->count_handles > GEM_MAXH)
		return EINVAL;
	h = kmem_alloc(w->count_handles * sizeof(*h), KM_SLEEP);
	err = copyin((void *)(uintptr_t)w->handles, h,
	    w->count_handles * sizeof(*h));
	while (err == 0) {
		all = w->flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL;
		seq = 0;
		for (i = n = none = 0; i < w->count_handles; i++) {
			s = h_get(f, H_SYNC, h[i]);
			if (s == NULL) {
				err = ENOENT;
				break;
			}
			if (s->signalled || (s->seq != 0 &&
			    s->seq <= sched.done)) {
				if (n++ == 0)
					first = i;
			} else if (s->seq == 0)
				none++;
			else if (seq == 0 || (all ? s->seq > seq : s->seq < seq))
				seq = s->seq;
		}
		if (err || n == w->count_handles || (n > 0 && !all))
			break;
		if (none > 0 &&
		    !(w->flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT)) {
			err = EINVAL;		/* nothing was submitted */
			break;
		}
		nanouptime(&now);
		left = w->timeout_nsec - (now.tv_sec * 1000000000LL +
		    now.tv_nsec);
		if (left <= 0) {
			err = ETIME;
			break;
		}
		left = MIN(howmany(left, 1000000), 1000);
		if (seq != 0) {
			mutex_exit(&gem.lock);
			err = asched_wait(seq, left, true);
			mutex_enter(&gem.lock);
		} else
			err = cv_timedwait_sig(&gem.cv, &gem.lock,
			    MAX(1, mstohz(left)));
		if (err == EWOULDBLOCK)
			err = 0;
	}
	w->first_signaled = first;
	kmem_free(h, w->count_handles * sizeof(*h));
	return err;
}

/* ---- the device ---------------------------------------------------------- */

static int
gem_create_ext(struct gem_file *f, struct drm_i915_gem_create_ext *a)
{
	struct drm_i915_gem_create_ext_memory_regions r;
	struct drm_i915_gem_memory_class_instance m;
	struct i915_user_extension x;
	uint64_t p = a->extensions;
	struct gem_bo *b;
	bool vram = false;
	int err, n;

	for (n = 0; p != 0; p = x.next_extension) {
		if (n++ > 16)
			return E2BIG;
		err = copyin((void *)(uintptr_t)p, &x, sizeof(x));
		if (err)
			return err;
		if (x.name != I915_GEM_CREATE_EXT_MEMORY_REGIONS)
			return EINVAL;
		err = copyin((void *)(uintptr_t)p, &r, sizeof(r));
		if (err)
			return err;
		if (r.num_regions == 0)
			return EINVAL;
		/* The first one is what the program likes best. */
		err = copyin((void *)(uintptr_t)r.regions, &m, sizeof(m));
		if (err)
			return err;
		vram = m.memory_class == I915_MEMORY_CLASS_DEVICE;
	}
	err = gem_bo_new(a->size, vram, &b);
	if (err)
		return err;
	a->size = b->size;
	return gem_ref_new(f, b, &a->handle);
}

static int
gem_ctx_create(struct gem_file *f, struct drm_i915_gem_context_create_ext *a,
    bool ext)
{
	struct drm_i915_gem_context_create_ext_setparam s;
	uint64_t p = ext && (a->flags &
	    I915_CONTEXT_CREATE_FLAGS_USE_EXTENSIONS) ? a->extensions : 0;
	struct gem_ctx *c;
	int err, n;

	err = gem_ctx_new(f, &c);
	if (err)
		return err;
	for (n = 0; p != 0 && err == 0; p = s.base.next_extension) {
		err = n++ > 16 ? E2BIG :
		    copyin((void *)(uintptr_t)p, &s, sizeof(s));
		if (err == 0)
			err = s.base.name == I915_CONTEXT_CREATE_EXT_SETPARAM ?
			    gem_ctx_param(c, &s.param) : EINVAL;
	}
	if (err == 0)
		err = h_new(f, H_CTX, c, &a->ctx_id);
	if (err)
		gem_ctx_free(c);
	return err;
}

static int
gem_version(struct drm_version *v)
{
	static const char name[] = "i915", desc[] = "Arc A770 on NetBSD";
	int err = 0;

	v->version_major = 1;
	v->version_minor = 6;
	v->version_patchlevel = 0;
	if (v->name != NULL && v->name_len > 0)
		err = copyout(name, v->name, MIN(v->name_len, strlen(name)));
	if (err == 0 && v->desc != NULL && v->desc_len > 0)
		err = copyout(desc, v->desc, MIN(v->desc_len, strlen(desc)));
	v->name_len = strlen(name);
	v->desc_len = strlen(desc);
	v->date_len = 0;
	return err;
}

/*
 * "d" always has room for 128 bytes (STK_PARAMS in sys/kern/sys_generic.c),
 * more than any structure here, also when a program passes a smaller one.
 */
/* Called with the lock, waits without. */
static int
gem_wait_unlocked(uint64_t seq, int64_t ms)
{
	int err;

	if (seq <= sched.done)
		return 0;
	mutex_exit(&gem.lock);
	err = asched_wait(seq, ms, true);
	mutex_enter(&gem.lock);
	return err == EWOULDBLOCK ? ETIME : err;
}

static int
gem_ioctl_locked(struct gem_file *f, unsigned int nr, void *d)
{
	struct gem_sync *s;
	struct gem_ctx *c;
	struct gem_ref *r;
	uint32_t h;
	int v, err;

	switch (nr) {
	case DRM_IOCTL_NR(DRM_IOCTL_VERSION):
		return gem_version(d);
	case DRM_IOCTL_NR(DRM_IOCTL_GET_CAP): {
		struct drm_get_cap *a = d;

		a->value = a->capability == DRM_CAP_SYNCOBJ ? 1 :
		    a->capability == DRM_CAP_PRIME ?
		    DRM_PRIME_CAP_IMPORT | DRM_PRIME_CAP_EXPORT : 0;
		return 0;
	}
	case DRM_IOCTL_NR(DRM_IOCTL_GEM_CLOSE):
		h = ((struct drm_gem_close *)d)->handle;
		r = h_get(f, H_BO, h);
		if (r == NULL)
			return EINVAL;
		f->h[H_BO][h] = NULL;
		if (r->seq > sched.done) {
			mutex_exit(&gem.lock);
			(void)asched_wait(r->seq, -1, false);
			mutex_enter(&gem.lock);
		}
		gem_unbind(f, r);
		gem_bo_detach(&r->b->uobj);
		kmem_free(r, sizeof(*r));
		return 0;
	case DRM_IOCTL_NR(DRM_IOCTL_PRIME_HANDLE_TO_FD):
		return gem_export(f, d);
	case DRM_IOCTL_NR(DRM_IOCTL_PRIME_FD_TO_HANDLE):
		return gem_import(f, d);
	case DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_CREATE): {
		struct drm_syncobj_create *a = d;

		s = kmem_zalloc(sizeof(*s), KM_SLEEP);
		s->signalled = a->flags & DRM_SYNCOBJ_CREATE_SIGNALED;
		err = h_new(f, H_SYNC, s, &a->handle);
		if (err)
			kmem_free(s, sizeof(*s));
		return err;
	}
	case DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_DESTROY):
		h = ((struct drm_syncobj_destroy *)d)->handle;
		s = h_get(f, H_SYNC, h);
		if (s == NULL)
			return EINVAL;
		f->h[H_SYNC][h] = NULL;
		kmem_free(s, sizeof(*s));
		return 0;
	case DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_WAIT):
		return gem_sync_wait(f, d);
	case DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_SIGNAL):
	case DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_RESET): {
		struct drm_syncobj_array *a = d;
		unsigned int i;

		for (i = 0; i < a->count_handles; i++) {
			err = copyin((uint32_t *)(uintptr_t)a->handles + i, &h,
			    sizeof(h));
			if (err)
				return err;
			s = h_get(f, H_SYNC, h);
			if (s == NULL)
				return ENOENT;
			s->seq = 0;
			s->signalled =
			    nr == DRM_IOCTL_NR(DRM_IOCTL_SYNCOBJ_SIGNAL);
		}
		cv_broadcast(&gem.cv);
		return 0;
	}
	case DRM_COMMAND_BASE + DRM_I915_GETPARAM: {
		struct drm_i915_getparam *a = d;

		err = gem_getparam(a->param, &v);
		return err ? err : copyout(&v, a->value, sizeof(v));
	}
	case DRM_COMMAND_BASE + DRM_I915_QUERY: {
		struct drm_i915_query *a = d;
		struct drm_i915_query_item q, *up;
		unsigned int i;

		if (a->flags != 0 || a->num_items > 64)
			return EINVAL;
		up = (void *)(uintptr_t)a->items_ptr;
		for (i = 0, err = 0; i < a->num_items && err == 0; i++) {
			err = copyin(up + i, &q, sizeof(q));
			if (err == 0)
				err = gem_query(&q);
			if (err == 0)
				err = copyout(&q, up + i, sizeof(q));
		}
		return err;
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_CREATE:	/* also _EXT */
		return ENOTTY;		/* told apart by gem_ioctl() */
	case DRM_COMMAND_BASE + DRM_I915_GEM_MMAP_GTT: {
		struct drm_i915_gem_mmap_offset *a = d;

		if (h_get(f, H_BO, a->handle) == NULL)
			return ENOENT;
		if (a->flags != I915_MMAP_OFFSET_FIXED)
			return EINVAL;
		a->offset = (uint64_t)a->handle << GEM_MMAP_SHIFT;
		return 0;
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_BUSY: {
		struct drm_i915_gem_busy *a = d;

		r = h_get(f, H_BO, a->handle);
		if (r == NULL)
			return ENOENT;
		a->busy = r->b->seq > sched.done ? 1 | 1 << 16 : 0;
		return 0;
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_WAIT: {
		struct drm_i915_gem_wait *a = d;

		r = h_get(f, H_BO, a->bo_handle);
		if (r == NULL)
			return ENOENT;
		if (a->flags != 0)
			return EINVAL;
		return gem_wait_unlocked(r->b->seq, a->timeout_ns < 0 ? -1 :
		    howmany(a->timeout_ns, 1000000));
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_MADVISE: {
		struct drm_i915_gem_madvise *a = d;

		a->retained = 1;	/* nothing is ever taken away */
		return h_get(f, H_BO, a->handle) == NULL ? ENOENT : 0;
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_SET_DOMAIN:
		r = h_get(f, H_BO, ((struct drm_i915_gem_set_domain *)d)->handle);
		return r == NULL ? ENOENT : gem_wait_unlocked(r->b->seq, -1);
	case DRM_COMMAND_BASE + DRM_I915_GEM_CONTEXT_DESTROY:
		h = ((struct drm_i915_gem_context_destroy *)d)->ctx_id;
		c = h_get(f, H_CTX, h);
		if (c == NULL)
			return ENOENT;
		f->h[H_CTX][h] = NULL;
		if (c->seq > sched.done) {
			mutex_exit(&gem.lock);
			(void)asched_wait(c->seq, -1, false);
			mutex_enter(&gem.lock);
		}
		gem_ctx_free(c);
		return 0;
	case DRM_COMMAND_BASE + DRM_I915_GEM_CONTEXT_GETPARAM: {
		struct drm_i915_gem_context_param *a = d;

		if (a->ctx_id != 0 && h_get(f, H_CTX, a->ctx_id) == NULL)
			return ENOENT;
		a->size = 0;
		switch (a->param) {
		case I915_CONTEXT_PARAM_GTT_SIZE:
			a->value = GEM_VA + 1;
			return 0;
		case I915_CONTEXT_PARAM_VM:
			a->value = 1;		/* the only one of this file */
			return 0;
		case I915_CONTEXT_PARAM_PROTECTED_CONTENT:
			a->value = 0;
			return 0;
		default:
			return EINVAL;
		}
	}
	case DRM_COMMAND_BASE + DRM_I915_GEM_CONTEXT_SETPARAM: {
		struct drm_i915_gem_context_param *a = d;

		c = h_get(f, H_CTX, a->ctx_id);
		return c == NULL ? ENOENT : gem_ctx_param(c, a);
	}
	case DRM_COMMAND_BASE + DRM_I915_GET_RESET_STATS: {
		struct drm_i915_reset_stats *a = d;

		c = h_get(f, H_CTX, a->ctx_id);
		if (c == NULL)
			return ENOENT;
		a->reset_count = 0;
		a->batch_active = c->banned;
		a->batch_pending = 0;
		return 0;
	}
	case DRM_COMMAND_BASE + DRM_I915_REG_READ: {
		struct drm_i915_reg_read *a = d;
		uint32_t hi, lo;

		if ((a->offset & ~7ULL) != RCS + 0x358)
			return EINVAL;
		do {
			hi = rd(RCS + 0x35c);
			lo = rd(RCS + 0x358);
		} while (hi != rd(RCS + 0x35c));
		a->val = (uint64_t)hi << 32 | lo;
		return 0;
	}
	default:
		return ENOTTY;
	}
}

static int
gem_ioctl(struct file *fp, u_long cmd, void *d)
{
	struct gem_file *f = fp->f_data;
	const unsigned int nr = DRM_IOCTL_NR(cmd);
	int err;

	if (cmd == FIONBIO || cmd == FIOASYNC)
		return 0;
	if (cmd == ARCVBL_GET)
		return vbl_get(d);
	if (cmd == ARCVBL_ARM) {
		f->vbl = *(uint64_t *)d;
		return 0;
	}
	if (cmd == ARCVBL_CRC)
		return vbl_watch(d);
	if (IOCGROUP(cmd) != DRM_IOCTL_BASE)
		return ENOTTY;
	if (cmd == DRM_IOCTL_I915_GEM_EXECBUFFER2) {
		/* Not too far ahead of the GPU, and fair to others. */
		err = asched_wait(f->recent[f->nrecent % GEM_AHEAD], -1, true);
		if (err)
			return err;
	}
	mutex_enter(&gem.lock);
	/* Same number, different structure: the size tells which. */
	if (cmd == DRM_IOCTL_I915_GEM_CREATE_EXT)
		err = gem_create_ext(f, d);
	else if (cmd == DRM_IOCTL_I915_GEM_CONTEXT_CREATE_EXT)
		err = gem_ctx_create(f, d, true);
	else if (cmd == DRM_IOCTL_I915_GEM_CONTEXT_CREATE)
		err = gem_ctx_create(f, d, false);
	else if (cmd == DRM_IOCTL_I915_GEM_EXECBUFFER2)
		err = gem_exec(f, d);
	else if (cmd == DRM_IOCTL_I915_GEM_MMAP_GTT)
		err = ENODEV;
	else
		err = gem_ioctl_locked(f, nr, d);
	mutex_exit(&gem.lock);
	return err;
}

static int
gem_mmap(struct file *fp, off_t *offp, size_t len, int prot, int *flagsp,
    int *advicep, struct uvm_object **uobjp, int *maxprotp)
{
	struct gem_file *f = fp->f_data;
	struct gem_ref *r;
	const uint64_t off = *offp & __BITS(GEM_MMAP_SHIFT - 1, 0);
	struct gem_bo *b;
	int err = 0;

	mutex_enter(&gem.lock);
	r = h_get(f, H_BO, (uint64_t)*offp >> GEM_MMAP_SHIFT);
	b = r != NULL ? r->b : NULL;
	/* Not round_page(): drm2's headers give PAGE_MASK Linux's meaning. */
	if (b == NULL || off > b->size || 
	    roundup2(len, PAGE_SIZE) > b->size - off)
		err = EINVAL;
	else {
		gem_bo_reference(&b->uobj);
		*uobjp = &b->uobj;
		*offp = off;
		*maxprotp = prot;
		*advicep = UVM_ADV_RANDOM;
	}
	mutex_exit(&gem.lock);
	return err;
}

static int
gem_stat(struct file *fp, struct stat *st)
{
	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFCHR | 0666;
	st->st_rdev = makedev(gem.cmaj, 0);
	return 0;
}

static void
gem_file_free(struct gem_file *f)
{
	unsigned int i, t;
	struct gem_ref *r;

	for (i = 1; i < f->nh[H_CTX]; i++)
		if (f->h[H_CTX][i] != NULL)
			gem_ctx_free(f->h[H_CTX][i]);
	for (i = 1; i < f->nh[H_BO]; i++) {
		r = f->h[H_BO][i];
		if (r == NULL)
			continue;
		gem_bo_detach(&r->b->uobj);
		kmem_free(r, sizeof(*r));
	}
	for (i = 1; i < f->nh[H_SYNC]; i++)
		if (f->h[H_SYNC][i] != NULL)
			kmem_free(f->h[H_SYNC][i], sizeof(struct gem_sync));
	for (t = 0; t < 3; t++)
		if (f->nh[t] > 0)
			kmem_free(f->h[t], f->nh[t] * sizeof(void *));
	vm_fini(f);
	kmem_free(f, sizeof(*f));
	gem.users--;
}

static int
gem_close(struct file *fp)
{
	struct gem_file *f = fp->f_data;
	struct gem_ctx *c;
	unsigned int i;

	fp->f_data = NULL;
	mutex_enter(&gem.lock);
	/* What is still queued need not run. */
	for (i = 1; i < f->nh[H_CTX]; i++)
		if ((c = f->h[H_CTX][i]) != NULL)
			c->banned = true;
	mutex_exit(&gem.lock);
	(void)asched_wait(f->seq, -1, false);
	mutex_enter(&gem.lock);
	gem_file_free(f);
	mutex_exit(&gem.lock);
	return 0;
}

static int
gem_poll(struct file *fp, int events)
{
	struct gem_file *f = fp->f_data;

	return vbl_poll(f->vbl, events);
}

static const struct fileops gem_fileops = {
	.fo_name = "arc3d",
	.fo_read = fbadop_read,
	.fo_write = fbadop_write,
	.fo_ioctl = gem_ioctl,
	.fo_fcntl = fnullop_fcntl,
	.fo_poll = gem_poll,
	.fo_stat = gem_stat,
	.fo_close = gem_close,
	.fo_kqfilter = fnullop_kqfilter,
	.fo_restart = fnullop_restart,
	.fo_mmap = gem_mmap,
};

static int
gem_open(dev_t dev, int flags, int fmt, struct lwp *l)
{
	struct gem_file *f;
	struct file *fp;
	int fd, err;

	if (minor(dev) != 0)
		return ENXIO;
	err = fd_allocfile(&fp, &fd);
	if (err)
		return err;
	f = kmem_zalloc(sizeof(*f), KM_SLEEP);
	SLIST_INIT(&f->chunks);
	LIST_INIT(&f->bound);
	mutex_enter(&gem.lock);
	gem.users++;
	err = gem.up ? vm_init(f) : ENXIO;
	if (err)
		gem_file_free(f);
	mutex_exit(&gem.lock);
	if (err) {
		fd_abort(curproc, fp, fd);
		return err;
	}
	return fd_clone(fp, fd, flags, &gem_fileops, f);
}

static const struct cdevsw gem_cdevsw = {
	.d_open = gem_open,
	.d_close = noclose,
	.d_read = noread,
	.d_write = nowrite,
	.d_ioctl = noioctl,
	.d_stop = nostop,
	.d_tty = notty,
	.d_poll = nopoll,
	.d_mmap = nommap,
	.d_kqfilter = nokqfilter,
	.d_discard = nodiscard,
	.d_flag = D_OTHER | D_MPSAFE,
};

/* gpu_init() has been called and stays valid until gem_stop(). */
static int
gem_start(void)
{
	unsigned int bad;
	pcireg_t csr;
	int err;

	err = rcs_init();
	if (err == 0)
		err = rcs_context_wa(&rcs.k);
	if (err)
		return err;
	if ((bad = mcr_check()) != 0)
		printf("arc: FAIL: %u units with another value\n", bad);
	csr = pci_conf_read(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG);
	pci_conf_write(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG,
	    csr | PCI_COMMAND_MASTER_ENABLE);
	err = asched_init();
	if (err) {
		asched_fini();
		return err;
	}
	mutex_init(&gem.lock, MUTEX_DEFAULT, IPL_NONE);
	cv_init(&gem.cv, "arcsync");
	gem.bmaj = gem.cmaj = -1;
	err = devsw_attach("arc3d", NULL, &gem.bmaj, &gem_cdevsw, &gem.cmaj);
	if (err) {
		asched_fini();
		cv_destroy(&gem.cv);
		mutex_destroy(&gem.lock);
		return err;
	}
	gem.up = true;
	printf("arc: gem: 3D device ready, major number %d\n", gem.cmaj);
	return 0;
}

static int
gem_stop(void)
{
	if (!gem.up)
		return 0;
	mutex_enter(&gem.lock);
	if (gem.users > 0 || gem.nbo > 0) {
		mutex_exit(&gem.lock);
		return EBUSY;
	}
	gem.up = false;
	mutex_exit(&gem.lock);
	devsw_detach(NULL, &gem_cdevsw);
	asched_fini();
	(void)rcs_reset();
	wr(RCS + 0x80, 0);
	(void)rd(RCS + 0x80);
	cv_destroy(&gem.cv);
	mutex_destroy(&gem.lock);
	return 0;
}

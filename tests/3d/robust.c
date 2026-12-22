/*
 * robust.c - /dev/arc3d must survive wrong and hostile programs: bad handles
 * and addresses, a batch that never ends, one that reads outside its buffers,
 * programs that stop without cleaning up, and running out of memory.
 */
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <drm.h>
#include <i915_drm.h>

static int bad, fd;
#define	CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL line %d %s: ", \
	__LINE__, #c); printf(__VA_ARGS__); printf(" (%s)\n", \
	strerror(errno)); } } while (0)
#define	VA	0x200000000ULL

static uint32_t
bo(uint64_t size, int vram)
{
	struct drm_i915_gem_memory_class_instance m = { vram, 0 };
	struct drm_i915_gem_create_ext_memory_regions r = {
	    .base.name = I915_GEM_CREATE_EXT_MEMORY_REGIONS,
	    .num_regions = 1, .regions = (uintptr_t)&m };
	struct drm_i915_gem_create_ext c = { .size = size,
	    .extensions = (uintptr_t)&r };

	return ioctl(fd, DRM_IOCTL_I915_GEM_CREATE_EXT, &c) ? 0 : c.handle;
}

static uint32_t *
map(uint32_t h, size_t size)
{
	struct drm_i915_gem_mmap_offset o = { .handle = h,
	    .flags = I915_MMAP_OFFSET_FIXED };
	void *p;

	if (ioctl(fd, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &o))
		return NULL;
	p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, o.offset);
	return p == MAP_FAILED ? NULL : p;
}

static uint32_t
ctx(void)
{
	struct drm_i915_gem_context_create c = { 0 };

	return ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_CREATE, &c) ? 0 : c.ctx_id;
}

static void good(const char *);

/* 0, or the error; ns < 0: no limit. */
static int
waitfor(uint32_t b, int64_t ns)
{
	struct drm_i915_gem_wait w = { .bo_handle = b, .timeout_ns = ns };

	return ioctl(fd, DRM_IOCTL_I915_GEM_WAIT, &w) ? errno : 0;
}

static int
busy(uint32_t b)
{
	struct drm_i915_gem_busy a = { .handle = b };

	return ioctl(fd, DRM_IOCTL_I915_GEM_BUSY, &a) ? -errno : a.busy != 0;
}

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static int
queue(uint32_t c, uint32_t b, uint32_t out, uint64_t va, uint32_t len)
{
	struct drm_i915_gem_exec_object2 o[2] = {
	    { .handle = b, .offset = va, .flags = EXEC_OBJECT_PINNED },
	    { .handle = out, .offset = VA + 0x1000000,
	      .flags = EXEC_OBJECT_PINNED | EXEC_OBJECT_WRITE } };
	struct drm_i915_gem_execbuffer2 e = { .buffers_ptr = (uintptr_t)o,
	    .buffer_count = out ? 2 : 1, .batch_len = len, .rsvd1 = c,
	    .flags = I915_EXEC_NO_RELOC | I915_EXEC_BATCH_FIRST |
		I915_EXEC_HANDLE_LUT };

	return ioctl(fd, DRM_IOCTL_I915_GEM_EXECBUFFER2, &e) ? errno : 0;
}

/* The same, and wait for it; EIO if it hung. */
static int
run(uint32_t c, uint32_t b, uint32_t out, uint64_t va, uint32_t len)
{
	struct drm_i915_reset_stats rs = { .ctx_id = c };
	int e = queue(c, b, out, va, len);

	if (e == 0)
		e = waitfor(b, -1);
	if (e == 0 && ioctl(fd, DRM_IOCTL_I915_GET_RESET_STATS, &rs) == 0 &&
	    rs.batch_active)
		e = EIO;
	return e;
}

/* A batch that waits until the CPU writes go at "from", then stores v at to. */
static void
gate(uint32_t *p, uint64_t from, uint32_t go, uint64_t to, uint32_t v)
{
	p[0] = 0x1c << 23 | 1 << 15 | 4 << 12 | 3;	/* MI_SEMAPHORE_WAIT */
	p[1] = go;
	p[2] = from;
	p[3] = from >> 32;
	p[4] = 0;
	p[5] = 0x20 << 23 | 2;
	p[6] = to;
	p[7] = to >> 32;
	p[8] = v;
	p[9] = 0x0a << 23;
	__sync_synchronize();
}

/* Batches in the background. */
static void
background(void)
{
	uint32_t c = ctx(), c2 = ctx(), b[8], o = bo(65536, 0), *p[8];
	volatile uint32_t *q = map(o, 65536);
	const uint64_t out = VA + 0x1000000;
	double t;
	pid_t pid;
	int e, i, st;

	for (i = 0; i < 8; i++) {
		b[i] = bo(65536, 1);
		p[i] = map(b[i], 65536);
	}
	/* The first one waits for us; the rest, of two contexts, for it. */
	gate(p[0], out, 1, out + 64, 100);
	t = now();
	e = queue(c, b[0], o, VA, 40);
	for (i = 1; i < 8; i++) {
		/* each copies what the one before it stored: MI_COPY_MEM_MEM */
		p[i][0] = 0x2e << 23 | 3;
		p[i][1] = out + 64 + i * 4;
		p[i][2] = (out + 64 + i * 4) >> 32;
		p[i][3] = out + 60 + i * 4;
		p[i][4] = (out + 60 + i * 4) >> 32;
		p[i][5] = 0x0a << 23;
		__sync_synchronize();
		e |= queue(i & 1 ? c2 : c, b[i], o, VA + i * 65536, 24);
	}
	CHECK(e == 0 && now() - t < 0.5, "queueing: %d, %.3f s", e, now() - t);
	CHECK(busy(o) == 1 && busy(b[0]) == 1 && busy(b[7]) == 1,
	    "not busy: %d %d", busy(o), busy(b[7]));
	t = now();
	CHECK(waitfor(o, 0) == ETIME, "no timeout for 0");
	CHECK(waitfor(o, 100000000) == ETIME && now() - t > 0.09 &&
	    now() - t < 0.3, "timeout after %.3f s", now() - t);
	CHECK(q[16] == 0 && q[23] == 0, "ran too early");
	q[0] = 1;
	__sync_synchronize();
	CHECK(waitfor(o, -1) == 0 && busy(o) == 0, "still busy");
	CHECK(q[16] == 100 && q[23] == 100, "order: %u %u", q[16], q[23]);

	/* Closing what the GPU uses must wait for it. */
	q[0] = 0;
	gate(p[0], out, 1, out + 128, 55);
	e = queue(c, b[0], o, VA, 40);
	pid = fork();
	if (pid == 0) {
		usleep(200000);
		q[0] = 1;
		_exit(0);
	}
	t = now();
	munmap(p[0], 65536);
	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &(struct drm_gem_close){ b[0], 0 });
	CHECK(e == 0 && now() - t > 0.1 && now() - t < 1,
	    "close took %.3f s", now() - t);
	waitpid(pid, &st, 0);
	CHECK(waitfor(o, -1) == 0 && q[32] == 55, "%u", q[32]);

	/* A program that dies with batches queued that never end. */
	pid = fork();
	if (pid == 0) {
		uint32_t *pp;

		close(fd);
		fd = open("/dev/arc3d", O_RDWR);
		c = ctx();
		o = bo(65536, 0);
		b[0] = bo(65536, 1);
		pp = map(b[0], 65536);
		(void)map(o, 65536);
		gate(pp, out, 1, out + 4, 1);
		for (i = 0; i < 5; i++)
			(void)queue(c, b[0], o, VA, 40);
		_exit(0);
	}
	usleep(100000);
	t = now();
	good("behind a program that hangs");
	printf("waited %.1f s for a program that hangs\n", now() - t);
	CHECK(now() - t < 7, "too long");
	waitpid(pid, &st, 0);
	munmap((void *)(uintptr_t)q, 65536);
	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &(struct drm_gem_close){ o, 0 });
	for (i = 1; i < 8; i++) {
		munmap(p[i], 65536);
		ioctl(fd, DRM_IOCTL_GEM_CLOSE,
		    &(struct drm_gem_close){ b[i], 0 });
	}
	ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_DESTROY,
	    &(struct drm_i915_gem_context_destroy){ c, 0 });
	ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_DESTROY,
	    &(struct drm_i915_gem_context_destroy){ c2, 0 });
}

/* Store v at out + off, or loop forever. */
static void
batch(uint32_t *p, uint64_t to, uint32_t v)
{
	p[0] = 0x20 << 23 | 2;
	p[1] = to;
	p[2] = to >> 32;
	p[3] = v;
	p[4] = 0x0a << 23;
	p[5] = 0;
	__sync_synchronize();
}

static void
good(const char *when)
{
	uint32_t c = ctx(), b = bo(65536, 1), o = bo(65536, 0), *p, *q;
	int e;

	p = map(b, 65536);
	q = map(o, 65536);
	CHECK(c && p != NULL && q != NULL, "%s: %u %u %u", when, c, b, o);
	if (c == 0 || p == NULL || q == NULL)
		return;
	CHECK(q[5] == 0 && p[9000] == 0, "%s: new buffer not empty", when);
	batch(p, VA + 0x1000000 + 20, 0x12345678);
	e = run(c, b, o, VA, 24);
	CHECK(e == 0 && q[5] == 0x12345678, "%s: error %d, %#x", when, e, q[5]);
	munmap(p, 65536);
	munmap(q, 65536);
	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &(struct drm_gem_close){ b, 0 });
	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &(struct drm_gem_close){ o, 0 });
	ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_DESTROY,
	    &(struct drm_i915_gem_context_destroy){ c, 0 });
}

int
main(void)
{
	uint32_t c, b, o, *p, *q, hs[2000];
	struct drm_i915_reset_stats rs = { 0 };
	struct timespec t0, t1;
	unsigned int i, n;
	unsigned char junk[128];
	pid_t pid[4];
	int st;

	setvbuf(stdout, NULL, _IOLBF, 0);
	fd = open("/dev/arc3d", O_RDWR | O_CLOEXEC);
	CHECK(fd >= 0, "open");
	if (fd < 0)
		return 1;
	good("at the start");

	/* Wrong arguments. */
	c = ctx();
	b = bo(65536, 1);
	o = bo(65536, 0);
	p = map(b, 65536);
	q = map(o, 65536);
	CHECK(bo(0, 1) == 0 && bo(~0ULL, 1) == 0 && bo(~0ULL, 0) == 0 &&
	    bo(1ULL << 45, 1) == 0, "impossible size accepted");
	CHECK(run(c, 999, 0, VA, 24) == ENOENT, "bad handle");
	CHECK(run(77, b, 0, VA, 24) == ENOENT, "bad context");
	CHECK(run(c, b, 0, VA + 4096, 24) == EINVAL, "bad alignment");
	CHECK(run(c, b, 0, (1ULL << 48) - 65536, 24) == EINVAL, "too high");
	CHECK(run(c, b, 0, VA, 65544) == EINVAL, "batch too long");
	CHECK(mmap(NULL, 65536, PROT_READ, MAP_SHARED, fd, 999LL << 36) ==
	    MAP_FAILED, "mapping of a bad handle");
	CHECK(mmap(NULL, 1 << 20, PROT_READ, MAP_SHARED, fd,
	    (off_t)b << 36) == MAP_FAILED, "mapping too long");
	srandom(1);
	for (i = 0; i < 20000; i++) {
		for (n = 0; n < sizeof(junk); n++)
			junk[n] = random() >> (i % 3 * 8);
		n = random() % 0x100;
		/* not GEM_CLOSE and CONTEXT_DESTROY of what we use */
		if (n == 0x09 || n == 0x40 + DRM_I915_GEM_CONTEXT_DESTROY)
			continue;
		(void)ioctl(fd, _IOC(IOC_INOUT, 'd', n, random() % 129), junk);
	}
	good("after nonsense");

	/* A store outside every buffer lands in the scratch page. */
	batch(p, VA + 0x123456000ULL, 0xbad);
	st = run(c, b, o, VA, 24);
	printf("store to nowhere: %s\n", st ? strerror(st) : "ignored");
	good("after a store to nowhere");
	batch(p, VA + 0x1000000 + 4, 7);
	CHECK(st != 0 || (run(c, b, o, VA, 24) == 0 && q[1] == 7),
	    "%#x", q[1]);

	/* Closing a buffer ends the GPU's access, not the CPU mapping. */
	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &(struct drm_gem_close){ o, 0 });
	q[1] = 5;
	batch(p, VA + 0x1000000 + 4, 8);
	(void)run(c, b, 0, VA, 24);
	CHECK(q[1] == 5, "GPU wrote to a closed buffer: %#x", q[1]);
	munmap(q, 65536);

	/* Two addresses in turn, and one buffer on top of another. */
	o = bo(65536, 0);
	q = map(o, 65536);
	for (i = 0; i < 200; i++) {
		batch(p, VA + 0x1000000 + 8, i);
		if (run(c, b, o, VA + (i % 5) * 0x200000 + 65536, 24) != 0 ||
		    q[2] != i)
			break;
	}
	CHECK(i == 200, "moving batch: %u, %#x", i, q[2]);

	/* A batch that jumps to itself. */
	p[0] = 0x31 << 23 | 1 << 8 | 1;
	p[1] = VA & 0xffffffff;
	p[2] = VA >> 32;
	__sync_synchronize();
	clock_gettime(CLOCK_MONOTONIC, &t0);
	st = run(c, b, 0, VA, 16);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	CHECK(st == EIO, "endless batch: %d", st);
	printf("endless batch stopped after %ld s\n",
	    (long)(t1.tv_sec - t0.tv_sec));
	CHECK(run(c, b, 0, VA, 16) == EIO, "lost context accepted");
	rs.ctx_id = c;
	CHECK(ioctl(fd, DRM_IOCTL_I915_GET_RESET_STATS, &rs) == 0 &&
	    rs.batch_active == 1, "reset stats");
	good("after a hang");

	background();
	good("after the background batches");

	/* Many contexts, then none left. */
	for (n = 0; n < 100 && (hs[n] = ctx()) != 0; n++)
		continue;
	CHECK(n > 20 && n < 100, "%u contexts", n);
	while (n-- > 0)
		ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_DESTROY,
		    &(struct drm_i915_gem_context_destroy){ hs[n], 0 });
	good("after all contexts were used");

	/* All video memory, in pieces of 256 MiB. */
	for (n = 0; n < 100 && (hs[n] = bo(256 << 20, 1)) != 0; n++)
		continue;
	printf("%u times 256 MiB of video memory\n", n);
	CHECK(n > 40 && n < 64, "%u", n);
	while (n-- > 0)
		ioctl(fd, DRM_IOCTL_GEM_CLOSE,
		    &(struct drm_gem_close){ hs[n], 0 });
	good("after all memory was used");

	/* Programs that stop at any moment, together. */
	for (i = 0; i < 4; i++) {
		pid[i] = fork();
		if (pid[i] == 0) {
			close(fd);
			fd = open("/dev/arc3d", O_RDWR);
			for (bad = 0; bad == 0;)
				good("in a child");
			_exit(3);
		}
	}
	usleep(500000);
	good("next to the children");
	for (i = 0; i < 4; i++) {
		kill(pid[i], SIGKILL);
		waitpid(pid[i], &st, 0);
		CHECK(WIFSIGNALED(st), "child %u stopped by itself: %#x", i,
		    st);
	}
	good("after the children");
	printf("robust: %s\n", bad ? "FAILED" : "PASSED");
	return bad != 0;
}

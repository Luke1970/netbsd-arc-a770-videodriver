/*
 * cpuspeed.c - how fast does this CPU core run now, and its memory? A chain of
 * dependent multiplications takes exactly three clock cycles each, whatever the TSC
 * says (additions can be folded together by the CPU).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int
main(void)
{
	const size_t len = 32 << 20;
	char *a = malloc(len), *b = malloc(len);
	double t, best = 0, m = 0;
	int i, k;

	for (k = 0; k < 20; k++) {
		t = now();
		for (i = 0; i < 1000000; i++)
			__asm volatile("imul $3, %%rax, %%rax;"
			    "imul $3, %%rax, %%rax" ::: "rax", "cc");
		t = 6e6 / (now() - t) / 1e6;
		best = t > best ? t : best;
	}
	memset(a, 1, len);
	memset(b, 2, len);
	for (k = 0; k < 10; k++) {
		t = now();
		memcpy(a, b, len);
		__asm volatile("" :: "r"(a) : "memory");
		t = len / (now() - t) / 1e6;
		m = t > m ? t : m;
	}
	t = now();
	for (i = 0; i < 200000; i++)
		(void)ioctl(-1, 0, NULL);
	printf("CPU core %.0f MHz, memcpy %.0f MB/s, system call %.0f ns\n", best,
	    m, (now() - t) / 200000 * 1e9);
	return 0;
}

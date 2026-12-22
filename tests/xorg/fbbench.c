/*
 * fbbench.c - how fast can a program write to the 4K console of arc_lx?
 * Maps the frame buffer as Xorg's wsfb driver does (wsdisplay(4)). Usage:
 * fbbench /dev/ttyXX. Run without X; the text returns when it exits.
 */
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <dev/wscons/wsconsio.h>
#include <err.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int
main(int argc, char **argv)
{
	struct wsdisplay_fbinfo fi;
	u_int lb, mode = WSDISPLAYIO_MODE_DUMBFB, i, x, y;
	volatile uint32_t *d, sink = 0;
	uint32_t *ram, *ram2;
	uint8_t *fb;
	size_t len;
	double t;
	int fd;

	if (argc != 2 || (fd = open(argv[1], O_RDWR)) == -1)
		err(1, "open");
	if (ioctl(fd, WSDISPLAYIO_GINFO, &fi) || ioctl(fd,
	    WSDISPLAYIO_LINEBYTES, &lb) || ioctl(fd, WSDISPLAYIO_SMODE, &mode))
		err(1, "ioctl");
	len = (size_t)lb * fi.height;
	fb = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	ram = malloc(len);
	ram2 = malloc(len);
	if (fb == MAP_FAILED || ram == NULL || ram2 == NULL)
		err(1, "mmap");
	for (i = 0; i < len / 4; i++)
		ram[i] = i * 2654435761U;
	memset(ram2, 0, len);

	t = now();
	for (i = 0; i < 10; i++)
		memcpy(fb, ram, len);
	t = now() - t;
	printf("bench: memcpy to screen %.0f MB/s, %.2f ms a screen\n",
	    i * len / t / 1e6, t * 1e3 / i);
	t = now();
	for (i = 0; i < 10; i++)
		for (y = 0; y < fi.height; y++) {
			d = (volatile uint32_t *)(fb + y * lb);
			for (x = 0; x < fi.width; x++)
				d[x] = ram[y * (lb / 4) + x];
		}
	t = now() - t;
	printf("bench: 32-bit loop to screen %.0f MB/s, %.2f ms a screen\n",
	    i * len / t / 1e6, t * 1e3 / i);
	t = now();
	for (i = 0; i < 10; i++) {
		memcpy(ram2, ram, len);
		__asm volatile("" : : "r"(ram2) : "memory");
	}
	t = now() - t;
	printf("bench: memcpy in RAM %.0f MB/s, %.2f ms a screen\n",
	    i * len / t / 1e6, t * 1e3 / i);
	t = now();
	for (i = 0; i < 1000000; i += 4)
		sink += *(volatile uint32_t *)(fb + i);
	t = now() - t;
	printf("bench: reading the screen %.1f MB/s\n", i / t / 1e6);
	mode = WSDISPLAYIO_MODE_EMUL;
	ioctl(fd, WSDISPLAYIO_SMODE, &mode);
	return 0;
}

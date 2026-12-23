/*
 * arcdrm_netbsd.c - answers libdrm's "which graphics cards are there?" with the Arc
 * on NetBSD's /dev/arc3d. Linked into Mesa ahead of libdrm, whose own version
 * only knows the device nodes of NetBSD's drmkms.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

#define	NODE	"/dev/arc3d"
#define	API	__attribute__((visibility("hidden")))

struct dev {
	drmDevice d;
	char *nodes[DRM_NODE_MAX];
	char name[sizeof(NODE)];
	drmPciBusInfo bus;
	drmPciDeviceInfo id;
};

static drmDevicePtr
mkdev(void)
{
	struct dev *v = calloc(1, sizeof(*v));

	if (v == NULL)
		return NULL;
	strcpy(v->name, NODE);
	v->nodes[DRM_NODE_PRIMARY] = v->nodes[DRM_NODE_RENDER] = v->name;
	v->d.nodes = v->nodes;
	v->d.available_nodes = 1 << DRM_NODE_RENDER;
	v->d.bustype = DRM_BUS_PCI;
	v->bus.bus = 3;
	v->id.vendor_id = 0x8086;
	v->id.device_id = 0x56a0;
	v->id.revision_id = 8;
	v->d.businfo.pci = &v->bus;
	v->d.deviceinfo.pci = &v->id;
	return &v->d;
}

API int
drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *d)
{
	*d = mkdev();
	return *d == NULL ? -ENOMEM : 0;
}

API int
drmGetDevice(int fd, drmDevicePtr *d)
{
	return drmGetDevice2(fd, 0, d);
}

API int
drmGetDevices2(uint32_t flags, drmDevicePtr d[], int max)
{
	if (access(NODE, R_OK | W_OK) != 0)
		return 0;
	if (d != NULL && max > 0 && (d[0] = mkdev()) == NULL)
		return -ENOMEM;
	return 1;
}

API void
drmFreeDevice(drmDevicePtr *d)
{
	free(*d);
	*d = NULL;
}

API void
drmFreeDevices(drmDevicePtr d[], int n)
{
	while (n-- > 0)
		drmFreeDevice(&d[n]);
}

API int
drmDevicesEqual(drmDevicePtr a, drmDevicePtr b)
{
	return a != NULL && b != NULL;
}

API int
drmGetDeviceFromDevId(dev_t id, uint32_t flags, drmDevicePtr *d)
{
	return drmGetDevice2(-1, flags, d);
}

API char *
drmGetRenderDeviceNameFromFd(int fd)
{
	return strdup(NODE);
}

API char *
drmGetDeviceNameFromFd2(int fd)
{
	return strdup(NODE);
}

API int
drmGetNodeTypeFromFd(int fd)
{
	return DRM_NODE_RENDER;
}

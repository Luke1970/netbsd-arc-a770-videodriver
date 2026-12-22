/*
 * ttm_netbsd_debug.h - verbose logging for the NetBSD TTM glue layer.
 *
 * Part of the Intel Arc A770 (DG2) port to NetBSD. This covers only the
 * NetBSD-specific glue in ttm_netbsd_glue.c. The imported TTM/i915 driver
 * source keeps using DRM's own macros (DRM_DEBUG / drm_dbg), which NetBSD
 * gates on the global mask __drm_debug (see drm_print.c in the drmkms
 * module); set that for driver-wide verbosity.
 *
 * ttm_nb_debug is a separate runtime bitmask for the glue, settable via the
 * sysctl node created in ttm_netbsd_glue.c (hw.ttmnb.debug):
 *   TTM_NB_INFO  (0x1) lifecycle: device/pool init and teardown
 *   TTM_NB_DBG   (0x2) per-call glue operations: page alloc/free, dma map
 *   TTM_NB_TRACE (0x4) very chatty, per-page / per-fence detail
 *
 * TTM_NB_TODO logs once per site, so glue that is still a placeholder is
 * visible during bring-up on the target (NetBSD on the Lexar disk with the
 * Arc A770). Reference: NetBSD printf(9), sysctl(9); Linux drm_print.h.
 */
#ifndef _TTM_NETBSD_DEBUG_H_
#define _TTM_NETBSD_DEBUG_H_

#include <sys/cdefs.h>
#include <sys/systm.h>		/* printf(9) */

extern unsigned int ttm_nb_debug;

#define	TTM_NB_INFO	0x1u
#define	TTM_NB_DBG	0x2u
#define	TTM_NB_TRACE	0x4u

#define	TTM_NB_LOG(bit, fmt, ...)					\
	do {								\
		if (__predict_false((ttm_nb_debug & (bit)) != 0))	\
			printf("ttm-nb: " fmt "\n", ##__VA_ARGS__);	\
	} while (/*CONSTCOND*/0)

/* Log a not-yet-implemented glue path exactly once. */
#define	TTM_NB_TODO(fmt, ...)						\
	do {								\
		static bool _ttm_nb_warned = false;			\
		if (!_ttm_nb_warned) {					\
			_ttm_nb_warned = true;				\
			printf("ttm-nb: TODO(unimplemented): " fmt "\n",\
			    ##__VA_ARGS__);				\
		}							\
	} while (/*CONSTCOND*/0)

#endif /* _TTM_NETBSD_DEBUG_H_ */

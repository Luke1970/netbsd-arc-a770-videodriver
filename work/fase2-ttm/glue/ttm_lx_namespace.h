/*
 * ttm_lx_namespace.h - private symbol namespace for the new (Linux 6.6) TTM.
 *
 * Part of the Intel Arc A770 (DG2) port to NetBSD.
 *
 * NetBSD's GENERIC kernel (sys/arch/amd64/conf/GENERIC) has the old TTM,
 * sys/external/bsd/drm2/ttm, built in for nouveau/radeon/amdgpu. The new TTM
 * exports many functions with the same names but incompatible types, and
 * kobj_checksyms() in sys/kern/subr_kobj.c refuses to load a module that
 * redefines a kernel symbol (seen on hardware on 2026-12-22: 27 "global symbol
 * ... redefined" errors, modload(8) failing with ENOEXEC).
 *
 * Every global ttm_* symbol of the new TTM is therefore renamed to ttmlx_*,
 * including those that do not collide today: an old-TTM caller must never be
 * able to bind to a new-TTM function, or the other way round.
 *
 * This header is force-included (cc -include) by
 * sys/modules/drmkms_ttm_lx/Makefile. Any consumer of the new TTM, such as the
 * future DG2 i915 module, must be compiled with it as well.
 *
 * When a new global ttm_* function is added, add it here too;
 * work/fase2-ttm/preflight.sh reports globals that were missed.
 */
#ifndef _TTM_LX_NAMESPACE_H_
#define _TTM_LX_NAMESPACE_H_

#define	ttm_bo_eviction_valuable	ttmlx_bo_eviction_valuable
#define	ttm_bo_init_reserved	ttmlx_bo_init_reserved
#define	ttm_bo_init_validate	ttmlx_bo_init_validate
#define	ttm_bo_kmap	ttmlx_bo_kmap
#define	ttm_bo_kunmap	ttmlx_bo_kunmap
#define	ttm_bo_mem_space	ttmlx_bo_mem_space
#define	ttm_bo_move_accel_cleanup	ttmlx_bo_move_accel_cleanup
#define	ttm_bo_move_memcpy	ttmlx_bo_move_memcpy
#define	ttm_bo_move_sync_cleanup	ttmlx_bo_move_sync_cleanup
#define	ttm_bo_move_to_lru_tail	ttmlx_bo_move_to_lru_tail
#define	ttm_bo_pin	ttmlx_bo_pin
#define	ttm_bo_pipeline_gutting	ttmlx_bo_pipeline_gutting
#define	ttm_bo_put	ttmlx_bo_put
#define	ttm_bo_set_bulk_move	ttmlx_bo_set_bulk_move
#define	ttm_bo_swapout	ttmlx_bo_swapout
#define	ttm_bo_tt_destroy	ttmlx_bo_tt_destroy
#define	ttm_bo_unmap_virtual	ttmlx_bo_unmap_virtual
#define	ttm_bo_unpin	ttmlx_bo_unpin
#define	ttm_bo_validate	ttmlx_bo_validate
#define	ttm_bo_vmap	ttmlx_bo_vmap
#define	ttm_bo_vunmap	ttmlx_bo_vunmap
#define	ttm_bo_wait_ctx	ttmlx_bo_wait_ctx
#define	ttm_debugfs_root	ttmlx_debugfs_root
#define	ttm_device_clear_dma_mappings	ttmlx_device_clear_dma_mappings
#define	ttm_device_fini	ttmlx_device_fini
#define	ttm_device_init	ttmlx_device_init
#define	ttm_device_swapout	ttmlx_device_swapout
#define	ttm_eu_backoff_reservation	ttmlx_eu_backoff_reservation
#define	ttm_eu_fence_buffer_objects	ttmlx_eu_fence_buffer_objects
#define	ttm_eu_reserve_buffers	ttmlx_eu_reserve_buffers
#define	ttm_glob	ttmlx_glob
#define	ttm_global_swapout	ttmlx_global_swapout
#define	ttm_io_prot	ttmlx_io_prot
#define	ttm_kmap_iter_iomap_init	ttmlx_kmap_iter_iomap_init
#define	ttm_kmap_iter_linear_io_fini	ttmlx_kmap_iter_linear_io_fini
#define	ttm_kmap_iter_linear_io_init	ttmlx_kmap_iter_linear_io_init
#define	ttm_kmap_iter_tt_init	ttmlx_kmap_iter_tt_init
#define	ttm_lru_bulk_move_init	ttmlx_lru_bulk_move_init
#define	ttm_lru_bulk_move_tail	ttmlx_lru_bulk_move_tail
#define	ttm_mem_evict_first	ttmlx_mem_evict_first
#define	ttm_mem_io_free	ttmlx_mem_io_free
#define	ttm_mem_io_reserve	ttmlx_mem_io_reserve
#define	ttm_move_memcpy	ttmlx_move_memcpy
#define	ttm_pool_alloc	ttmlx_pool_alloc
#define	ttm_pool_fini	ttmlx_pool_fini
#define	ttm_pool_free	ttmlx_pool_free
#define	ttm_pool_init	ttmlx_pool_init
#define	ttm_pool_mgr_fini	ttmlx_pool_mgr_fini
#define	ttm_pool_mgr_init	ttmlx_pool_mgr_init
#define	ttm_prot_from_caching	ttmlx_prot_from_caching
#define	ttm_range_man_fini_nocheck	ttmlx_range_man_fini_nocheck
#define	ttm_range_man_init_nocheck	ttmlx_range_man_init_nocheck
#define	ttm_resource_add_bulk_move	ttmlx_resource_add_bulk_move
#define	ttm_resource_alloc	ttmlx_resource_alloc
#define	ttm_resource_compat	ttmlx_resource_compat
#define	ttm_resource_compatible	ttmlx_resource_compatible
#define	ttm_resource_del_bulk_move	ttmlx_resource_del_bulk_move
#define	ttm_resource_fini	ttmlx_resource_fini
#define	ttm_resource_free	ttmlx_resource_free
#define	ttm_resource_init	ttmlx_resource_init
#define	ttm_resource_intersects	ttmlx_resource_intersects
#define	ttm_resource_manager_create_debugfs	ttmlx_resource_manager_create_debugfs
#define	ttm_resource_manager_debug	ttmlx_resource_manager_debug
#define	ttm_resource_manager_evict_all	ttmlx_resource_manager_evict_all
#define	ttm_resource_manager_first	ttmlx_resource_manager_first
#define	ttm_resource_manager_init	ttmlx_resource_manager_init
#define	ttm_resource_manager_next	ttmlx_resource_manager_next
#define	ttm_resource_manager_usage	ttmlx_resource_manager_usage
#define	ttm_resource_move_to_lru_tail	ttmlx_resource_move_to_lru_tail
#define	ttm_resource_set_bo	ttmlx_resource_set_bo
#define	ttm_sg_tt_init	ttmlx_sg_tt_init
#define	ttm_sys_man_init	ttmlx_sys_man_init
#define	ttm_tt_create	ttmlx_tt_create
#define	ttm_tt_destroy	ttmlx_tt_destroy
#define	ttm_tt_fini	ttmlx_tt_fini
#define	ttm_tt_init	ttmlx_tt_init
#define	ttm_tt_mgr_init	ttmlx_tt_mgr_init
#define	ttm_tt_pages_limit	ttmlx_tt_pages_limit
#define	ttm_tt_populate	ttmlx_tt_populate
#define	ttm_tt_swapin	ttmlx_tt_swapin
#define	ttm_tt_swapout	ttmlx_tt_swapout
#define	ttm_tt_unpopulate	ttmlx_tt_unpopulate
#define	ttm_device_module_fini	ttmlx_device_module_fini
#define	ttm_device_module_init	ttmlx_device_module_init

#endif /* _TTM_LX_NAMESPACE_H_ */

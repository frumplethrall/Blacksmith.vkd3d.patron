/*
 * vkd3d.patron/native/bs_vkd3d_rpc_internal.h
 * Private internal header for libvkd3d_native.dylib's typed handlers implementing
 * the bs-patron-winegen generated p_vkd3d_wine_ops_t table.
 */
#ifndef BS_VKD3D_RPC_INTERNAL_H
#define BS_VKD3D_RPC_INTERNAL_H

#define VK_NO_PROTOTYPES
#define COM_NO_WINDOWS_H
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#include "vkd3d.h"
#include "vkd3d_swapchain_factory.h"

#include "bs_abi_temper.h"
#include "bs_forge_services_contract.h"
#include "p_vkd3d_contract.h"
#include "p_vkd3d_rpc_pe.h"
#include "p_vkd3d_rpc_pod.h"
#include "vkd3d_wine_host.h"

#include <pthread.h>
#include <stdint.h>

enum bs_vkd3d_obj_kind {
    BS_VKD3D_OBJ_NONE       = 0u,
    BS_VKD3D_OBJ_DEVICE     = 1u,
    BS_VKD3D_OBJ_QUEUE      = 2u,
    BS_VKD3D_OBJ_ALLOCATOR  = 3u,
    BS_VKD3D_OBJ_CMDLIST    = 4u,
    BS_VKD3D_OBJ_RESOURCE   = 5u,
    BS_VKD3D_OBJ_HEAP       = 6u,
    BS_VKD3D_OBJ_DESC_HEAP  = 7u,
    BS_VKD3D_OBJ_ROOT_SIG   = 8u,
    BS_VKD3D_OBJ_PSO        = 9u,
    BS_VKD3D_OBJ_FENCE      = 10u,
    BS_VKD3D_OBJ_CMD_SIG    = 11u,
    BS_VKD3D_OBJ_SWAPCHAIN  = 12u,
    BS_VKD3D_OBJ_QUERY_HEAP = 13u,
    BS_VKD3D_OBJ_KIND_COUNT = 14u,
};

typedef struct bs_vkd3d_rpc      bs_vkd3d_rpc_t;
typedef struct bs_vkd3d_cl_stage bs_vkd3d_cl_stage_t;

typedef struct bs_vkd3d_rpc_sc_box {
    p_vkd3d_swapchain_t *sc;
    uint32_t             refs;
} bs_vkd3d_rpc_sc_box_t;

/* Internal hooks from bs_vkd3d_native.c (hidden visibility). */
int      bs_vkd3d_native_create_device_raw(void *native_ctx, uint32_t min_fl, void **out_dev);
int      bs_vkd3d_native_create_swapchain_raw(void *native_ctx, const p_vkd3d_swapchain_desc_t *desc,
                                              p_vkd3d_swapchain_t **out_sc);
void     bs_vkd3d_native_destroy_swapchain_raw(void *native_ctx, p_vkd3d_swapchain_t *sc);
int      bs_vkd3d_native_sc_get_backbuffer_raw(void *native_ctx, p_vkd3d_swapchain_t *sc,
                                               uint32_t index, void **out_res);
uint32_t bs_vkd3d_native_sc_get_index_raw(void *native_ctx, const p_vkd3d_swapchain_t *sc);
int      bs_vkd3d_native_sc_present_raw(void *native_ctx, p_vkd3d_swapchain_t *sc,
                                        uint32_t sync_interval, uint32_t flags);
int      bs_vkd3d_native_sc_resize_raw(void *native_ctx, p_vkd3d_swapchain_t *sc, uint32_t width,
                                       uint32_t height, uint32_t buffer_count, uint32_t dxgi_format);
uint32_t bs_vkd3d_native_get_vk_api_version(void *native_ctx);

/* Opaque handle pool & wine_ops table binder (bs_vkd3d_rpc.c). */
bs_vkd3d_rpc_t *bs_vkd3d_rpc_create(void *native_ctx);
void            bs_vkd3d_rpc_reset(bs_vkd3d_rpc_t *rpc);
void            bs_vkd3d_rpc_destroy(bs_vkd3d_rpc_t *rpc);
void            bs_vkd3d_rpc_set_temper(bs_vkd3d_rpc_t *rpc, const bs_temper_profile_t *profile);
int             bs_vkd3d_rpc_get_temper(const bs_vkd3d_rpc_t *rpc, bs_temper_profile_t *out);
void           *bs_vkd3d_rpc_native_ctx(const bs_vkd3d_rpc_t *rpc);
void            bs_vkd3d_rpc_fill_wine_ops(p_vkd3d_wine_ops_t *out_ops);

uint64_t               bs_vkd3d_rpc_handle_alloc(bs_vkd3d_rpc_t *rpc, uint32_t kind, void *obj);
void                  *bs_vkd3d_rpc_handle_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle, uint32_t kind);
void                   bs_vkd3d_rpc_handle_unref(void *obj);
bs_vkd3d_cl_stage_t   *bs_vkd3d_rpc_cl_stage_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle, void **out_cl);
bs_vkd3d_rpc_sc_box_t *bs_vkd3d_rpc_sc_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle);
void                   bs_vkd3d_rpc_sc_unref(bs_vkd3d_rpc_t *rpc, bs_vkd3d_rpc_sc_box_t *box);
int                    bs_vkd3d_rpc_handle_release(bs_vkd3d_rpc_t *rpc, uint64_t handle);

/* Opaque per-cmdlist staging lifecycle (bs_vkd3d_rpc_cmd.c). */
bs_vkd3d_cl_stage_t *bs_vkd3d_cl_stage_create(void);
void                 bs_vkd3d_cl_stage_addref(bs_vkd3d_cl_stage_t *stage);
void                 bs_vkd3d_cl_stage_unref(bs_vkd3d_cl_stage_t *stage);
void                 bs_vkd3d_cl_stage_clear(bs_vkd3d_cl_stage_t *stage);

/* Typed handler registration helpers (bs_vkd3d_rpc_objs.c / bs_vkd3d_rpc_cmd.c). */
void bs_vkd3d_rpc_register_obj_ops(p_vkd3d_wine_ops_t *ops);
void bs_vkd3d_rpc_register_cmd_ops(p_vkd3d_wine_ops_t *ops);

#endif /* BS_VKD3D_RPC_INTERNAL_H */

/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_internal.h
 * Internal COM object representations for vkd3d.patron's Windows ARM64EC/x64
 * PE d3d12.dll. Every COM method delegates to bs-patron-winegen's generated
 * Vkd3dRpc* functions and Blacksmith SDK's bs_wine_patron_bridge runtime.
 *
 * ZERO DllMain (owned by build/gen/vkd3d_wine_pe.c), ZERO wire structs,
 * ZERO CRT memcpy/memset/memmove, ZERO static inline.
 */
#ifndef VKD3D_PE_INTERNAL_H
#define VKD3D_PE_INTERNAL_H

#ifndef CONST_VTABLE
#define CONST_VTABLE
#endif
#include "bs_wine_patron_bridge.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <stddef.h>
#include <stdint.h>

#include "p_vkd3d_rpc_pe.h"
#include "p_vkd3d_rpc_pod.h"

enum d3d12_pe_magic {
    D3D12_PE_MAGIC_DEVICE    = 0x44313244u,
    D3D12_PE_MAGIC_QUEUE     = 0x44313251u,
    D3D12_PE_MAGIC_ALLOC     = 0x44313241u,
    D3D12_PE_MAGIC_CMDLIST   = 0x4431324Cu,
    D3D12_PE_MAGIC_RES       = 0x44313252u,
    D3D12_PE_MAGIC_HEAP      = 0x44313248u,
    D3D12_PE_MAGIC_DESC_HEAP = 0x44313245u,
    D3D12_PE_MAGIC_FENCE     = 0x44313246u,
    D3D12_PE_MAGIC_PSO       = 0x44313250u,
    D3D12_PE_MAGIC_ROOT_SIG  = 0x44313253u,
    D3D12_PE_MAGIC_CMD_SIG   = 0x44313243u,
    D3D12_PE_MAGIC_BLOB      = 0x44313242u,
    D3D12_PE_MAGIC_SWAPCHAIN = 0x44313257u,
    D3D12_PE_MAGIC_VK_SC     = 0x44313256u,
    D3D12_PE_MAGIC_SDK_CFG   = 0x44313247u,
    D3D12_PE_MAGIC_DEV_FAC   = 0x44313259u,
    D3D12_PE_MAGIC_QHEAP     = 0x4431324Bu,
};

typedef struct d3d12_pe_device {
    ID3D12Device8 iface;
    LONG          refcount;
    uint32_t      magic;
    uint64_t      handle;
    uint32_t      desc_inc[4];
    LUID          luid;
    IUnknown     *parent_adapter;
} d3d12_pe_device_t;

typedef struct d3d12_pe_sub_iface {
    const void *lpVtbl;
    void       *owner;
} d3d12_pe_sub_iface_t;

typedef struct d3d12_pe_queue {
    ID3D12CommandQueue       iface;
    d3d12_pe_sub_iface_t     wine_sc_factory;
    d3d12_pe_sub_iface_t     vk_sc_factory;
    LONG                     refcount;
    uint32_t                 magic;
    uint64_t                 handle;
    d3d12_pe_device_t       *dev;
    D3D12_COMMAND_QUEUE_DESC desc;
} d3d12_pe_queue_t;

typedef struct d3d12_pe_alloc {
    ID3D12CommandAllocator  iface;
    LONG                    refcount;
    uint32_t                magic;
    uint64_t                handle;
    d3d12_pe_device_t      *dev;
    D3D12_COMMAND_LIST_TYPE type;
} d3d12_pe_alloc_t;

typedef struct d3d12_pe_rp_resolve {
    uint64_t src_h;
    uint64_t dst_h;
    uint32_t src_sub;
    uint32_t dst_sub;
    uint32_t fmt;
} d3d12_pe_rp_resolve_t;

typedef struct d3d12_pe_cmdlist {
    ID3D12GraphicsCommandList6 iface;
    LONG                       refcount;
    uint32_t                   magic;
    uint64_t                   handle;
    d3d12_pe_device_t         *dev;
    D3D12_COMMAND_LIST_TYPE    type;
    uint32_t                   rp_resolve_count;
    d3d12_pe_rp_resolve_t      rp_resolves[16];
} d3d12_pe_cmdlist_t;

typedef struct d3d12_pe_res {
    ID3D12Resource2       iface;
    LONG                  refcount;
    uint32_t              magic;
    uint64_t              handle;
    d3d12_pe_device_t    *dev;
    uint64_t              gpu_va;
    D3D12_RESOURCE_DESC   desc;
    D3D12_HEAP_PROPERTIES heap_props;
    D3D12_HEAP_FLAGS      heap_flags;
} d3d12_pe_res_t;

typedef struct d3d12_pe_heap {
    ID3D12Heap1        iface;
    LONG               refcount;
    uint32_t           magic;
    uint64_t           handle;
    d3d12_pe_device_t *dev;
    D3D12_HEAP_DESC    desc;
} d3d12_pe_heap_t;

typedef struct d3d12_pe_desc_heap {
    ID3D12DescriptorHeap       iface;
    LONG                       refcount;
    uint32_t                   magic;
    uint64_t                   handle;
    d3d12_pe_device_t         *dev;
    D3D12_DESCRIPTOR_HEAP_DESC desc;
    uint64_t                   cpu_start;
    uint64_t                   gpu_start;
    uint32_t                   inc_size;
} d3d12_pe_desc_heap_t;

typedef struct d3d12_pe_fence {
    ID3D12Fence1       iface;
    LONG               refcount;
    uint32_t           magic;
    uint64_t           handle;
    d3d12_pe_device_t *dev;
    D3D12_FENCE_FLAGS  flags;
} d3d12_pe_fence_t;

typedef struct d3d12_pe_pso {
    ID3D12PipelineState iface;
    LONG                refcount;
    uint32_t            magic;
    uint64_t            handle;
    d3d12_pe_device_t  *dev;
} d3d12_pe_pso_t;

typedef struct d3d12_pe_rs {
    ID3D12RootSignature iface;
    LONG                refcount;
    uint32_t            magic;
    uint64_t            handle;
    d3d12_pe_device_t  *dev;
} d3d12_pe_rs_t;

typedef struct d3d12_pe_csig {
    ID3D12CommandSignature iface;
    LONG                   refcount;
    uint32_t               magic;
    uint64_t               handle;
    d3d12_pe_device_t     *dev;
} d3d12_pe_csig_t;

typedef struct d3d12_pe_qheap {
    ID3D12QueryHeap       iface;
    LONG                  refcount;
    uint32_t              magic;
    uint64_t              handle;
    d3d12_pe_device_t    *dev;
    D3D12_QUERY_HEAP_DESC desc;
} d3d12_pe_qheap_t;

typedef struct d3d12_pe_blob {
    ID3D10Blob iface;
    LONG       refcount;
    uint32_t   magic;
    size_t     size;
    void      *data;
} d3d12_pe_blob_t;

/* Shared internal helpers (implemented in d3d12_pe_exports.c / device / cmdlist). */
int      d3d12_pe_guid_eq(REFIID a, REFIID b);
void     d3d12_pe_copy_str(char *dst, size_t dst_cap, const char *src);
void     d3d12_pe_log_unhandled_qi(const char *obj, REFIID riid);
void     d3d12_pe_log_stub(const char *fn);
HRESULT  d3d12_pe_create_blob(const void *data, size_t size, ID3DBlob **out_blob);
HRESULT  d3d12_pe_create_device_obj(uint64_t handle, const uint32_t desc_inc[4],
                                    IUnknown *adapter, REFIID riid, void **out_dev);
HRESULT  d3d12_pe_device_get_adapter(d3d12_pe_device_t *dev, REFIID riid, void **out_adapter);
HRESULT  d3d12_pe_create_cmdlist_obj(d3d12_pe_device_t *dev, uint64_t handle,
                                     D3D12_COMMAND_LIST_TYPE type, REFIID riid, void **out_cl);
HRESULT  d3d12_pe_wrap_res_obj(d3d12_pe_device_t *d, uint64_t h, uint64_t va,
                               const D3D12_RESOURCE_DESC *rd, const D3D12_HEAP_PROPERTIES *hp,
                               D3D12_HEAP_FLAGS hflags, REFIID riid, void **out_res);
void     d3d12_pe_queue_init_swapchain_factories(d3d12_pe_queue_t *q);
HRESULT  d3d12_pe_queue_qi_swapchain(d3d12_pe_queue_t *q, REFIID riid, void **ppv);

/* Opaque display & input bridge (implemented in d3d12_pe_display.c). */
typedef struct d3d12_pe_disp d3d12_pe_disp_t;
void             d3d12_pe_display_resolve_dims(HWND hwnd, uint32_t *io_w, uint32_t *io_h);
d3d12_pe_disp_t *d3d12_pe_display_create(HWND hwnd_or_null, uint32_t w, uint32_t h);
void             d3d12_pe_display_resize(d3d12_pe_disp_t *disp, uint32_t w, uint32_t h);
void             d3d12_pe_display_present(d3d12_pe_disp_t *disp);
void             d3d12_pe_display_destroy(d3d12_pe_disp_t *disp);
HRESULT  d3d12_pe_device_get_child_ref(d3d12_pe_device_t *dev, REFIID riid, void **out_dev);
void     d3d12_pe_device_addref(d3d12_pe_device_t *dev);
void     d3d12_pe_device_release(d3d12_pe_device_t *dev);

uint64_t d3d12_pe_res_handle(ID3D12Resource *obj);
uint64_t d3d12_pe_heap_handle(ID3D12Heap *obj);
uint64_t d3d12_pe_desc_heap_handle(ID3D12DescriptorHeap *obj);
uint64_t d3d12_pe_alloc_handle(ID3D12CommandAllocator *obj);
uint64_t d3d12_pe_pso_handle(ID3D12PipelineState *obj);
uint64_t d3d12_pe_rs_handle(ID3D12RootSignature *obj);
uint64_t d3d12_pe_csig_handle(ID3D12CommandSignature *obj);
uint64_t d3d12_pe_cmdlist_handle(ID3D12CommandList *obj);
uint64_t d3d12_pe_fence_handle(ID3D12Fence *obj);
uint64_t d3d12_pe_qheap_handle(ID3D12QueryHeap *obj);
/* Non-blocking async fence wait: claims an idle pool worker only when idle > queued,
 * otherwise spawns an overflow worker so concurrent waits never serialize behind blocked waits. */
HRESULT  d3d12_pe_fence_async_wait(ID3D12Fence *const *fences, const UINT64 *vals,
                                   UINT count, HANDLE ev);

/* ID3D12Device1..8 extension vtable methods (implemented in d3d12_pe_device_ext.c). */
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_pipe_lib(
    ID3D12Device8 *This, const void *blob, SIZE_T blob_size, REFIID riid, void **lib);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_ev_multi(
    ID3D12Device8 *This, ID3D12Fence *const *fences, const UINT64 *values, UINT fence_count,
    D3D12_MULTIPLE_FENCE_WAIT_FLAGS flags, HANDLE ev);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_res_prio(
    ID3D12Device8 *This, UINT count, ID3D12Pageable *const *objs, const D3D12_RESIDENCY_PRIORITY *prios);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_pipe_state(
    ID3D12Device8 *This, const D3D12_PIPELINE_STATE_STREAM_DESC *desc, REFIID riid, void **out_pso);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_open_heap_addr(
    ID3D12Device8 *This, const void *addr, REFIID riid, void **heap);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_open_heap_map(
    ID3D12Device8 *This, HANDLE mapping, REFIID riid, void **heap);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enqueue_resident(
    ID3D12Device8 *This, D3D12_RESIDENCY_FLAGS flags, UINT num_objs,
    ID3D12Pageable *const *objs, ID3D12Fence *fence, UINT64 fence_val);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_cl1(
    ID3D12Device8 *This, UINT node_mask, D3D12_COMMAND_LIST_TYPE type,
    D3D12_COMMAND_LIST_FLAGS flags, REFIID riid, void **out_cl);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_prot_sess(
    ID3D12Device8 *This, const D3D12_PROTECTED_RESOURCE_SESSION_DESC *desc, REFIID riid, void **sess);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_committed1(
    ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hflags,
    const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv,
    ID3D12ProtectedResourceSession *prot, REFIID riid, void **out_res);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_heap1(
    ID3D12Device8 *This, const D3D12_HEAP_DESC *desc, ID3D12ProtectedResourceSession *prot,
    REFIID riid, void **out_hp);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_reserved1(
    ID3D12Device8 *This, const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES state,
    const D3D12_CLEAR_VALUE *cv, ID3D12ProtectedResourceSession *prot, REFIID riid, void **out_res);
D3D12_RESOURCE_ALLOCATION_INFO *STDMETHODCALLTYPE d3d12_pe_dev_get_alloc_info1(
    ID3D12Device8 *This, D3D12_RESOURCE_ALLOCATION_INFO *ret, UINT vis_mask,
    UINT num_descs, const D3D12_RESOURCE_DESC *descs, D3D12_RESOURCE_ALLOCATION_INFO1 *info1);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_lifetime(
    ID3D12Device8 *This, ID3D12LifetimeOwner *owner, REFIID riid, void **tracker);
void STDMETHODCALLTYPE d3d12_pe_dev_remove_device(ID3D12Device8 *This);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enum_meta(
    ID3D12Device8 *This, UINT *count, D3D12_META_COMMAND_DESC *descs);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enum_meta_params(
    ID3D12Device8 *This, const GUID *const cmd_id, D3D12_META_COMMAND_PARAMETER_STAGE stage,
    UINT *total_bytes, UINT *param_count, D3D12_META_COMMAND_PARAMETER_DESC *descs);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_meta(
    ID3D12Device8 *This, const GUID *const cmd_id, UINT node_mask, const void *params,
    SIZE_T params_bytes, REFIID riid, void **out_meta);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_state_obj(
    ID3D12Device8 *This, const D3D12_STATE_OBJECT_DESC *desc, REFIID riid, void **out_so);
void STDMETHODCALLTYPE d3d12_pe_dev_get_rt_prebuild(
    ID3D12Device8 *This, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS *desc,
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO *info);
D3D12_DRIVER_MATCHING_IDENTIFIER_STATUS STDMETHODCALLTYPE d3d12_pe_dev_check_driver_id(
    ID3D12Device8 *This, D3D12_SERIALIZED_DATA_TYPE data_type,
    const D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER *id);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_bg_mode(
    ID3D12Device8 *This, D3D12_BACKGROUND_PROCESSING_MODE mode,
    D3D12_MEASUREMENTS_ACTION action, HANDLE ev, WINBOOL *further_desired);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_add_to_state_obj(
    ID3D12Device8 *This, const D3D12_STATE_OBJECT_DESC *addition,
    ID3D12StateObject *base, REFIID riid, void **out_so);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_prot_sess1(
    ID3D12Device8 *This, const D3D12_PROTECTED_RESOURCE_SESSION_DESC1 *desc,
    REFIID riid, void **sess);
D3D12_RESOURCE_ALLOCATION_INFO *STDMETHODCALLTYPE d3d12_pe_dev_get_alloc_info2(
    ID3D12Device8 *This, D3D12_RESOURCE_ALLOCATION_INFO *ret, UINT vis_mask,
    UINT num_descs, const D3D12_RESOURCE_DESC1 *descs, D3D12_RESOURCE_ALLOCATION_INFO1 *info1);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_committed2(
    ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hflags,
    const D3D12_RESOURCE_DESC1 *rd, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv,
    ID3D12ProtectedResourceSession *prot, REFIID riid, void **out_res);
HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_placed1(
    ID3D12Device8 *This, ID3D12Heap *heap, UINT64 heap_off, const D3D12_RESOURCE_DESC1 *rd,
    D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv, REFIID riid, void **out_res);
void STDMETHODCALLTYPE d3d12_pe_dev_create_sf_uav(
    ID3D12Device8 *This, ID3D12Resource *target, ID3D12Resource *feedback,
    D3D12_CPU_DESCRIPTOR_HANDLE dst_desc);
void STDMETHODCALLTYPE d3d12_pe_dev_get_footprints1(
    ID3D12Device8 *This, const D3D12_RESOURCE_DESC1 *rd, UINT first_sub, UINT num_sub,
    UINT64 base_off, D3D12_PLACED_SUBRESOURCE_FOOTPRINT *layouts, UINT *num_rows,
    UINT64 *row_sizes, UINT64 *total_bytes);

#endif /* VKD3D_PE_INTERNAL_H */

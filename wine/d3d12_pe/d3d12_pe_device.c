/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_device.c
 * Thin Win32 COM vtables for ID3D12Device and non-command-list child objects
 * (Queue, Allocator, Heap, Resource, DescriptorHeap, Fence, RootSignature,
 * PipelineState, CommandSignature), delegating to bs-patron-winegen's Vkd3dRpc*.
 */
#include "d3d12_pe_internal.h"

_Static_assert(sizeof(D3D12_CPU_DESCRIPTOR_HANDLE) == 8u, "CPU descriptor handle 64-bit");
_Static_assert(sizeof(D3D12_BLEND_DESC) == 328u, "D3D12_BLEND_DESC ABI size");
_Static_assert(sizeof(D3D12_RASTERIZER_DESC) == 44u, "D3D12_RASTERIZER_DESC ABI size");
_Static_assert(sizeof(D3D12_DEPTH_STENCIL_DESC) == 52u, "D3D12_DEPTH_STENCIL_DESC ABI size");

/* ---- Common ID3D12Object Stubs ---- */

static HRESULT STDMETHODCALLTYPE obj_get_priv(void *This, REFGUID g, UINT *sz, void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE obj_set_priv(void *This, REFGUID g, UINT sz, const void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE obj_set_priv_if(void *This, REFGUID g, const IUnknown *d) {
    (void)This; (void)g; (void)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE obj_set_name(void *This, const WCHAR *name) {
    (void)This; (void)name;
    return S_OK;
}

/* ---- Handle Extractors ---- */

uint64_t d3d12_pe_res_handle(ID3D12Resource *obj) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)obj;
    return (r && r->magic == D3D12_PE_MAGIC_RES) ? r->handle : 0ull;
}
uint64_t d3d12_pe_heap_handle(ID3D12Heap *obj) {
    d3d12_pe_heap_t *h = (d3d12_pe_heap_t *)obj;
    return (h && h->magic == D3D12_PE_MAGIC_HEAP) ? h->handle : 0ull;
}
uint64_t d3d12_pe_desc_heap_handle(ID3D12DescriptorHeap *obj) {
    d3d12_pe_desc_heap_t *h = (d3d12_pe_desc_heap_t *)obj;
    return (h && h->magic == D3D12_PE_MAGIC_DESC_HEAP) ? h->handle : 0ull;
}
uint64_t d3d12_pe_alloc_handle(ID3D12CommandAllocator *obj) {
    d3d12_pe_alloc_t *a = (d3d12_pe_alloc_t *)obj;
    return (a && a->magic == D3D12_PE_MAGIC_ALLOC) ? a->handle : 0ull;
}
uint64_t d3d12_pe_pso_handle(ID3D12PipelineState *obj) {
    d3d12_pe_pso_t *p = (d3d12_pe_pso_t *)obj;
    return (p && p->magic == D3D12_PE_MAGIC_PSO) ? p->handle : 0ull;
}
uint64_t d3d12_pe_rs_handle(ID3D12RootSignature *obj) {
    d3d12_pe_rs_t *r = (d3d12_pe_rs_t *)obj;
    return (r && r->magic == D3D12_PE_MAGIC_ROOT_SIG) ? r->handle : 0ull;
}
uint64_t d3d12_pe_csig_handle(ID3D12CommandSignature *obj) {
    d3d12_pe_csig_t *c = (d3d12_pe_csig_t *)obj;
    return (c && c->magic == D3D12_PE_MAGIC_CMD_SIG) ? c->handle : 0ull;
}
uint64_t d3d12_pe_cmdlist_handle(ID3D12CommandList *obj) {
    d3d12_pe_cmdlist_t *c = (d3d12_pe_cmdlist_t *)obj;
    return (c && c->magic == D3D12_PE_MAGIC_CMDLIST) ? c->handle : 0ull;
}
uint64_t d3d12_pe_fence_handle(ID3D12Fence *obj) {
    d3d12_pe_fence_t *f = (d3d12_pe_fence_t *)obj;
    return (f && f->magic == D3D12_PE_MAGIC_FENCE) ? f->handle : 0ull;
}
uint64_t d3d12_pe_qheap_handle(ID3D12QueryHeap *obj) {
    d3d12_pe_qheap_t *q = (d3d12_pe_qheap_t *)obj;
    return (q && q->magic == D3D12_PE_MAGIC_QHEAP) ? q->handle : 0ull;
}

/* ---- ID3D12CommandQueue ---- */

static HRESULT STDMETHODCALLTYPE q_qi(ID3D12CommandQueue *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12CommandQueue)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    HRESULT hr = d3d12_pe_queue_qi_swapchain((d3d12_pe_queue_t *)This, riid, ppv);
    if (hr == E_NOINTERFACE) d3d12_pe_log_unhandled_qi("ID3D12CommandQueue", riid);
    return hr;
}
static ULONG STDMETHODCALLTYPE q_addref(ID3D12CommandQueue *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_queue_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE q_release(ID3D12CommandQueue *This) {
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&q->refcount);
    if (ref == 0u) {
        if (q->handle) (void)Vkd3dRpcReleaseObj(q->handle);
        d3d12_pe_device_release(q->dev);
        q->magic = 0u;
        bs_wine_patron_free(q);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE q_get_dev(ID3D12CommandQueue *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_queue_t *)This)->dev, riid, dev);
}
static void STDMETHODCALLTYPE q_update_tiles(ID3D12CommandQueue *This, ID3D12Resource *r, UINT rc,
    const D3D12_TILED_RESOURCE_COORDINATE *c, const D3D12_TILE_REGION_SIZE *s, ID3D12Heap *h,
    UINT n, const D3D12_TILE_RANGE_FLAGS *rf, const UINT *ho, const UINT *tc, D3D12_TILE_MAPPING_FLAGS f) {
    (void)This; (void)r; (void)rc; (void)c; (void)s; (void)h; (void)n; (void)rf; (void)ho; (void)tc; (void)f;
}
static void STDMETHODCALLTYPE q_copy_tiles(ID3D12CommandQueue *This, ID3D12Resource *d,
    const D3D12_TILED_RESOURCE_COORDINATE *dc, ID3D12Resource *s,
    const D3D12_TILED_RESOURCE_COORDINATE *sc, const D3D12_TILE_REGION_SIZE *sz, D3D12_TILE_MAPPING_FLAGS f) {
    (void)This; (void)d; (void)dc; (void)s; (void)sc; (void)sz; (void)f;
}
static void STDMETHODCALLTYPE q_execute(ID3D12CommandQueue *This, UINT count,
                                        ID3D12CommandList *const *lists) {
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This;
    if (count == 0u || !lists) return;
    uint64_t stack_h[64];
    uint64_t *hs = (count <= 64u) ? stack_h
                                  : (uint64_t *)bs_wine_patron_calloc(count, sizeof(uint64_t));
    if (!hs) return;
    for (UINT i = 0u; i < count; i++) hs[i] = d3d12_pe_cmdlist_handle(lists[i]);
    (void)Vkd3dRpcQueueExecute(q->handle, hs, count);
    if (hs != stack_h) bs_wine_patron_free(hs);
}
static void STDMETHODCALLTYPE q_marker(ID3D12CommandQueue *This, UINT m, const void *d, UINT sz) {
    (void)This; (void)m; (void)d; (void)sz;
}
static void STDMETHODCALLTYPE q_end_ev(ID3D12CommandQueue *This) { (void)This; }
static HRESULT STDMETHODCALLTYPE q_signal(ID3D12CommandQueue *This, ID3D12Fence *fence, UINT64 val) {
    uint64_t fh = d3d12_pe_fence_handle(fence);
    if (!fh) return E_INVALIDARG;
    return (HRESULT)Vkd3dRpcQueueSignal(((d3d12_pe_queue_t *)This)->handle, fh, val);
}
static HRESULT STDMETHODCALLTYPE q_wait(ID3D12CommandQueue *This, ID3D12Fence *fence, UINT64 val) {
    uint64_t fh = d3d12_pe_fence_handle(fence);
    if (!fh) return E_INVALIDARG;
    return (HRESULT)Vkd3dRpcQueueWait(((d3d12_pe_queue_t *)This)->handle, fh, val);
}
static HRESULT STDMETHODCALLTYPE q_ts_freq(ID3D12CommandQueue *This, UINT64 *freq) {
    (void)This;
    if (!freq) return E_INVALIDARG;
    *freq = 1000000000ull;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE q_clock_cal(ID3D12CommandQueue *This, UINT64 *gpu, UINT64 *cpu) {
    (void)This;
    LARGE_INTEGER li;
    li.QuadPart = 0;
    (void)QueryPerformanceCounter(&li);
    if (gpu) *gpu = (UINT64)li.QuadPart;
    if (cpu) *cpu = (UINT64)li.QuadPart;
    return S_OK;
}
static D3D12_COMMAND_QUEUE_DESC *STDMETHODCALLTYPE q_get_desc(ID3D12CommandQueue *This,
                                                              D3D12_COMMAND_QUEUE_DESC *ret) {
    if (ret) bs_wine_patron_copy(ret, &((d3d12_pe_queue_t *)This)->desc, sizeof(*ret));
    return ret;
}

static const ID3D12CommandQueueVtbl kQueueVtbl = {
    .QueryInterface          = q_qi,
    .AddRef                  = q_addref,
    .Release                 = q_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandQueue *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandQueue *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandQueue *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandQueue *, const WCHAR *))obj_set_name,
    .GetDevice               = q_get_dev,
    .UpdateTileMappings      = q_update_tiles,
    .CopyTileMappings        = q_copy_tiles,
    .ExecuteCommandLists     = q_execute,
    .SetMarker               = q_marker,
    .BeginEvent              = q_marker,
    .EndEvent                = q_end_ev,
    .Signal                  = q_signal,
    .Wait                    = q_wait,
    .GetTimestampFrequency   = q_ts_freq,
    .GetClockCalibration     = q_clock_cal,
    .GetDesc                 = q_get_desc,
};

/* ---- ID3D12CommandAllocator ---- */

static HRESULT STDMETHODCALLTYPE al_qi(ID3D12CommandAllocator *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12CommandAllocator)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12CommandAllocator", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE al_addref(ID3D12CommandAllocator *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_alloc_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE al_release(ID3D12CommandAllocator *This) {
    d3d12_pe_alloc_t *a = (d3d12_pe_alloc_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&a->refcount);
    if (ref == 0u) {
        if (a->handle) (void)Vkd3dRpcReleaseObj(a->handle);
        d3d12_pe_device_release(a->dev);
        a->magic = 0u;
        bs_wine_patron_free(a);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE al_get_dev(ID3D12CommandAllocator *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_alloc_t *)This)->dev, riid, dev);
}
static HRESULT STDMETHODCALLTYPE al_reset(ID3D12CommandAllocator *This) {
    return (HRESULT)Vkd3dRpcResetAllocator(((d3d12_pe_alloc_t *)This)->handle);
}

static const ID3D12CommandAllocatorVtbl kAllocVtbl = {
    .QueryInterface          = al_qi,
    .AddRef                  = al_addref,
    .Release                 = al_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandAllocator *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandAllocator *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandAllocator *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandAllocator *, const WCHAR *))obj_set_name,
    .GetDevice               = al_get_dev,
    .Reset                   = al_reset,
};

/* ---- ID3D12Heap1 ---- */

static HRESULT STDMETHODCALLTYPE hp_qi(ID3D12Heap1 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Heap) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Heap1)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12Heap1", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE hp_addref(ID3D12Heap1 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_heap_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE hp_release(ID3D12Heap1 *This) {
    d3d12_pe_heap_t *h = (d3d12_pe_heap_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&h->refcount);
    if (ref == 0u) {
        if (h->handle) (void)Vkd3dRpcReleaseObj(h->handle);
        d3d12_pe_device_release(h->dev);
        h->magic = 0u;
        bs_wine_patron_free(h);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE hp_get_dev(ID3D12Heap1 *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_heap_t *)This)->dev, riid, dev);
}
static D3D12_HEAP_DESC *STDMETHODCALLTYPE hp_get_desc(ID3D12Heap1 *This, D3D12_HEAP_DESC *ret) {
    if (ret) bs_wine_patron_copy(ret, &((d3d12_pe_heap_t *)This)->desc, sizeof(*ret));
    return ret;
}
static HRESULT STDMETHODCALLTYPE hp_get_prot(ID3D12Heap1 *This, REFIID riid, void **sess) {
    (void)This; (void)riid;
    if (sess) *sess = NULL;
    return DXGI_ERROR_NOT_FOUND;
}

static const ID3D12Heap1Vtbl kHeapVtbl = {
    .QueryInterface              = hp_qi,
    .AddRef                      = hp_addref,
    .Release                     = hp_release,
    .GetPrivateData              = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Heap1 *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData              = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Heap1 *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Heap1 *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Heap1 *, const WCHAR *))obj_set_name,
    .GetDevice                   = hp_get_dev,
    .GetDesc                     = hp_get_desc,
    .GetProtectedResourceSession = hp_get_prot,
};

/* ---- ID3D12Resource2 ---- */

static HRESULT STDMETHODCALLTYPE res_qi(ID3D12Resource2 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Resource) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Resource1) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Resource2)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12Resource2", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE res_addref(ID3D12Resource2 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_res_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE res_release(ID3D12Resource2 *This) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&r->refcount);
    if (ref == 0u) {
        if (r->handle) (void)Vkd3dRpcReleaseObj(r->handle);
        d3d12_pe_device_release(r->dev);
        r->magic = 0u;
        bs_wine_patron_free(r);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE res_get_dev(ID3D12Resource2 *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_res_t *)This)->dev, riid, dev);
}
static HRESULT STDMETHODCALLTYPE res_map(ID3D12Resource2 *This, UINT subres,
                                         const D3D12_RANGE *range, void **data) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)This;
    uint64_t host_ptr = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcResMap(
        r->handle, subres, range ? 1u : 0u,
        range ? (uint64_t)range->Begin : 0ull,
        range ? (uint64_t)range->End : 0ull, &host_ptr);
    if (SUCCEEDED(hr) && data) *data = (void *)(uintptr_t)host_ptr;
    return hr;
}
static void STDMETHODCALLTYPE res_unmap(ID3D12Resource2 *This, UINT subres,
                                        const D3D12_RANGE *range) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)This;
    (void)Vkd3dRpcResUnmap(
        r->handle, subres, range ? 1u : 0u,
        range ? (uint64_t)range->Begin : 0ull,
        range ? (uint64_t)range->End : 0ull);
}
static D3D12_RESOURCE_DESC *STDMETHODCALLTYPE res_get_desc(ID3D12Resource2 *This,
                                                           D3D12_RESOURCE_DESC *ret) {
    if (ret) bs_wine_patron_copy(ret, &((d3d12_pe_res_t *)This)->desc, sizeof(*ret));
    return ret;
}
static D3D12_GPU_VIRTUAL_ADDRESS STDMETHODCALLTYPE res_get_va(ID3D12Resource2 *This) {
    return ((d3d12_pe_res_t *)This)->gpu_va;
}
static HRESULT STDMETHODCALLTYPE res_write_sub(ID3D12Resource2 *This, UINT sub, const D3D12_BOX *box,
                                               const void *src, UINT rp, UINT sp) {
    (void)This; (void)sub; (void)box; (void)src; (void)rp; (void)sp;
    d3d12_pe_log_stub("ID3D12Resource::WriteToSubresource");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE res_read_sub(ID3D12Resource2 *This, void *dst, UINT rp, UINT sp,
                                              UINT sub, const D3D12_BOX *box) {
    (void)This; (void)dst; (void)rp; (void)sp; (void)sub; (void)box;
    d3d12_pe_log_stub("ID3D12Resource::ReadFromSubresource");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE res_get_heap_props(ID3D12Resource2 *This,
                                                    D3D12_HEAP_PROPERTIES *props,
                                                    D3D12_HEAP_FLAGS *flags) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)This;
    if (props) bs_wine_patron_copy(props, &r->heap_props, sizeof(*props));
    if (flags) *flags = r->heap_flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE res_get_prot(ID3D12Resource2 *This, REFIID riid, void **sess) {
    (void)This; (void)riid;
    if (sess) *sess = NULL;
    return DXGI_ERROR_NOT_FOUND;
}
static D3D12_RESOURCE_DESC1 *STDMETHODCALLTYPE res_get_desc1(ID3D12Resource2 *This,
                                                             D3D12_RESOURCE_DESC1 *ret) {
    if (!ret) return ret;
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)This;
    bs_wine_patron_zero(ret, sizeof(*ret));
    ret->Dimension        = r->desc.Dimension;
    ret->Alignment        = r->desc.Alignment;
    ret->Width            = r->desc.Width;
    ret->Height           = r->desc.Height;
    ret->DepthOrArraySize = r->desc.DepthOrArraySize;
    ret->MipLevels        = r->desc.MipLevels;
    ret->Format           = r->desc.Format;
    ret->SampleDesc       = r->desc.SampleDesc;
    ret->Layout           = r->desc.Layout;
    ret->Flags            = r->desc.Flags;
    return ret;
}

static const ID3D12Resource2Vtbl kResVtbl = {
    .QueryInterface              = res_qi,
    .AddRef                      = res_addref,
    .Release                     = res_release,
    .GetPrivateData              = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Resource2 *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData              = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Resource2 *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Resource2 *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Resource2 *, const WCHAR *))obj_set_name,
    .GetDevice                   = res_get_dev,
    .Map                         = res_map,
    .Unmap                       = res_unmap,
    .GetDesc                     = res_get_desc,
    .GetGPUVirtualAddress        = res_get_va,
    .WriteToSubresource          = res_write_sub,
    .ReadFromSubresource         = res_read_sub,
    .GetHeapProperties           = res_get_heap_props,
    .GetProtectedResourceSession = res_get_prot,
    .GetDesc1                    = res_get_desc1,
};

/* ---- ID3D12DescriptorHeap ---- */

static HRESULT STDMETHODCALLTYPE dh_qi(ID3D12DescriptorHeap *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DescriptorHeap)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12DescriptorHeap", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE dh_addref(ID3D12DescriptorHeap *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_desc_heap_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE dh_release(ID3D12DescriptorHeap *This) {
    d3d12_pe_desc_heap_t *h = (d3d12_pe_desc_heap_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&h->refcount);
    if (ref == 0u) {
        if (h->handle) (void)Vkd3dRpcReleaseObj(h->handle);
        d3d12_pe_device_release(h->dev);
        h->magic = 0u;
        bs_wine_patron_free(h);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE dh_get_dev(ID3D12DescriptorHeap *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_desc_heap_t *)This)->dev, riid, dev);
}
static D3D12_DESCRIPTOR_HEAP_DESC *STDMETHODCALLTYPE dh_get_desc(ID3D12DescriptorHeap *This,
                                                                 D3D12_DESCRIPTOR_HEAP_DESC *ret) {
    if (ret) bs_wine_patron_copy(ret, &((d3d12_pe_desc_heap_t *)This)->desc, sizeof(*ret));
    return ret;
}
static D3D12_CPU_DESCRIPTOR_HANDLE *STDMETHODCALLTYPE dh_cpu_start(ID3D12DescriptorHeap *This,
                                                                   D3D12_CPU_DESCRIPTOR_HANDLE *ret) {
    if (ret) ret->ptr = (SIZE_T)((d3d12_pe_desc_heap_t *)This)->cpu_start;
    return ret;
}
static D3D12_GPU_DESCRIPTOR_HANDLE *STDMETHODCALLTYPE dh_gpu_start(ID3D12DescriptorHeap *This,
                                                                   D3D12_GPU_DESCRIPTOR_HANDLE *ret) {
    if (ret) ret->ptr = ((d3d12_pe_desc_heap_t *)This)->gpu_start;
    return ret;
}

static const ID3D12DescriptorHeapVtbl kDescHeapVtbl = {
    .QueryInterface                     = dh_qi,
    .AddRef                             = dh_addref,
    .Release                            = dh_release,
    .GetPrivateData                     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData                     = (HRESULT (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface            = (HRESULT (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                            = (HRESULT (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, const WCHAR *))obj_set_name,
    .GetDevice                          = dh_get_dev,
    .GetDesc                            = dh_get_desc,
    .GetCPUDescriptorHandleForHeapStart = dh_cpu_start,
    .GetGPUDescriptorHandleForHeapStart = dh_gpu_start,
};

/* ---- ID3D12Fence1 ---- */

static HRESULT STDMETHODCALLTYPE fn_qi(ID3D12Fence1 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Fence) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Fence1)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12Fence1", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fn_addref(ID3D12Fence1 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_fence_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE fn_release(ID3D12Fence1 *This) {
    d3d12_pe_fence_t *f = (d3d12_pe_fence_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&f->refcount);
    if (ref == 0u) {
        if (f->handle) (void)Vkd3dRpcReleaseObj(f->handle);
        d3d12_pe_device_release(f->dev);
        f->magic = 0u;
        bs_wine_patron_free(f);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE fn_get_dev(ID3D12Fence1 *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_fence_t *)This)->dev, riid, dev);
}
static UINT64 STDMETHODCALLTYPE fn_get_val(ID3D12Fence1 *This) {
    uint64_t val = 0ull;
    (void)Vkd3dRpcFenceGetValue(((d3d12_pe_fence_t *)This)->handle, &val);
    return val;
}
#define PE_FENCE_POOL_MAX_IDLE 16u

typedef struct pe_fence_wait_job {
    struct pe_fence_wait_job *next;
    HANDLE                    ev;
    uint8_t                   owns_ev;
    UINT                      count;
    ID3D12Fence             **fences;
    UINT64                   *vals;
    ID3D12Fence              *inline_fence;
    UINT64                    inline_val;
} pe_fence_wait_job_t;

static struct {
    LONG                 init_state;
    CRITICAL_SECTION     cs;
    CONDITION_VARIABLE   cv;
    pe_fence_wait_job_t *head;
    pe_fence_wait_job_t *tail;
    uint32_t             idle_workers;
    uint32_t             queued_jobs;
    uint32_t             total_workers;
} g_fence_pool;

static void pe_fence_pool_ensure_init(void) {
    if (InterlockedCompareExchange(&g_fence_pool.init_state, 0, 0) == 2) return;
    if (InterlockedCompareExchange(&g_fence_pool.init_state, 1, 0) == 0) {
        InitializeCriticalSection(&g_fence_pool.cs);
        InitializeConditionVariable(&g_fence_pool.cv);
        InterlockedExchange(&g_fence_pool.init_state, 2);
        return;
    }
    while (InterlockedCompareExchange(&g_fence_pool.init_state, 0, 0) != 2) {
        SwitchToThread();
    }
}

static void pe_fence_run_job(pe_fence_wait_job_t *job) {
    if (!job) return;
    int all_ok = 1;
    for (UINT i = 0u; i < job->count; i++) {
        uint64_t fh = d3d12_pe_fence_handle(job->fences[i]);
        if (!fh || FAILED((HRESULT)Vkd3dRpcFenceWait(fh, job->vals[i]))) {
            all_ok = 0;
            break;
        }
    }
    if (all_ok && job->ev) (void)SetEvent(job->ev);
    if (job->owns_ev && job->ev) (void)CloseHandle(job->ev);
    for (UINT i = 0u; i < job->count; i++) {
        if (job->fences[i]) (void)job->fences[i]->lpVtbl->Release(job->fences[i]);
    }
    if (job->count > 1u) {
        bs_wine_patron_free(job->fences);
        bs_wine_patron_free(job->vals);
    }
    bs_wine_patron_free(job);
}

static DWORD WINAPI pe_fence_pool_worker(LPVOID arg) {
    pe_fence_wait_job_t *job = (pe_fence_wait_job_t *)arg;
    if (job) pe_fence_run_job(job);
    EnterCriticalSection(&g_fence_pool.cs);
    for (;;) {
        if (g_fence_pool.head) {
            job = g_fence_pool.head;
            g_fence_pool.head = job->next;
            if (!g_fence_pool.head) g_fence_pool.tail = NULL;
            if (g_fence_pool.queued_jobs > 0u) g_fence_pool.queued_jobs--;
            LeaveCriticalSection(&g_fence_pool.cs);
            pe_fence_run_job(job);
            EnterCriticalSection(&g_fence_pool.cs);
            continue;
        }
        if (g_fence_pool.idle_workers >= PE_FENCE_POOL_MAX_IDLE) {
            if (g_fence_pool.total_workers > 0u) g_fence_pool.total_workers--;
            LeaveCriticalSection(&g_fence_pool.cs);
            return 0u;
        }
        g_fence_pool.idle_workers++;
        (void)SleepConditionVariableCS(&g_fence_pool.cv, &g_fence_pool.cs, INFINITE);
        if (g_fence_pool.idle_workers > 0u) g_fence_pool.idle_workers--;
    }
}

HRESULT d3d12_pe_fence_async_wait(ID3D12Fence *const *fences, const UINT64 *vals,
                                  UINT count, HANDLE ev) {
    if (!fences || !vals || count == 0u || !ev) return E_INVALIDARG;
    for (UINT i = 0u; i < count; i++) {
        if (!d3d12_pe_fence_handle(fences[i])) return E_INVALIDARG;
    }
    pe_fence_wait_job_t *job = (pe_fence_wait_job_t *)bs_wine_patron_calloc(1u, sizeof(*job));
    if (!job) return E_OUTOFMEMORY;
    job->count = count;
    if (count == 1u) {
        job->inline_fence = fences[0];
        job->inline_val   = vals[0];
        job->fences       = &job->inline_fence;
        job->vals         = &job->inline_val;
    } else {
        job->fences = (ID3D12Fence **)bs_wine_patron_calloc(count, sizeof(ID3D12Fence *));
        job->vals   = (UINT64 *)bs_wine_patron_calloc(count, sizeof(UINT64));
        if (!job->fences || !job->vals) {
            bs_wine_patron_free(job->fences);
            bs_wine_patron_free(job->vals);
            bs_wine_patron_free(job);
            return E_OUTOFMEMORY;
        }
        for (UINT i = 0u; i < count; i++) {
            job->fences[i] = fences[i];
            job->vals[i]   = vals[i];
        }
    }
    HANDLE dup = NULL;
    HANDLE cur_proc = GetCurrentProcess();
    if (DuplicateHandle(cur_proc, ev, cur_proc, &dup, EVENT_MODIFY_STATE, FALSE, 0) && dup) {
        job->ev      = dup;
        job->owns_ev = 1u;
    } else {
        job->ev      = ev;
        job->owns_ev = 0u;
    }
    for (UINT i = 0u; i < count; i++) (void)job->fences[i]->lpVtbl->AddRef(job->fences[i]);

    pe_fence_pool_ensure_init();
    EnterCriticalSection(&g_fence_pool.cs);
    if (g_fence_pool.idle_workers > g_fence_pool.queued_jobs) {
        if (g_fence_pool.tail) g_fence_pool.tail->next = job;
        else                   g_fence_pool.head       = job;
        g_fence_pool.tail = job;
        g_fence_pool.queued_jobs++;
        WakeConditionVariable(&g_fence_pool.cv);
        LeaveCriticalSection(&g_fence_pool.cs);
        return S_OK;
    }
    g_fence_pool.total_workers++;
    LeaveCriticalSection(&g_fence_pool.cs);

    HANDLE th = CreateThread(NULL, 0u, pe_fence_pool_worker, job, 0u, NULL);
    if (th) {
        (void)CloseHandle(th);
        return S_OK;
    }
    EnterCriticalSection(&g_fence_pool.cs);
    if (g_fence_pool.total_workers > 0u) g_fence_pool.total_workers--;
    LeaveCriticalSection(&g_fence_pool.cs);
    pe_fence_run_job(job);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fn_set_event(ID3D12Fence1 *This, UINT64 val, HANDLE ev) {
    d3d12_pe_fence_t *f = (d3d12_pe_fence_t *)This;
    if (ev) {
        uint64_t cur = 0ull;
        if (SUCCEEDED((HRESULT)Vkd3dRpcFenceGetValue(f->handle, &cur)) && cur >= val) {
            (void)SetEvent(ev);
            return S_OK;
        }
        ID3D12Fence *f_ptr = (ID3D12Fence *)This;
        return d3d12_pe_fence_async_wait(&f_ptr, &val, 1u, ev);
    }
    return (HRESULT)Vkd3dRpcFenceWait(f->handle, val);
}
static HRESULT STDMETHODCALLTYPE fn_signal(ID3D12Fence1 *This, UINT64 val) {
    return (HRESULT)Vkd3dRpcFenceSignalCpu(((d3d12_pe_fence_t *)This)->handle, val);
}
static D3D12_FENCE_FLAGS STDMETHODCALLTYPE fn_get_flags(ID3D12Fence1 *This) {
    return ((d3d12_pe_fence_t *)This)->flags;
}

static const ID3D12Fence1Vtbl kFenceVtbl = {
    .QueryInterface          = fn_qi,
    .AddRef                  = fn_addref,
    .Release                 = fn_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Fence1 *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Fence1 *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Fence1 *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Fence1 *, const WCHAR *))obj_set_name,
    .GetDevice               = fn_get_dev,
    .GetCompletedValue       = fn_get_val,
    .SetEventOnCompletion    = fn_set_event,
    .Signal                  = fn_signal,
    .GetCreationFlags        = fn_get_flags,
};

/* ---- ID3D12RootSignature, ID3D12PipelineState, ID3D12CommandSignature ---- */

static HRESULT STDMETHODCALLTYPE rs_qi(ID3D12RootSignature *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12RootSignature)) {
        This->lpVtbl->AddRef(This); *ppv = This; return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12RootSignature", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE rs_addref(ID3D12RootSignature *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_rs_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE rs_release(ID3D12RootSignature *This) {
    d3d12_pe_rs_t *r = (d3d12_pe_rs_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&r->refcount);
    if (ref == 0u) {
        if (r->handle) (void)Vkd3dRpcReleaseObj(r->handle);
        d3d12_pe_device_release(r->dev);
        r->magic = 0u;
        bs_wine_patron_free(r);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE rs_get_dev(ID3D12RootSignature *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_rs_t *)This)->dev, riid, dev);
}
static const ID3D12RootSignatureVtbl kRsVtbl = {
    .QueryInterface          = rs_qi,
    .AddRef                  = rs_addref,
    .Release                 = rs_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12RootSignature *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12RootSignature *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12RootSignature *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12RootSignature *, const WCHAR *))obj_set_name,
    .GetDevice               = rs_get_dev,
};

static HRESULT STDMETHODCALLTYPE pso_qi(ID3D12PipelineState *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12PipelineState)) {
        This->lpVtbl->AddRef(This); *ppv = This; return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12PipelineState", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE pso_addref(ID3D12PipelineState *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_pso_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE pso_release(ID3D12PipelineState *This) {
    d3d12_pe_pso_t *p = (d3d12_pe_pso_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&p->refcount);
    if (ref == 0u) {
        if (p->handle) (void)Vkd3dRpcReleaseObj(p->handle);
        d3d12_pe_device_release(p->dev);
        p->magic = 0u;
        bs_wine_patron_free(p);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE pso_get_dev(ID3D12PipelineState *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_pso_t *)This)->dev, riid, dev);
}
static HRESULT STDMETHODCALLTYPE pso_get_blob(ID3D12PipelineState *This, ID3DBlob **blob) {
    (void)This;
    if (blob) *blob = NULL;
    return E_NOTIMPL;
}
static const ID3D12PipelineStateVtbl kPsoVtbl = {
    .QueryInterface          = pso_qi,
    .AddRef                  = pso_addref,
    .Release                 = pso_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12PipelineState *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12PipelineState *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12PipelineState *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12PipelineState *, const WCHAR *))obj_set_name,
    .GetDevice               = pso_get_dev,
    .GetCachedBlob           = pso_get_blob,
};

static HRESULT STDMETHODCALLTYPE csig_qi(ID3D12CommandSignature *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12CommandSignature)) {
        This->lpVtbl->AddRef(This); *ppv = This; return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12CommandSignature", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE csig_addref(ID3D12CommandSignature *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_csig_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE csig_release(ID3D12CommandSignature *This) {
    d3d12_pe_csig_t *c = (d3d12_pe_csig_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&c->refcount);
    if (ref == 0u) {
        if (c->handle) (void)Vkd3dRpcReleaseObj(c->handle);
        d3d12_pe_device_release(c->dev);
        c->magic = 0u;
        bs_wine_patron_free(c);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE csig_get_dev(ID3D12CommandSignature *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_csig_t *)This)->dev, riid, dev);
}
static const ID3D12CommandSignatureVtbl kCsigVtbl = {
    .QueryInterface          = csig_qi,
    .AddRef                  = csig_addref,
    .Release                 = csig_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandSignature *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandSignature *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandSignature *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12CommandSignature *, const WCHAR *))obj_set_name,
    .GetDevice               = csig_get_dev,
};

static HRESULT STDMETHODCALLTYPE qh_qi(ID3D12QueryHeap *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Pageable) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12QueryHeap)) {
        This->lpVtbl->AddRef(This); *ppv = This; return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12QueryHeap", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE qh_addref(ID3D12QueryHeap *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_qheap_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE qh_release(ID3D12QueryHeap *This) {
    d3d12_pe_qheap_t *q = (d3d12_pe_qheap_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&q->refcount);
    if (ref == 0u) {
        if (q->handle) (void)Vkd3dRpcReleaseObj(q->handle);
        d3d12_pe_device_release(q->dev);
        q->magic = 0u;
        bs_wine_patron_free(q);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE qh_get_dev(ID3D12QueryHeap *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_qheap_t *)This)->dev, riid, dev);
}
static const ID3D12QueryHeapVtbl kQheapVtbl = {
    .QueryInterface          = qh_qi,
    .AddRef                  = qh_addref,
    .Release                 = qh_release,
    .GetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12QueryHeap *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData          = (HRESULT (STDMETHODCALLTYPE *)(ID3D12QueryHeap *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface = (HRESULT (STDMETHODCALLTYPE *)(ID3D12QueryHeap *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                 = (HRESULT (STDMETHODCALLTYPE *)(ID3D12QueryHeap *, const WCHAR *))obj_set_name,
    .GetDevice               = qh_get_dev,
};

/* ---- ID3D12Device8 ---- */

static HRESULT STDMETHODCALLTYPE dev_qi(ID3D12Device8 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device1) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device2) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device3) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device4) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device5) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device6) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device7) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12Device8)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12Device8", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE dev_addref(ID3D12Device8 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_device_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE dev_release(ID3D12Device8 *This) {
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&d->refcount);
    if (ref == 0u) {
        if (d->parent_adapter) {
            d->parent_adapter->lpVtbl->Release(d->parent_adapter);
            d->parent_adapter = NULL;
        }
        if (d->handle) (void)Vkd3dRpcReleaseObj(d->handle);
        d->magic = 0u;
        bs_wine_patron_free(d);
    }
    return ref;
}

typedef HRESULT (WINAPI *pfn_create_dxgi_factory1_t)(REFIID riid, void **ppFactory);

static void dev_sync_luid_from_adapter(d3d12_pe_device_t *d, IUnknown *parent) {
    if (!d || !parent) return;
    IDXGIAdapter *ad = NULL;
    if (SUCCEEDED(parent->lpVtbl->QueryInterface(parent, &IID_IDXGIAdapter, (void **)&ad)) && ad) {
        DXGI_ADAPTER_DESC desc;
        bs_wine_patron_zero(&desc, sizeof(desc));
        if (SUCCEEDED(ad->lpVtbl->GetDesc(ad, &desc)) &&
            (desc.AdapterLuid.LowPart != 0u || desc.AdapterLuid.HighPart != 0)) {
            d->luid = desc.AdapterLuid;
        }
        ad->lpVtbl->Release(ad);
    }
}

HRESULT d3d12_pe_device_get_adapter(d3d12_pe_device_t *dev, REFIID riid, void **out_adapter) {
    if (out_adapter) *out_adapter = NULL;
    if (!dev || !out_adapter) return E_INVALIDARG;
    IUnknown *parent = (IUnknown *)InterlockedCompareExchangePointer(
        (void *volatile *)&dev->parent_adapter, NULL, NULL);
    if (!parent) {
        HMODULE h_dxgi = GetModuleHandleA("dxgi.dll");
        if (!h_dxgi) h_dxgi = LoadLibraryA("dxgi.dll");
        pfn_create_dxgi_factory1_t p_fac1 =
            h_dxgi ? (pfn_create_dxgi_factory1_t)(void *)GetProcAddress(h_dxgi, "CreateDXGIFactory1")
                   : NULL;
        IDXGIFactory1 *fac = NULL;
        if (p_fac1 && SUCCEEDED(p_fac1(&IID_IDXGIFactory1, (void **)&fac)) && fac) {
            IDXGIAdapter *ad = NULL;
            if (SUCCEEDED(fac->lpVtbl->EnumAdapters(fac, 0u, &ad)) && ad) {
                IUnknown *prev = (IUnknown *)InterlockedCompareExchangePointer(
                    (void *volatile *)&dev->parent_adapter, (void *)ad, NULL);
                if (prev) {
                    ad->lpVtbl->Release(ad);
                    parent = prev;
                } else {
                    parent = (IUnknown *)ad;
                    dev_sync_luid_from_adapter(dev, parent);
                }
            }
            fac->lpVtbl->Release(fac);
        }
    }
    if (!parent) return E_NOINTERFACE;
    return parent->lpVtbl->QueryInterface(parent, riid, out_adapter);
}

void d3d12_pe_device_addref(d3d12_pe_device_t *dev) {
    if (dev) (void)dev_addref(&dev->iface);
}
void d3d12_pe_device_release(d3d12_pe_device_t *dev) {
    if (dev) (void)dev_release(&dev->iface);
}
HRESULT d3d12_pe_device_get_child_ref(d3d12_pe_device_t *dev, REFIID riid, void **out_dev) {
    if (!dev || !out_dev) return E_INVALIDARG;
    return dev_qi(&dev->iface, riid, out_dev);
}

static UINT STDMETHODCALLTYPE dev_get_node_count(ID3D12Device8 *This) {
    (void)This;
    return 1u;
}

static HRESULT STDMETHODCALLTYPE dev_create_queue(ID3D12Device8 *This,
                                                  const D3D12_COMMAND_QUEUE_DESC *desc,
                                                  REFIID riid, void **out_q) {
    if (out_q) *out_q = NULL;
    if (!desc || !out_q) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateQueue(d->handle, (uint32_t)desc->Type, desc->Priority,
                                              (uint32_t)desc->Flags, desc->NodeMask, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)bs_wine_patron_calloc(1u, sizeof(*q));
    if (!q) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    q->iface.lpVtbl = &kQueueVtbl;
    q->refcount     = 1;
    q->magic        = D3D12_PE_MAGIC_QUEUE;
    q->handle       = h;
    q->dev          = d;
    bs_wine_patron_copy(&q->desc, desc, sizeof(q->desc));
    d3d12_pe_queue_init_swapchain_factories(q);
    d3d12_pe_device_addref(d);
    hr = q_qi(&q->iface, riid, out_q);
    (void)q_release(&q->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_alloc(ID3D12Device8 *This, D3D12_COMMAND_LIST_TYPE type,
                                                  REFIID riid, void **out_al) {
    if (out_al) *out_al = NULL;
    if (!out_al) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateAllocator(d->handle, (uint32_t)type, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    d3d12_pe_alloc_t *a = (d3d12_pe_alloc_t *)bs_wine_patron_calloc(1u, sizeof(*a));
    if (!a) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    a->iface.lpVtbl = &kAllocVtbl;
    a->refcount     = 1;
    a->magic        = D3D12_PE_MAGIC_ALLOC;
    a->handle       = h;
    a->dev          = d;
    a->type         = type;
    d3d12_pe_device_addref(d);
    hr = al_qi(&a->iface, riid, out_al);
    (void)al_release(&a->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_gfx_pso(ID3D12Device8 *This,
                                                    const D3D12_GRAPHICS_PIPELINE_STATE_DESC *desc,
                                                    REFIID riid, void **out_pso) {
    if (out_pso) *out_pso = NULL;
    if (!desc || !out_pso) return E_INVALIDARG;
    if (desc->InputLayout.NumElements > P_VKD3D_RPC_MAX_INPUT_ELEMS ||
        desc->NumRenderTargets > P_VKD3D_RPC_MAX_RTVS) {
        return E_INVALIDARG;
    }
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;

    p_vkd3d_rpc_gfx_pso_state_t st;
    bs_wine_patron_zero(&st, sizeof(st));
    bs_wine_patron_copy(st.blend_raw, &desc->BlendState, sizeof(st.blend_raw));
    st.sample_mask = desc->SampleMask;
    bs_wine_patron_copy(st.rast_raw, &desc->RasterizerState, sizeof(st.rast_raw));
    bs_wine_patron_copy(st.ds_raw, &desc->DepthStencilState, sizeof(st.ds_raw));
    st.ib_strip_cut_value = (uint32_t)desc->IBStripCutValue;
    st.prim_topology_type = (uint32_t)desc->PrimitiveTopologyType;
    st.num_render_targets = desc->NumRenderTargets;
    for (uint32_t i = 0u; i < P_VKD3D_RPC_MAX_RTVS; i++) st.rtv_formats[i] = (uint32_t)desc->RTVFormats[i];
    st.dsv_format     = (uint32_t)desc->DSVFormat;
    st.sample_count   = desc->SampleDesc.Count;
    st.sample_quality = desc->SampleDesc.Quality;
    st.node_mask      = desc->NodeMask;
    st.flags          = (uint32_t)desc->Flags;

    p_vkd3d_rpc_input_elem_t elems[P_VKD3D_RPC_MAX_INPUT_ELEMS];
    bs_wine_patron_zero(elems, sizeof(elems));
    for (uint32_t i = 0u; i < desc->InputLayout.NumElements; i++) {
        const D3D12_INPUT_ELEMENT_DESC *ie = &desc->InputLayout.pInputElementDescs[i];
        d3d12_pe_copy_str(elems[i].semantic_name, sizeof(elems[i].semantic_name), ie->SemanticName);
        elems[i].semantic_index          = ie->SemanticIndex;
        elems[i].format                  = (uint32_t)ie->Format;
        elems[i].input_slot              = ie->InputSlot;
        elems[i].aligned_byte_offset     = ie->AlignedByteOffset;
        elems[i].input_slot_class        = (uint32_t)ie->InputSlotClass;
        elems[i].instance_data_step_rate = ie->InstanceDataStepRate;
    }

    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateGfxPso(
        d->handle, d3d12_pe_rs_handle(desc->pRootSignature),
        &st, desc->InputLayout.NumElements ? elems : NULL, desc->InputLayout.NumElements,
        desc->VS.pShaderBytecode, (uint32_t)desc->VS.BytecodeLength,
        desc->PS.pShaderBytecode, (uint32_t)desc->PS.BytecodeLength,
        desc->DS.pShaderBytecode, (uint32_t)desc->DS.BytecodeLength,
        desc->HS.pShaderBytecode, (uint32_t)desc->HS.BytecodeLength,
        desc->GS.pShaderBytecode, (uint32_t)desc->GS.BytecodeLength, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_pso_t *p = (d3d12_pe_pso_t *)bs_wine_patron_calloc(1u, sizeof(*p));
    if (!p) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    p->iface.lpVtbl = &kPsoVtbl;
    p->refcount     = 1;
    p->magic        = D3D12_PE_MAGIC_PSO;
    p->handle       = h;
    p->dev          = d;
    d3d12_pe_device_addref(d);
    hr = pso_qi(&p->iface, riid, out_pso);
    (void)pso_release(&p->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_comp_pso(ID3D12Device8 *This,
                                                     const D3D12_COMPUTE_PIPELINE_STATE_DESC *desc,
                                                     REFIID riid, void **out_pso) {
    if (out_pso) *out_pso = NULL;
    if (!desc || !out_pso) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateCompPso(
        d->handle, d3d12_pe_rs_handle(desc->pRootSignature),
        desc->CS.pShaderBytecode, (uint32_t)desc->CS.BytecodeLength,
        desc->NodeMask, (uint32_t)desc->Flags, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_pso_t *p = (d3d12_pe_pso_t *)bs_wine_patron_calloc(1u, sizeof(*p));
    if (!p) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    p->iface.lpVtbl = &kPsoVtbl;
    p->refcount     = 1;
    p->magic        = D3D12_PE_MAGIC_PSO;
    p->handle       = h;
    p->dev          = d;
    d3d12_pe_device_addref(d);
    hr = pso_qi(&p->iface, riid, out_pso);
    (void)pso_release(&p->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_cmdlist(ID3D12Device8 *This, UINT node_mask,
                                                    D3D12_COMMAND_LIST_TYPE type,
                                                    ID3D12CommandAllocator *alloc,
                                                    ID3D12PipelineState *init_pso,
                                                    REFIID riid, void **out_cl) {
    if (out_cl) *out_cl = NULL;
    if (!alloc || !out_cl) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateCmdList(
        d->handle, node_mask, (uint32_t)type, d3d12_pe_alloc_handle(alloc),
        d3d12_pe_pso_handle(init_pso), &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    return d3d12_pe_create_cmdlist_obj(d, h, type, riid, out_cl);
}

static HRESULT STDMETHODCALLTYPE dev_check_feature(ID3D12Device8 *This, D3D12_FEATURE feat,
                                                   void *data, UINT data_size) {
    if (!data || data_size == 0u) return E_INVALIDARG;
    HRESULT hr = (HRESULT)Vkd3dRpcCheckFeature(((d3d12_pe_device_t *)This)->handle,
                                               (uint32_t)feat, data, data, data_size);
    if (FAILED(hr)) return hr;
    /* Report honest PE-bridge capabilities for features whose RPC ops are not yet bridged. */
    if (feat == D3D12_FEATURE_D3D12_OPTIONS3 && data_size >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS3)) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS3 *o3 = (D3D12_FEATURE_DATA_D3D12_OPTIONS3 *)data;
        o3->WriteBufferImmediateSupportFlags = D3D12_COMMAND_LIST_SUPPORT_FLAG_NONE;
        o3->ViewInstancingTier               = D3D12_VIEW_INSTANCING_TIER_NOT_SUPPORTED;
    } else if (feat == D3D12_FEATURE_D3D12_OPTIONS5 && data_size >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS5)) {
        ((D3D12_FEATURE_DATA_D3D12_OPTIONS5 *)data)->RaytracingTier =
            D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    } else if (feat == D3D12_FEATURE_D3D12_OPTIONS6 && data_size >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS6)) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS6 *o6 = (D3D12_FEATURE_DATA_D3D12_OPTIONS6 *)data;
        o6->VariableShadingRateTier = D3D12_VARIABLE_SHADING_RATE_TIER_NOT_SUPPORTED;
        o6->AdditionalShadingRatesSupported = FALSE;
        o6->PerPrimitiveShadingRateSupportedWithViewportIndexing = FALSE;
        o6->ShadingRateImageTileSize = 0u;
    } else if (feat == D3D12_FEATURE_D3D12_OPTIONS7 && data_size >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS7)) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS7 *o7 = (D3D12_FEATURE_DATA_D3D12_OPTIONS7 *)data;
        o7->MeshShaderTier      = D3D12_MESH_SHADER_TIER_NOT_SUPPORTED;
        o7->SamplerFeedbackTier = D3D12_SAMPLER_FEEDBACK_TIER_NOT_SUPPORTED;
    } else if (feat == D3D12_FEATURE_EXISTING_HEAPS && data_size >= sizeof(D3D12_FEATURE_DATA_EXISTING_HEAPS)) {
        ((D3D12_FEATURE_DATA_EXISTING_HEAPS *)data)->Supported = FALSE;
    } else if (feat == D3D12_FEATURE_SHADER_CACHE && data_size >= sizeof(D3D12_FEATURE_DATA_SHADER_CACHE)) {
        ((D3D12_FEATURE_DATA_SHADER_CACHE *)data)->SupportFlags &=
            ~(D3D12_SHADER_CACHE_SUPPORT_LIBRARY |
              D3D12_SHADER_CACHE_SUPPORT_AUTOMATIC_INPROC_CACHE |
              D3D12_SHADER_CACHE_SUPPORT_AUTOMATIC_DISK_CACHE);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_desc_heap(ID3D12Device8 *This,
                                                      const D3D12_DESCRIPTOR_HEAP_DESC *desc,
                                                      REFIID riid, void **out_dh) {
    if (out_dh) *out_dh = NULL;
    if (!desc || !out_dh) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull, cpu_s = 0ull, gpu_s = 0ull;
    uint32_t inc = 0u;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateDescHeap(
        d->handle, (uint32_t)desc->Type, desc->NumDescriptors, (uint32_t)desc->Flags,
        desc->NodeMask, &h, &cpu_s, &gpu_s, &inc);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_desc_heap_t *dh = (d3d12_pe_desc_heap_t *)bs_wine_patron_calloc(1u, sizeof(*dh));
    if (!dh) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    dh->iface.lpVtbl = &kDescHeapVtbl;
    dh->refcount     = 1;
    dh->magic        = D3D12_PE_MAGIC_DESC_HEAP;
    dh->handle       = h;
    dh->dev          = d;
    bs_wine_patron_copy(&dh->desc, desc, sizeof(dh->desc));
    dh->cpu_start    = cpu_s;
    dh->gpu_start    = gpu_s;
    dh->inc_size     = inc;
    d3d12_pe_device_addref(d);
    hr = dh_qi(&dh->iface, riid, out_dh);
    (void)dh_release(&dh->iface);
    return hr;
}

static UINT STDMETHODCALLTYPE dev_get_desc_inc(ID3D12Device8 *This, D3D12_DESCRIPTOR_HEAP_TYPE type) {
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    return ((uint32_t)type < 4u) ? d->desc_inc[(uint32_t)type] : 0u;
}

static HRESULT STDMETHODCALLTYPE dev_create_rs(ID3D12Device8 *This, UINT node_mask,
                                               const void *blob, SIZE_T blob_len,
                                               REFIID riid, void **out_rs) {
    if (out_rs) *out_rs = NULL;
    if (!blob || blob_len == 0u || !out_rs) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateRootSig(d->handle, node_mask, blob, (uint32_t)blob_len, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_rs_t *r = (d3d12_pe_rs_t *)bs_wine_patron_calloc(1u, sizeof(*r));
    if (!r) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    r->iface.lpVtbl = &kRsVtbl;
    r->refcount     = 1;
    r->magic        = D3D12_PE_MAGIC_ROOT_SIG;
    r->handle       = h;
    r->dev          = d;
    d3d12_pe_device_addref(d);
    hr = rs_qi(&r->iface, riid, out_rs);
    (void)rs_release(&r->iface);
    return hr;
}

static void STDMETHODCALLTYPE dev_create_cbv(ID3D12Device8 *This,
                                             const D3D12_CONSTANT_BUFFER_VIEW_DESC *desc,
                                             D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, 0ull, 0ull, (uint64_t)h.ptr,
                             P_VKD3D_VIEW_CBV, desc, desc ? (uint32_t)sizeof(*desc) : 0u);
}
static void STDMETHODCALLTYPE dev_create_srv(ID3D12Device8 *This, ID3D12Resource *res,
                                             const D3D12_SHADER_RESOURCE_VIEW_DESC *desc,
                                             D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, d3d12_pe_res_handle(res), 0ull,
                             (uint64_t)h.ptr, P_VKD3D_VIEW_SRV, desc,
                             desc ? (uint32_t)sizeof(*desc) : 0u);
}
static void STDMETHODCALLTYPE dev_create_uav(ID3D12Device8 *This, ID3D12Resource *res,
                                             ID3D12Resource *ctr,
                                             const D3D12_UNORDERED_ACCESS_VIEW_DESC *desc,
                                             D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, d3d12_pe_res_handle(res),
                             d3d12_pe_res_handle(ctr), (uint64_t)h.ptr, P_VKD3D_VIEW_UAV, desc,
                             desc ? (uint32_t)sizeof(*desc) : 0u);
}
static void STDMETHODCALLTYPE dev_create_rtv(ID3D12Device8 *This, ID3D12Resource *res,
                                             const D3D12_RENDER_TARGET_VIEW_DESC *desc,
                                             D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, d3d12_pe_res_handle(res), 0ull,
                             (uint64_t)h.ptr, P_VKD3D_VIEW_RTV, desc,
                             desc ? (uint32_t)sizeof(*desc) : 0u);
}
static void STDMETHODCALLTYPE dev_create_dsv(ID3D12Device8 *This, ID3D12Resource *res,
                                             const D3D12_DEPTH_STENCIL_VIEW_DESC *desc,
                                             D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, d3d12_pe_res_handle(res), 0ull,
                             (uint64_t)h.ptr, P_VKD3D_VIEW_DSV, desc,
                             desc ? (uint32_t)sizeof(*desc) : 0u);
}
static void STDMETHODCALLTYPE dev_create_sampler(ID3D12Device8 *This, const D3D12_SAMPLER_DESC *desc,
                                                 D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)Vkd3dRpcCreateView(((d3d12_pe_device_t *)This)->handle, 0ull, 0ull, (uint64_t)h.ptr,
                             P_VKD3D_VIEW_SAMPLER, desc, desc ? (uint32_t)sizeof(*desc) : 0u);
}

static void STDMETHODCALLTYPE dev_copy_descs(ID3D12Device8 *This, UINT nd,
                                             const D3D12_CPU_DESCRIPTOR_HANDLE *dh, const UINT *dsz,
                                             UINT ns, const D3D12_CPU_DESCRIPTOR_HANDLE *sh,
                                             const UINT *ssz, D3D12_DESCRIPTOR_HEAP_TYPE type) {
    (void)Vkd3dRpcCopyDescriptors(((d3d12_pe_device_t *)This)->handle, (uint32_t)type,
                                  nd, dh, dsz, ns, sh, ssz);
}
static void STDMETHODCALLTYPE dev_copy_descs_simple(ID3D12Device8 *This, UINT count,
                                                    D3D12_CPU_DESCRIPTOR_HANDLE dst,
                                                    D3D12_CPU_DESCRIPTOR_HANDLE src,
                                                    D3D12_DESCRIPTOR_HEAP_TYPE type) {
    uint64_t dh = (uint64_t)dst.ptr;
    uint64_t sh = (uint64_t)src.ptr;
    uint32_t n  = count;
    (void)Vkd3dRpcCopyDescriptors(((d3d12_pe_device_t *)This)->handle, (uint32_t)type,
                                  1u, &dh, &n, 1u, &sh, &n);
}

static D3D12_RESOURCE_ALLOCATION_INFO *STDMETHODCALLTYPE dev_get_alloc_info(
    ID3D12Device8 *This, D3D12_RESOURCE_ALLOCATION_INFO *ret, UINT vis_mask,
    UINT num_descs, const D3D12_RESOURCE_DESC *descs) {
    if (!ret) return ret;
    uint64_t sz = 0ull, al = 0ull;
    (void)Vkd3dRpcGetResAllocInfo(((d3d12_pe_device_t *)This)->handle, vis_mask, descs, num_descs,
                                  &sz, &al);
    ret->SizeInBytes = sz;
    ret->Alignment   = al;
    return ret;
}

static D3D12_HEAP_PROPERTIES *STDMETHODCALLTYPE dev_get_custom_heap(
    ID3D12Device8 *This, D3D12_HEAP_PROPERTIES *ret, UINT node_mask, D3D12_HEAP_TYPE type) {
    (void)This;
    if (!ret) return ret;
    bs_wine_patron_zero(ret, sizeof(*ret));
    ret->Type                 = D3D12_HEAP_TYPE_CUSTOM;
    ret->CPUPageProperty      = (type == D3D12_HEAP_TYPE_UPLOAD)
                                    ? D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE
                                    : D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
    ret->MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
    ret->CreationNodeMask     = node_mask ? node_mask : 1u;
    ret->VisibleNodeMask      = node_mask ? node_mask : 1u;
    return ret;
}

HRESULT d3d12_pe_wrap_res_obj(d3d12_pe_device_t *d, uint64_t h, uint64_t va,
                              const D3D12_RESOURCE_DESC *rd, const D3D12_HEAP_PROPERTIES *hp,
                              D3D12_HEAP_FLAGS hflags, REFIID riid, void **out_res) {
    d3d12_pe_res_t *r = (d3d12_pe_res_t *)bs_wine_patron_calloc(1u, sizeof(*r));
    if (!r) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    r->iface.lpVtbl = &kResVtbl;
    r->refcount     = 1;
    r->magic        = D3D12_PE_MAGIC_RES;
    r->handle       = h;
    r->dev          = d;
    r->gpu_va       = va;
    if (rd) bs_wine_patron_copy(&r->desc, rd, sizeof(r->desc));
    if (hp) bs_wine_patron_copy(&r->heap_props, hp, sizeof(r->heap_props));
    r->heap_flags   = hflags;
    d3d12_pe_device_addref(d);
    HRESULT hr = res_qi(&r->iface, riid, out_res);
    (void)res_release(&r->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_committed_res(
    ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hflags,
    const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv,
    REFIID riid, void **out_res) {
    if (out_res) *out_res = NULL;
    if (!hp || !rd || !out_res) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull, va = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateCommittedRes(
        d->handle, hp, (uint32_t)hflags, rd, (uint32_t)state, cv, &h, &va);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    return d3d12_pe_wrap_res_obj(d, h, va, rd, hp, hflags, riid, out_res);
}

static HRESULT STDMETHODCALLTYPE dev_create_heap(ID3D12Device8 *This, const D3D12_HEAP_DESC *desc,
                                                 REFIID riid, void **out_hp) {
    if (out_hp) *out_hp = NULL;
    if (!desc || !out_hp) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateHeap(
        d->handle, desc->SizeInBytes, desc->Alignment, &desc->Properties, (uint32_t)desc->Flags, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_heap_t *hp = (d3d12_pe_heap_t *)bs_wine_patron_calloc(1u, sizeof(*hp));
    if (!hp) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    hp->iface.lpVtbl = &kHeapVtbl;
    hp->refcount     = 1;
    hp->magic        = D3D12_PE_MAGIC_HEAP;
    hp->handle       = h;
    hp->dev          = d;
    bs_wine_patron_copy(&hp->desc, desc, sizeof(hp->desc));
    d3d12_pe_device_addref(d);
    hr = hp_qi(&hp->iface, riid, out_hp);
    (void)hp_release(&hp->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_create_placed_res(
    ID3D12Device8 *This, ID3D12Heap *heap, UINT64 heap_off, const D3D12_RESOURCE_DESC *rd,
    D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv, REFIID riid, void **out_res) {
    if (out_res) *out_res = NULL;
    uint64_t hh = d3d12_pe_heap_handle(heap);
    if (!hh || !rd || !out_res) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull, va = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreatePlacedRes(
        d->handle, hh, heap_off, rd, (uint32_t)state, cv, &h, &va);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    d3d12_pe_heap_t *hp = (d3d12_pe_heap_t *)heap;
    return d3d12_pe_wrap_res_obj(d, h, va, rd, &hp->desc.Properties, hp->desc.Flags, riid, out_res);
}

static HRESULT STDMETHODCALLTYPE dev_create_reserved_res(
    ID3D12Device8 *This, const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES s,
    const D3D12_CLEAR_VALUE *cv, REFIID riid, void **out_res) {
    (void)This; (void)rd; (void)s; (void)cv; (void)riid;
    if (out_res) *out_res = NULL;
    d3d12_pe_log_stub("ID3D12Device::CreateReservedResource");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dev_create_shared_h(ID3D12Device8 *This, ID3D12DeviceChild *o,
    const SECURITY_ATTRIBUTES *a, DWORD acc, const WCHAR *n, HANDLE *h) {
    (void)This; (void)o; (void)a; (void)acc; (void)n;
    if (h) *h = NULL;
    d3d12_pe_log_stub("ID3D12Device::CreateSharedHandle");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dev_open_shared_h(ID3D12Device8 *This, HANDLE h, REFIID riid, void **o) {
    (void)This; (void)h; (void)riid;
    if (o) *o = NULL;
    d3d12_pe_log_stub("ID3D12Device::OpenSharedHandle");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dev_open_shared_name(ID3D12Device8 *This, const WCHAR *n, DWORD a, HANDLE *h) {
    (void)This; (void)n; (void)a;
    if (h) *h = NULL;
    d3d12_pe_log_stub("ID3D12Device::OpenSharedHandleByName");
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dev_make_resident(ID3D12Device8 *This, UINT n, ID3D12Pageable *const *o) {
    (void)This; (void)n; (void)o;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dev_evict(ID3D12Device8 *This, UINT n, ID3D12Pageable *const *o) {
    (void)This; (void)n; (void)o;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dev_create_fence(ID3D12Device8 *This, UINT64 init_val,
                                                  D3D12_FENCE_FLAGS flags,
                                                  REFIID riid, void **out_f) {
    if (out_f) *out_f = NULL;
    if (!out_f) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateFence(d->handle, init_val, (uint32_t)flags, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_fence_t *f = (d3d12_pe_fence_t *)bs_wine_patron_calloc(1u, sizeof(*f));
    if (!f) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    f->iface.lpVtbl = &kFenceVtbl;
    f->refcount     = 1;
    f->magic        = D3D12_PE_MAGIC_FENCE;
    f->handle       = h;
    f->dev          = d;
    f->flags        = flags;
    d3d12_pe_device_addref(d);
    hr = fn_qi(&f->iface, riid, out_f);
    (void)fn_release(&f->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dev_removed_reason(ID3D12Device8 *This) {
    (void)This;
    return S_OK;
}

static void STDMETHODCALLTYPE dev_get_footprints(ID3D12Device8 *This, const D3D12_RESOURCE_DESC *rd,
                                                 UINT first_sub, UINT num_sub, UINT64 base_off,
                                                 D3D12_PLACED_SUBRESOURCE_FOOTPRINT *layouts,
                                                 UINT *num_rows, UINT64 *row_sizes,
                                                 UINT64 *total_bytes) {
    uint64_t tot = 0ull;
    (void)Vkd3dRpcGetCopyableFootprints(((d3d12_pe_device_t *)This)->handle, rd, first_sub,
                                        num_sub, base_off, layouts, num_rows, row_sizes, &tot);
    if (total_bytes) *total_bytes = tot;
}

static HRESULT STDMETHODCALLTYPE dev_create_qheap(ID3D12Device8 *This, const D3D12_QUERY_HEAP_DESC *desc,
                                                  REFIID riid, void **out_q) {
    if (out_q) *out_q = NULL;
    if (!desc || !out_q) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateQueryHeap(
        d->handle, (uint32_t)desc->Type, desc->Count, desc->NodeMask, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_qheap_t *q = (d3d12_pe_qheap_t *)bs_wine_patron_calloc(1u, sizeof(*q));
    if (!q) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    q->iface.lpVtbl = &kQheapVtbl;
    q->refcount     = 1;
    q->magic        = D3D12_PE_MAGIC_QHEAP;
    q->handle       = h;
    q->dev          = d;
    bs_wine_patron_copy(&q->desc, desc, sizeof(q->desc));
    d3d12_pe_device_addref(d);
    hr = qh_qi(&q->iface, riid, out_q);
    (void)qh_release(&q->iface);
    return hr;
}
static HRESULT STDMETHODCALLTYPE dev_stable_power(ID3D12Device8 *This, WINBOOL en) {
    (void)This; (void)en;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dev_create_cmd_sig(ID3D12Device8 *This,
                                                    const D3D12_COMMAND_SIGNATURE_DESC *desc,
                                                    ID3D12RootSignature *rs,
                                                    REFIID riid, void **out_csig) {
    if (out_csig) *out_csig = NULL;
    if (!desc || !out_csig) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateCmdSig(
        d->handle, d3d12_pe_rs_handle(rs), desc->ByteStride, desc->pArgumentDescs,
        desc->NumArgumentDescs, desc->NodeMask, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;

    d3d12_pe_csig_t *c = (d3d12_pe_csig_t *)bs_wine_patron_calloc(1u, sizeof(*c));
    if (!c) { (void)Vkd3dRpcReleaseObj(h); return E_OUTOFMEMORY; }
    c->iface.lpVtbl = &kCsigVtbl;
    c->refcount     = 1;
    c->magic        = D3D12_PE_MAGIC_CMD_SIG;
    c->handle       = h;
    c->dev          = d;
    d3d12_pe_device_addref(d);
    hr = csig_qi(&c->iface, riid, out_csig);
    (void)csig_release(&c->iface);
    return hr;
}

static void STDMETHODCALLTYPE dev_get_tiling(ID3D12Device8 *This, ID3D12Resource *r, UINT *nt,
    D3D12_PACKED_MIP_INFO *pm, D3D12_TILE_SHAPE *ts, UINT *ns, UINT fs, D3D12_SUBRESOURCE_TILING *st) {
    (void)This; (void)r; (void)pm; (void)ts; (void)fs; (void)st;
    if (nt) *nt = 0u;
    if (ns) *ns = 0u;
}

static LUID *STDMETHODCALLTYPE dev_get_luid(ID3D12Device8 *This, LUID *ret) {
    if (ret) bs_wine_patron_copy(ret, &((d3d12_pe_device_t *)This)->luid, sizeof(*ret));
    return ret;
}

static const ID3D12Device8Vtbl kDeviceVtbl = {
    .QueryInterface                                = dev_qi,
    .AddRef                                        = dev_addref,
    .Release                                       = dev_release,
    .GetPrivateData                                = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Device8 *, REFGUID, UINT *, void *))obj_get_priv,
    .SetPrivateData                                = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Device8 *, REFGUID, UINT, const void *))obj_set_priv,
    .SetPrivateDataInterface                       = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Device8 *, REFGUID, const IUnknown *))obj_set_priv_if,
    .SetName                                       = (HRESULT (STDMETHODCALLTYPE *)(ID3D12Device8 *, const WCHAR *))obj_set_name,
    .GetNodeCount                                  = dev_get_node_count,
    .CreateCommandQueue                            = dev_create_queue,
    .CreateCommandAllocator                        = dev_create_alloc,
    .CreateGraphicsPipelineState                   = dev_create_gfx_pso,
    .CreateComputePipelineState                    = dev_create_comp_pso,
    .CreateCommandList                             = dev_create_cmdlist,
    .CheckFeatureSupport                           = dev_check_feature,
    .CreateDescriptorHeap                          = dev_create_desc_heap,
    .GetDescriptorHandleIncrementSize              = dev_get_desc_inc,
    .CreateRootSignature                           = dev_create_rs,
    .CreateConstantBufferView                     = dev_create_cbv,
    .CreateShaderResourceView                     = dev_create_srv,
    .CreateUnorderedAccessView                     = dev_create_uav,
    .CreateRenderTargetView                        = dev_create_rtv,
    .CreateDepthStencilView                        = dev_create_dsv,
    .CreateSampler                                 = dev_create_sampler,
    .CopyDescriptors                               = dev_copy_descs,
    .CopyDescriptorsSimple                         = dev_copy_descs_simple,
    .GetResourceAllocationInfo                     = dev_get_alloc_info,
    .GetCustomHeapProperties                       = dev_get_custom_heap,
    .CreateCommittedResource                       = dev_create_committed_res,
    .CreateHeap                                    = dev_create_heap,
    .CreatePlacedResource                          = dev_create_placed_res,
    .CreateReservedResource                        = dev_create_reserved_res,
    .CreateSharedHandle                            = dev_create_shared_h,
    .OpenSharedHandle                              = dev_open_shared_h,
    .OpenSharedHandleByName                        = dev_open_shared_name,
    .MakeResident                                  = dev_make_resident,
    .Evict                                         = dev_evict,
    .CreateFence                                   = dev_create_fence,
    .GetDeviceRemovedReason                        = dev_removed_reason,
    .GetCopyableFootprints                         = dev_get_footprints,
    .CreateQueryHeap                               = dev_create_qheap,
    .SetStablePowerState                           = dev_stable_power,
    .CreateCommandSignature                        = dev_create_cmd_sig,
    .GetResourceTiling                             = dev_get_tiling,
    .GetAdapterLuid                                = dev_get_luid,
    /* ID3D12Device1..8 */
    .CreatePipelineLibrary                         = d3d12_pe_dev_create_pipe_lib,
    .SetEventOnMultipleFenceCompletion             = d3d12_pe_dev_set_ev_multi,
    .SetResidencyPriority                          = d3d12_pe_dev_set_res_prio,
    .CreatePipelineState                           = d3d12_pe_dev_create_pipe_state,
    .OpenExistingHeapFromAddress                   = d3d12_pe_dev_open_heap_addr,
    .OpenExistingHeapFromFileMapping               = d3d12_pe_dev_open_heap_map,
    .EnqueueMakeResident                           = d3d12_pe_dev_enqueue_resident,
    .CreateCommandList1                            = d3d12_pe_dev_create_cl1,
    .CreateProtectedResourceSession                = d3d12_pe_dev_create_prot_sess,
    .CreateCommittedResource1                      = d3d12_pe_dev_create_committed1,
    .CreateHeap1                                   = d3d12_pe_dev_create_heap1,
    .CreateReservedResource1                       = d3d12_pe_dev_create_reserved1,
    .GetResourceAllocationInfo1                    = d3d12_pe_dev_get_alloc_info1,
    .CreateLifetimeTracker                         = d3d12_pe_dev_create_lifetime,
    .RemoveDevice                                  = d3d12_pe_dev_remove_device,
    .EnumerateMetaCommands                         = d3d12_pe_dev_enum_meta,
    .EnumerateMetaCommandParameters                = d3d12_pe_dev_enum_meta_params,
    .CreateMetaCommand                             = d3d12_pe_dev_create_meta,
    .CreateStateObject                             = d3d12_pe_dev_create_state_obj,
    .GetRaytracingAccelerationStructurePrebuildInfo = d3d12_pe_dev_get_rt_prebuild,
    .CheckDriverMatchingIdentifier                 = d3d12_pe_dev_check_driver_id,
    .SetBackgroundProcessingMode                   = d3d12_pe_dev_set_bg_mode,
    .AddToStateObject                              = d3d12_pe_dev_add_to_state_obj,
    .CreateProtectedResourceSession1               = d3d12_pe_dev_create_prot_sess1,
    .GetResourceAllocationInfo2                    = d3d12_pe_dev_get_alloc_info2,
    .CreateCommittedResource2                      = d3d12_pe_dev_create_committed2,
    .CreatePlacedResource1                         = d3d12_pe_dev_create_placed1,
    .CreateSamplerFeedbackUnorderedAccessView      = d3d12_pe_dev_create_sf_uav,
    .GetCopyableFootprints1                        = d3d12_pe_dev_get_footprints1,
};

HRESULT d3d12_pe_create_device_obj(uint64_t handle, const uint32_t desc_inc[4],
                                   IUnknown *adapter, REFIID riid, void **out_dev) {
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)bs_wine_patron_calloc(1u, sizeof(*d));
    if (!d) {
        if (handle) (void)Vkd3dRpcReleaseObj(handle);
        return E_OUTOFMEMORY;
    }
    d->iface.lpVtbl = &kDeviceVtbl;
    d->refcount     = 1;
    d->magic        = D3D12_PE_MAGIC_DEVICE;
    d->handle       = handle;
    bs_wine_patron_copy(d->desc_inc, desc_inc, sizeof(d->desc_inc));
    d->luid.LowPart  = 0x42534431u; /* 'BSD1' */
    d->luid.HighPart = 0;
    if (adapter) {
        IDXGIAdapter *dxgi_ad = NULL;
        if (SUCCEEDED(adapter->lpVtbl->QueryInterface(adapter, &IID_IDXGIAdapter, (void **)&dxgi_ad)) &&
            dxgi_ad) {
            d->parent_adapter = (IUnknown *)dxgi_ad;
        } else {
            adapter->lpVtbl->AddRef(adapter);
            d->parent_adapter = adapter;
        }
        dev_sync_luid_from_adapter(d, d->parent_adapter);
    }

    HRESULT hr = dev_qi(&d->iface, riid, out_dev);
    (void)dev_release(&d->iface);
    return hr;
}

/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_swapchain.c
 * Dual DXGI swapchain factory implementation on ID3D12CommandQueue:
 *   1. IWineDXGISwapChainFactory (Wine built-in dxgi.dll -> IDXGISwapChain3)
 *   2. IDXGIVkSwapChainFactory   (DXVK dxgi.dll -> IDXGIVkSwapChain2)
 *
 * Promotes Blacksmith's running bs_forge_ingress runtime from headless to
 * BS_INGRESS_WINDOW_FULL via BS_INGRESS_PE_SYM_START (unless BLACKSMITH_HEADLESS=1)
 * before creating the swapchain through bs-patron-winegen's Vkd3dRpcSwapChain*.
 * ZERO CRT memory/heap relocations, ZERO static user32.dll imports.
 */
#include "d3d12_pe_internal.h"

/* Exact IIDs verified from Wine winedxgi.idl and vkd3d_swapchain_factory.idl. */
static const GUID kIID_IWineDXGISwapChainFactory = {
    0x53cb4ff0u, 0xc25au, 0x4164u, { 0xa8, 0x91, 0x0e, 0x83, 0xdb, 0x0a, 0x7a, 0xac }
};
static const GUID kIID_IDXGIVkSwapChainFactory = {
    0xe7d6c3cau, 0x23a0u, 0x4e08u, { 0x9f, 0x2f, 0xea, 0x52, 0x31, 0xdf, 0x66, 0x33 }
};
static const GUID kIID_IDXGIVkSwapChain = {
    0xe4a9059eu, 0xb569u, 0x46abu, { 0x8d, 0xe7, 0x50, 0x1b, 0xd2, 0xbc, 0x7f, 0x7a }
};
static const GUID kIID_IDXGIVkSwapChain1 = {
    0x785326d4u, 0xb77bu, 0x4826u, { 0xae, 0x70, 0x8d, 0x08, 0x30, 0x8e, 0xe6, 0xd1 }
};
static const GUID kIID_IDXGIVkSwapChain2 = {
    0xaed91093u, 0xe02eu, 0x458cu, { 0xbd, 0xef, 0xa9, 0x7d, 0xa1, 0xa7, 0xe6, 0xd2 }
};

#define PE_MAX_FRAME_LATENCY 16u

static void pe_latency_init(UINT sc_flags, HANDLE *out_sem, UINT *out_max_lat) {
    if ((sc_flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0u) {
        *out_max_lat = 1u;
        *out_sem     = CreateSemaphoreA(NULL, 1, (LONG)PE_MAX_FRAME_LATENCY, NULL);
    } else {
        *out_max_lat = 3u;
        *out_sem     = NULL;
    }
}

static HANDLE pe_latency_dup(HANDLE sem) {
    if (!sem) return NULL;
    HANDLE dup = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), sem, GetCurrentProcess(),
                         &dup, SYNCHRONIZE, FALSE, 0u)) {
        return NULL;
    }
    return dup;
}

static HRESULT pe_latency_set(HANDLE sem, UINT *io_max_lat, UINT new_lat) {
    if (new_lat == 0u || new_lat > PE_MAX_FRAME_LATENCY) return DXGI_ERROR_INVALID_CALL;
    if (!sem) return DXGI_ERROR_INVALID_CALL;
    if (new_lat > *io_max_lat) {
        (void)ReleaseSemaphore(sem, (LONG)(new_lat - *io_max_lat), NULL);
    }
    *io_max_lat = new_lat;
    return S_OK;
}

static void pe_latency_on_present(HANDLE sem, UINT flags) {
    if (sem && (flags & DXGI_PRESENT_TEST) == 0u) {
        (void)ReleaseSemaphore(sem, 1, NULL);
    }
}

/* =========================================================================
 * 1. Wine DXGI SwapChain (IDXGISwapChain3) + IWineDXGISwapChainFactory
 * ========================================================================= */

typedef struct d3d12_pe_swapchain {
    IDXGISwapChain3               iface;
    LONG                          refcount;
    uint32_t                      magic;
    uint64_t                      handle;
    d3d12_pe_queue_t             *queue;
    IDXGIFactory                 *factory;
    HWND                          hwnd;
    DXGI_SWAP_CHAIN_DESC1         desc1;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs_desc;
    DXGI_RGBA                     bg_color;
    DXGI_MODE_ROTATION            rotation;
    UINT                          max_latency;
    UINT                          present_count;
    HANDLE                        latency_event;
    d3d12_pe_disp_t              *disp;
} d3d12_pe_swapchain_t;

static HRESULT STDMETHODCALLTYPE sc_qi(IDXGISwapChain3 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_IDXGIObject) ||
        d3d12_pe_guid_eq(riid, &IID_IDXGIDeviceSubObject) ||
        d3d12_pe_guid_eq(riid, &IID_IDXGISwapChain) ||
        d3d12_pe_guid_eq(riid, &IID_IDXGISwapChain1) ||
        d3d12_pe_guid_eq(riid, &IID_IDXGISwapChain2) ||
        d3d12_pe_guid_eq(riid, &IID_IDXGISwapChain3)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("IDXGISwapChain3", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE sc_addref(IDXGISwapChain3 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_swapchain_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE sc_release(IDXGISwapChain3 *This) {
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&s->refcount);
    if (ref == 0u) {
        d3d12_pe_display_destroy(s->disp);
        s->disp = NULL;
        if (s->handle) (void)Vkd3dRpcReleaseObj(s->handle);
        if (s->latency_event) CloseHandle(s->latency_event);
        if (s->factory) s->factory->lpVtbl->Release(s->factory);
        if (s->queue) s->queue->iface.lpVtbl->Release(&s->queue->iface);
        s->magic = 0u;
        bs_wine_patron_free(s);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE sc_set_priv(IDXGISwapChain3 *This, REFGUID g, UINT sz, const void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_set_priv_if(IDXGISwapChain3 *This, REFGUID g, const IUnknown *o) {
    (void)This; (void)g; (void)o;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_priv(IDXGISwapChain3 *This, REFGUID g, UINT *sz, void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE sc_get_parent(IDXGISwapChain3 *This, REFIID riid, void **parent) {
    if (parent) *parent = NULL;
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    if (!s->factory || !parent) return E_NOINTERFACE;
    return s->factory->lpVtbl->QueryInterface(s->factory, riid, parent);
}
static HRESULT STDMETHODCALLTYPE sc_get_dev(IDXGISwapChain3 *This, REFIID riid, void **dev) {
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    return d3d12_pe_device_get_child_ref(s->queue ? s->queue->dev : NULL, riid, dev);
}
static HRESULT STDMETHODCALLTYPE sc_present(IDXGISwapChain3 *This, UINT sync_interval, UINT flags) {
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainPresent(s->handle, sync_interval, flags);
    if (SUCCEEDED(hr)) {
        s->present_count++;
        pe_latency_on_present(s->latency_event, flags);
        if ((flags & DXGI_PRESENT_TEST) == 0u) d3d12_pe_display_present(s->disp);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_get_buffer(IDXGISwapChain3 *This, UINT idx, REFIID riid,
                                               void **surface) {
    if (surface) *surface = NULL;
    if (!surface) return E_INVALIDARG;
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    uint64_t rh = 0ull, va = 0ull;
    D3D12_RESOURCE_DESC rd;
    bs_wine_patron_zero(&rd, sizeof(rd));
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainGetBuffer(s->handle, idx, &rh, &va, &rd);
    if (FAILED(hr) || !rh) return FAILED(hr) ? hr : E_FAIL;
    D3D12_HEAP_PROPERTIES hp;
    bs_wine_patron_zero(&hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    return d3d12_pe_wrap_res_obj(s->queue->dev, rh, va, &rd, &hp, D3D12_HEAP_FLAG_NONE, riid, surface);
}
static HRESULT STDMETHODCALLTYPE sc_set_fs(IDXGISwapChain3 *This, WINBOOL fs, IDXGIOutput *out) {
    (void)This; (void)fs; (void)out;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_fs(IDXGISwapChain3 *This, WINBOOL *fs, IDXGIOutput **out) {
    (void)This;
    if (fs)  *fs  = FALSE;
    if (out) *out = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_desc(IDXGISwapChain3 *This, DXGI_SWAP_CHAIN_DESC *desc) {
    if (!desc) return E_INVALIDARG;
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    bs_wine_patron_zero(desc, sizeof(*desc));
    desc->BufferDesc.Width       = s->desc1.Width;
    desc->BufferDesc.Height      = s->desc1.Height;
    desc->BufferDesc.Format      = s->desc1.Format;
    desc->BufferDesc.RefreshRate = s->fs_desc.RefreshRate;
    desc->SampleDesc             = s->desc1.SampleDesc;
    desc->BufferUsage            = s->desc1.BufferUsage;
    desc->BufferCount            = s->desc1.BufferCount;
    desc->OutputWindow           = s->hwnd;
    desc->Windowed               = s->fs_desc.Windowed ? TRUE : FALSE;
    desc->SwapEffect             = s->desc1.SwapEffect;
    desc->Flags                  = s->desc1.Flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_resize(IDXGISwapChain3 *This, UINT buf_count, UINT width,
                                           UINT height, DXGI_FORMAT fmt, UINT flags) {
    (void)flags;
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    uint32_t w = width, h = height;
    if (w == 0u || h == 0u) {
        d3d12_pe_display_resolve_dims(s->hwnd, &w, &h);
        if (w == 0u) w = s->desc1.Width;
        if (h == 0u) h = s->desc1.Height;
    }
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainResize(s->handle, w, h, buf_count, (uint32_t)fmt);
    if (SUCCEEDED(hr)) {
        s->desc1.Width  = w;
        s->desc1.Height = h;
        if (buf_count) s->desc1.BufferCount = buf_count;
        if (fmt != DXGI_FORMAT_UNKNOWN) s->desc1.Format = fmt;
        d3d12_pe_display_resize(s->disp, w, h);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_resize_target(IDXGISwapChain3 *This, const DXGI_MODE_DESC *m) {
    (void)This; (void)m;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_output(IDXGISwapChain3 *This, IDXGIOutput **out) {
    (void)This;
    if (out) *out = NULL;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE sc_get_stats(IDXGISwapChain3 *This, DXGI_FRAME_STATISTICS *st) {
    if (!st) return E_INVALIDARG;
    bs_wine_patron_zero(st, sizeof(*st));
    st->PresentCount = ((d3d12_pe_swapchain_t *)This)->present_count;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_last_present(IDXGISwapChain3 *This, UINT *cnt) {
    if (!cnt) return E_INVALIDARG;
    *cnt = ((d3d12_pe_swapchain_t *)This)->present_count;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_desc1(IDXGISwapChain3 *This, DXGI_SWAP_CHAIN_DESC1 *desc) {
    if (!desc) return E_INVALIDARG;
    bs_wine_patron_copy(desc, &((d3d12_pe_swapchain_t *)This)->desc1, sizeof(*desc));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_fs_desc(IDXGISwapChain3 *This,
                                                DXGI_SWAP_CHAIN_FULLSCREEN_DESC *desc) {
    if (!desc) return E_INVALIDARG;
    bs_wine_patron_copy(desc, &((d3d12_pe_swapchain_t *)This)->fs_desc, sizeof(*desc));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_hwnd(IDXGISwapChain3 *This, HWND *hwnd) {
    if (!hwnd) return E_INVALIDARG;
    *hwnd = ((d3d12_pe_swapchain_t *)This)->hwnd;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_core_win(IDXGISwapChain3 *This, REFIID r, void **u) {
    (void)This; (void)r;
    if (u) *u = NULL;
    return E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE sc_present1(IDXGISwapChain3 *This, UINT sync, UINT flags,
                                             const DXGI_PRESENT_PARAMETERS *params) {
    (void)params;
    return sc_present(This, sync, flags);
}
static WINBOOL STDMETHODCALLTYPE sc_is_mono(IDXGISwapChain3 *This) { (void)This; return FALSE; }
static HRESULT STDMETHODCALLTYPE sc_get_restrict(IDXGISwapChain3 *This, IDXGIOutput **o) {
    (void)This;
    if (o) *o = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE sc_set_bg(IDXGISwapChain3 *This, const DXGI_RGBA *c) {
    if (!c) return E_INVALIDARG;
    bs_wine_patron_copy(&((d3d12_pe_swapchain_t *)This)->bg_color, c, sizeof(*c));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_bg(IDXGISwapChain3 *This, DXGI_RGBA *c) {
    if (!c) return E_INVALIDARG;
    bs_wine_patron_copy(c, &((d3d12_pe_swapchain_t *)This)->bg_color, sizeof(*c));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_set_rot(IDXGISwapChain3 *This, DXGI_MODE_ROTATION r) {
    ((d3d12_pe_swapchain_t *)This)->rotation = r;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_rot(IDXGISwapChain3 *This, DXGI_MODE_ROTATION *r) {
    if (!r) return E_INVALIDARG;
    *r = ((d3d12_pe_swapchain_t *)This)->rotation;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_set_src_sz(IDXGISwapChain3 *This, UINT w, UINT h) {
    (void)This; (void)w; (void)h;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_src_sz(IDXGISwapChain3 *This, UINT *w, UINT *h) {
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    if (w) *w = s->desc1.Width;
    if (h) *h = s->desc1.Height;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_set_max_lat(IDXGISwapChain3 *This, UINT l) {
    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)This;
    return pe_latency_set(s->latency_event, &s->max_latency, l);
}
static HRESULT STDMETHODCALLTYPE sc_get_max_lat(IDXGISwapChain3 *This, UINT *l) {
    if (!l) return E_INVALIDARG;
    *l = ((d3d12_pe_swapchain_t *)This)->max_latency;
    return S_OK;
}
static HANDLE STDMETHODCALLTYPE sc_get_lat_obj(IDXGISwapChain3 *This) {
    return pe_latency_dup(((d3d12_pe_swapchain_t *)This)->latency_event);
}
static HRESULT STDMETHODCALLTYPE sc_set_mat(IDXGISwapChain3 *This, const DXGI_MATRIX_3X2_F *m) {
    (void)This; (void)m;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_get_mat(IDXGISwapChain3 *This, DXGI_MATRIX_3X2_F *m) {
    (void)This;
    if (!m) return E_INVALIDARG;
    bs_wine_patron_zero(m, sizeof(*m));
    m->_11 = 1.0f; m->_22 = 1.0f;
    return S_OK;
}
static UINT STDMETHODCALLTYPE sc_get_cur_idx(IDXGISwapChain3 *This) {
    uint32_t idx = 0u;
    (void)Vkd3dRpcSwapChainGetIndex(((d3d12_pe_swapchain_t *)This)->handle, &idx);
    return idx;
}
static HRESULT STDMETHODCALLTYPE sc_check_cs(IDXGISwapChain3 *This, DXGI_COLOR_SPACE_TYPE cs,
                                             UINT *sup) {
    (void)This;
    if (!sup) return E_INVALIDARG;
    *sup = (cs == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
               ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT
               : 0u;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_set_cs(IDXGISwapChain3 *This, DXGI_COLOR_SPACE_TYPE cs) {
    (void)This; (void)cs;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_resize1(IDXGISwapChain3 *This, UINT cnt, UINT w, UINT h,
                                            DXGI_FORMAT fmt, UINT flags, const UINT *masks,
                                            IUnknown *const *queues) {
    (void)masks; (void)queues;
    return sc_resize(This, cnt, w, h, fmt, flags);
}

static const IDXGISwapChain3Vtbl kSwapChain3Vtbl = {
    .QueryInterface                 = sc_qi,
    .AddRef                         = sc_addref,
    .Release                        = sc_release,
    .SetPrivateData                 = sc_set_priv,
    .SetPrivateDataInterface        = sc_set_priv_if,
    .GetPrivateData                 = sc_get_priv,
    .GetParent                      = sc_get_parent,
    .GetDevice                      = sc_get_dev,
    .Present                        = sc_present,
    .GetBuffer                      = sc_get_buffer,
    .SetFullscreenState             = sc_set_fs,
    .GetFullscreenState             = sc_get_fs,
    .GetDesc                        = sc_get_desc,
    .ResizeBuffers                  = sc_resize,
    .ResizeTarget                   = sc_resize_target,
    .GetContainingOutput            = sc_get_output,
    .GetFrameStatistics             = sc_get_stats,
    .GetLastPresentCount            = sc_get_last_present,
    .GetDesc1                       = sc_get_desc1,
    .GetFullscreenDesc              = sc_get_fs_desc,
    .GetHwnd                        = sc_get_hwnd,
    .GetCoreWindow                  = sc_get_core_win,
    .Present1                       = sc_present1,
    .IsTemporaryMonoSupported       = sc_is_mono,
    .GetRestrictToOutput            = sc_get_restrict,
    .SetBackgroundColor             = sc_set_bg,
    .GetBackgroundColor             = sc_get_bg,
    .SetRotation                    = sc_set_rot,
    .GetRotation                    = sc_get_rot,
    .SetSourceSize                  = sc_set_src_sz,
    .GetSourceSize                  = sc_get_src_sz,
    .SetMaximumFrameLatency         = sc_set_max_lat,
    .GetMaximumFrameLatency         = sc_get_max_lat,
    .GetFrameLatencyWaitableObject  = sc_get_lat_obj,
    .SetMatrixTransform             = sc_set_mat,
    .GetMatrixTransform             = sc_get_mat,
    .GetCurrentBackBufferIndex      = sc_get_cur_idx,
    .CheckColorSpaceSupport         = sc_check_cs,
    .SetColorSpace1                 = sc_set_cs,
    .ResizeBuffers1                 = sc_resize1,
};

typedef struct wine_sc_factory_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(d3d12_pe_sub_iface_t *This, REFIID riid, void **ppv);
    ULONG   (STDMETHODCALLTYPE *AddRef)(d3d12_pe_sub_iface_t *This);
    ULONG   (STDMETHODCALLTYPE *Release)(d3d12_pe_sub_iface_t *This);
    HRESULT (STDMETHODCALLTYPE *create_swapchain)(d3d12_pe_sub_iface_t *This,
                                                  IDXGIFactory *factory, HWND window,
                                                  const DXGI_SWAP_CHAIN_DESC1 *desc,
                                                  const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs_desc,
                                                  IDXGIOutput *output, IDXGISwapChain1 **out_sc);
} wine_sc_factory_vtbl_t;

static HRESULT STDMETHODCALLTYPE sub_qi(d3d12_pe_sub_iface_t *This, REFIID riid, void **ppv) {
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This->owner;
    return q->iface.lpVtbl->QueryInterface(&q->iface, riid, ppv);
}
static ULONG STDMETHODCALLTYPE sub_addref(d3d12_pe_sub_iface_t *This) {
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This->owner;
    return q->iface.lpVtbl->AddRef(&q->iface);
}
static ULONG STDMETHODCALLTYPE sub_release(d3d12_pe_sub_iface_t *This) {
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This->owner;
    return q->iface.lpVtbl->Release(&q->iface);
}

static HRESULT STDMETHODCALLTYPE wine_sf_create(d3d12_pe_sub_iface_t *This, IDXGIFactory *factory,
                                                HWND window, const DXGI_SWAP_CHAIN_DESC1 *desc,
                                                const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs_desc,
                                                IDXGIOutput *output, IDXGISwapChain1 **out_sc) {
    (void)output;
    if (out_sc) *out_sc = NULL;
    if (!desc || !out_sc) return E_INVALIDARG;
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This->owner;

    uint32_t w = desc->Width, h = desc->Height;
    d3d12_pe_display_resolve_dims(window, &w, &h);
    if (w == 0u) w = 1280u;
    if (h == 0u) h = 720u;

    d3d12_pe_disp_t *disp = d3d12_pe_display_create(window, w, h);

    uint64_t sc_h = 0ull;
    uint32_t actual_bufs = 0u;
    uint32_t fmt = desc->Format ? (uint32_t)desc->Format : (uint32_t)DXGI_FORMAT_B8G8R8A8_UNORM;
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainCreate(
        q->handle, w, h, desc->BufferCount ? desc->BufferCount : 3u, fmt, desc->Flags,
        &sc_h, &actual_bufs);
    if (FAILED(hr) || !sc_h) {
        d3d12_pe_display_destroy(disp);
        return FAILED(hr) ? hr : E_FAIL;
    }

    d3d12_pe_swapchain_t *s = (d3d12_pe_swapchain_t *)bs_wine_patron_calloc(1u, sizeof(*s));
    if (!s) {
        d3d12_pe_display_destroy(disp);
        (void)Vkd3dRpcReleaseObj(sc_h);
        return E_OUTOFMEMORY;
    }
    s->iface.lpVtbl        = &kSwapChain3Vtbl;
    s->refcount            = 1;
    s->magic               = D3D12_PE_MAGIC_SWAPCHAIN;
    s->handle              = sc_h;
    s->queue               = q;
    s->factory             = factory;
    s->hwnd                = window;
    s->disp                = disp;
    bs_wine_patron_copy(&s->desc1, desc, sizeof(s->desc1));
    s->desc1.Width         = w;
    s->desc1.Height        = h;
    s->desc1.Format        = (DXGI_FORMAT)fmt;
    s->desc1.BufferCount   = actual_bufs ? actual_bufs : (desc->BufferCount ? desc->BufferCount : 3u);
    if (fs_desc) {
        bs_wine_patron_copy(&s->fs_desc, fs_desc, sizeof(s->fs_desc));
    } else {
        s->fs_desc.Windowed = TRUE;
    }
    s->rotation = DXGI_MODE_ROTATION_IDENTITY;
    pe_latency_init(desc->Flags, &s->latency_event, &s->max_latency);
    q->iface.lpVtbl->AddRef(&q->iface);
    if (factory) factory->lpVtbl->AddRef(factory);

    *out_sc = (IDXGISwapChain1 *)&s->iface;
    return S_OK;
}

static const wine_sc_factory_vtbl_t kWineScFactoryVtbl = {
    .QueryInterface   = sub_qi,
    .AddRef           = sub_addref,
    .Release          = sub_release,
    .create_swapchain = wine_sf_create,
};

/* =========================================================================
 * 2. DXVK DXGI SwapChain (IDXGIVkSwapChain2) + IDXGIVkSwapChainFactory
 * ========================================================================= */

typedef struct d3d12_pe_vk_sc d3d12_pe_vk_sc_t;

typedef struct dxgi_vk_frame_stats {
    uint64_t present_count;
    uint64_t present_qpc_time;
} dxgi_vk_frame_stats_t;

typedef struct dxgi_vk_sc2_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(d3d12_pe_vk_sc_t *This, REFIID riid, void **ppv);
    ULONG   (STDMETHODCALLTYPE *AddRef)(d3d12_pe_vk_sc_t *This);
    ULONG   (STDMETHODCALLTYPE *Release)(d3d12_pe_vk_sc_t *This);
    HRESULT (STDMETHODCALLTYPE *GetDesc)(d3d12_pe_vk_sc_t *This, DXGI_SWAP_CHAIN_DESC1 *pDesc);
    HRESULT (STDMETHODCALLTYPE *GetAdapter)(d3d12_pe_vk_sc_t *This, REFIID riid, void **ppv);
    HRESULT (STDMETHODCALLTYPE *GetDevice)(d3d12_pe_vk_sc_t *This, REFIID riid, void **ppDev);
    HRESULT (STDMETHODCALLTYPE *GetImage)(d3d12_pe_vk_sc_t *This, UINT id, REFIID riid, void **ppBuf);
    UINT    (STDMETHODCALLTYPE *GetImageIndex)(d3d12_pe_vk_sc_t *This);
    UINT    (STDMETHODCALLTYPE *GetFrameLatency)(d3d12_pe_vk_sc_t *This);
    HANDLE  (STDMETHODCALLTYPE *GetFrameLatencyEvent)(d3d12_pe_vk_sc_t *This);
    HRESULT (STDMETHODCALLTYPE *ChangeProperties)(d3d12_pe_vk_sc_t *This, const DXGI_SWAP_CHAIN_DESC1 *d,
                                                  const UINT *masks, IUnknown *const *queues);
    HRESULT (STDMETHODCALLTYPE *SetPresentRegion)(d3d12_pe_vk_sc_t *This, const RECT *r);
    HRESULT (STDMETHODCALLTYPE *SetGammaControl)(d3d12_pe_vk_sc_t *This, UINT n, const DXGI_RGB *pts);
    HRESULT (STDMETHODCALLTYPE *SetFrameLatency)(d3d12_pe_vk_sc_t *This, UINT max_lat);
    HRESULT (STDMETHODCALLTYPE *Present)(d3d12_pe_vk_sc_t *This, UINT sync, UINT flags,
                                         const DXGI_PRESENT_PARAMETERS *params);
    UINT    (STDMETHODCALLTYPE *CheckColorSpaceSupport)(d3d12_pe_vk_sc_t *This, DXGI_COLOR_SPACE_TYPE cs);
    HRESULT (STDMETHODCALLTYPE *SetColorSpace)(d3d12_pe_vk_sc_t *This, DXGI_COLOR_SPACE_TYPE cs);
    HRESULT (STDMETHODCALLTYPE *SetHDRMetaData)(d3d12_pe_vk_sc_t *This, const void *meta);
    void    (STDMETHODCALLTYPE *GetLastPresentCount)(d3d12_pe_vk_sc_t *This, UINT64 *cnt);
    void    (STDMETHODCALLTYPE *GetFrameStatistics)(d3d12_pe_vk_sc_t *This, dxgi_vk_frame_stats_t *st);
    void    (STDMETHODCALLTYPE *SetTargetFrameRate)(d3d12_pe_vk_sc_t *This, double fps);
} dxgi_vk_sc2_vtbl_t;

struct d3d12_pe_vk_sc {
    const dxgi_vk_sc2_vtbl_t *lpVtbl;
    LONG                      refcount;
    uint32_t                  magic;
    uint64_t                  handle;
    d3d12_pe_queue_t         *queue;
    DXGI_SWAP_CHAIN_DESC1     desc;
    UINT                      max_latency;
    UINT64                    present_count;
    HANDLE                    latency_event;
    d3d12_pe_disp_t          *disp;
};

static HRESULT STDMETHODCALLTYPE vksc_qi(d3d12_pe_vk_sc_t *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &kIID_IDXGIVkSwapChain) ||
        d3d12_pe_guid_eq(riid, &kIID_IDXGIVkSwapChain1) ||
        d3d12_pe_guid_eq(riid, &kIID_IDXGIVkSwapChain2)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("IDXGIVkSwapChain2", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE vksc_addref(d3d12_pe_vk_sc_t *This) {
    return (ULONG)InterlockedIncrement(&This->refcount);
}
static ULONG STDMETHODCALLTYPE vksc_release(d3d12_pe_vk_sc_t *This) {
    ULONG ref = (ULONG)InterlockedDecrement(&This->refcount);
    if (ref == 0u) {
        d3d12_pe_display_destroy(This->disp);
        This->disp = NULL;
        if (This->handle) (void)Vkd3dRpcReleaseObj(This->handle);
        if (This->latency_event) CloseHandle(This->latency_event);
        if (This->queue) This->queue->iface.lpVtbl->Release(&This->queue->iface);
        This->magic = 0u;
        bs_wine_patron_free(This);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE vksc_get_desc(d3d12_pe_vk_sc_t *This, DXGI_SWAP_CHAIN_DESC1 *d) {
    if (!d) return E_INVALIDARG;
    bs_wine_patron_copy(d, &This->desc, sizeof(*d));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE vksc_get_adapter(d3d12_pe_vk_sc_t *This, REFIID r, void **ppv) {
    return d3d12_pe_device_get_adapter(This->queue ? This->queue->dev : NULL, r, ppv);
}
static HRESULT STDMETHODCALLTYPE vksc_get_dev(d3d12_pe_vk_sc_t *This, REFIID r, void **ppDev) {
    return d3d12_pe_device_get_child_ref(This->queue ? This->queue->dev : NULL, r, ppDev);
}
static HRESULT STDMETHODCALLTYPE vksc_get_image(d3d12_pe_vk_sc_t *This, UINT id, REFIID r, void **ppBuf) {
    if (ppBuf) *ppBuf = NULL;
    if (!ppBuf) return E_INVALIDARG;
    uint64_t rh = 0ull, va = 0ull;
    D3D12_RESOURCE_DESC rd;
    bs_wine_patron_zero(&rd, sizeof(rd));
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainGetBuffer(This->handle, id, &rh, &va, &rd);
    if (FAILED(hr) || !rh) return FAILED(hr) ? hr : E_FAIL;
    D3D12_HEAP_PROPERTIES hp;
    bs_wine_patron_zero(&hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    return d3d12_pe_wrap_res_obj(This->queue->dev, rh, va, &rd, &hp, D3D12_HEAP_FLAG_NONE, r, ppBuf);
}
static UINT STDMETHODCALLTYPE vksc_get_idx(d3d12_pe_vk_sc_t *This) {
    uint32_t idx = 0u;
    (void)Vkd3dRpcSwapChainGetIndex(This->handle, &idx);
    return idx;
}
static UINT STDMETHODCALLTYPE vksc_get_lat(d3d12_pe_vk_sc_t *This) { return This->max_latency; }
static HANDLE STDMETHODCALLTYPE vksc_get_lat_ev(d3d12_pe_vk_sc_t *This) {
    return pe_latency_dup(This->latency_event);
}
static HRESULT STDMETHODCALLTYPE vksc_change_props(d3d12_pe_vk_sc_t *This,
                                                   const DXGI_SWAP_CHAIN_DESC1 *d,
                                                   const UINT *masks, IUnknown *const *queues) {
    (void)masks; (void)queues;
    if (!d) return E_INVALIDARG;
    uint32_t w = d->Width ? d->Width : This->desc.Width;
    uint32_t h = d->Height ? d->Height : This->desc.Height;
    uint32_t bc = d->BufferCount ? d->BufferCount : This->desc.BufferCount;
    DXGI_FORMAT fmt = (d->Format != DXGI_FORMAT_UNKNOWN) ? d->Format : This->desc.Format;
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainResize(This->handle, w, h, bc, (uint32_t)fmt);
    if (SUCCEEDED(hr)) {
        bs_wine_patron_copy(&This->desc, d, sizeof(This->desc));
        This->desc.Width       = w;
        This->desc.Height      = h;
        This->desc.BufferCount = bc;
        This->desc.Format      = fmt;
        d3d12_pe_display_resize(This->disp, w, h);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE vksc_set_region(d3d12_pe_vk_sc_t *This, const RECT *r) {
    (void)This; (void)r;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE vksc_set_gamma(d3d12_pe_vk_sc_t *This, UINT n, const DXGI_RGB *p) {
    (void)This; (void)n; (void)p;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE vksc_set_lat(d3d12_pe_vk_sc_t *This, UINT l) {
    return pe_latency_set(This->latency_event, &This->max_latency, l);
}
static HRESULT STDMETHODCALLTYPE vksc_present(d3d12_pe_vk_sc_t *This, UINT sync, UINT flags,
                                              const DXGI_PRESENT_PARAMETERS *params) {
    (void)params;
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainPresent(This->handle, sync, flags);
    if (SUCCEEDED(hr)) {
        This->present_count++;
        pe_latency_on_present(This->latency_event, flags);
        if ((flags & DXGI_PRESENT_TEST) == 0u) d3d12_pe_display_present(This->disp);
    }
    return hr;
}
static UINT STDMETHODCALLTYPE vksc_check_cs(d3d12_pe_vk_sc_t *This, DXGI_COLOR_SPACE_TYPE cs) {
    (void)This;
    return (cs == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
               ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT
               : 0u;
}
static HRESULT STDMETHODCALLTYPE vksc_set_cs(d3d12_pe_vk_sc_t *This, DXGI_COLOR_SPACE_TYPE cs) {
    (void)This; (void)cs;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE vksc_set_hdr(d3d12_pe_vk_sc_t *This, const void *meta) {
    (void)This; (void)meta;
    return S_OK;
}
static void STDMETHODCALLTYPE vksc_last_present(d3d12_pe_vk_sc_t *This, UINT64 *cnt) {
    if (cnt) *cnt = This->present_count;
}
static void STDMETHODCALLTYPE vksc_frame_stats(d3d12_pe_vk_sc_t *This, dxgi_vk_frame_stats_t *st) {
    if (!st) return;
    st->present_count    = This->present_count;
    LARGE_INTEGER li;
    li.QuadPart = 0;
    (void)QueryPerformanceCounter(&li);
    st->present_qpc_time = (uint64_t)li.QuadPart;
}
static void STDMETHODCALLTYPE vksc_target_fps(d3d12_pe_vk_sc_t *This, double fps) {
    (void)This; (void)fps;
}

static const dxgi_vk_sc2_vtbl_t kDxgiVkSc2Vtbl = {
    .QueryInterface         = vksc_qi,
    .AddRef                 = vksc_addref,
    .Release                = vksc_release,
    .GetDesc                = vksc_get_desc,
    .GetAdapter             = vksc_get_adapter,
    .GetDevice              = vksc_get_dev,
    .GetImage               = vksc_get_image,
    .GetImageIndex          = vksc_get_idx,
    .GetFrameLatency        = vksc_get_lat,
    .GetFrameLatencyEvent   = vksc_get_lat_ev,
    .ChangeProperties       = vksc_change_props,
    .SetPresentRegion       = vksc_set_region,
    .SetGammaControl        = vksc_set_gamma,
    .SetFrameLatency        = vksc_set_lat,
    .Present                = vksc_present,
    .CheckColorSpaceSupport = vksc_check_cs,
    .SetColorSpace          = vksc_set_cs,
    .SetHDRMetaData         = vksc_set_hdr,
    .GetLastPresentCount    = vksc_last_present,
    .GetFrameStatistics     = vksc_frame_stats,
    .SetTargetFrameRate     = vksc_target_fps,
};

typedef struct vk_sc_factory_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(d3d12_pe_sub_iface_t *This, REFIID riid, void **ppv);
    ULONG   (STDMETHODCALLTYPE *AddRef)(d3d12_pe_sub_iface_t *This);
    ULONG   (STDMETHODCALLTYPE *Release)(d3d12_pe_sub_iface_t *This);
    HRESULT (STDMETHODCALLTYPE *CreateSwapChain)(d3d12_pe_sub_iface_t *This, void *surface_factory,
                                                 const DXGI_SWAP_CHAIN_DESC1 *desc, void **out_sc);
} vk_sc_factory_vtbl_t;

static HRESULT STDMETHODCALLTYPE vk_sf_create(d3d12_pe_sub_iface_t *This, void *surface_factory,
                                              const DXGI_SWAP_CHAIN_DESC1 *desc, void **out_sc) {
    (void)surface_factory;
    if (out_sc) *out_sc = NULL;
    if (!desc || !out_sc) return E_INVALIDARG;
    d3d12_pe_queue_t *q = (d3d12_pe_queue_t *)This->owner;

    uint32_t w = desc->Width ? desc->Width : 1280u;
    uint32_t h = desc->Height ? desc->Height : 720u;
    d3d12_pe_disp_t *disp = d3d12_pe_display_create(NULL, w, h);

    uint64_t sc_h = 0ull;
    uint32_t actual_bufs = 0u;
    uint32_t fmt = desc->Format ? (uint32_t)desc->Format : (uint32_t)DXGI_FORMAT_B8G8R8A8_UNORM;
    HRESULT hr = (HRESULT)Vkd3dRpcSwapChainCreate(
        q->handle, w, h, desc->BufferCount ? desc->BufferCount : 3u, fmt, desc->Flags,
        &sc_h, &actual_bufs);
    if (FAILED(hr) || !sc_h) {
        d3d12_pe_display_destroy(disp);
        return FAILED(hr) ? hr : E_FAIL;
    }

    d3d12_pe_vk_sc_t *s = (d3d12_pe_vk_sc_t *)bs_wine_patron_calloc(1u, sizeof(*s));
    if (!s) {
        d3d12_pe_display_destroy(disp);
        (void)Vkd3dRpcReleaseObj(sc_h);
        return E_OUTOFMEMORY;
    }
    s->lpVtbl           = &kDxgiVkSc2Vtbl;
    s->refcount         = 1;
    s->magic            = D3D12_PE_MAGIC_VK_SC;
    s->handle           = sc_h;
    s->queue            = q;
    s->disp             = disp;
    bs_wine_patron_copy(&s->desc, desc, sizeof(s->desc));
    s->desc.Width       = w;
    s->desc.Height      = h;
    s->desc.Format      = (DXGI_FORMAT)fmt;
    s->desc.BufferCount = actual_bufs ? actual_bufs : (desc->BufferCount ? desc->BufferCount : 3u);
    pe_latency_init(desc->Flags, &s->latency_event, &s->max_latency);
    q->iface.lpVtbl->AddRef(&q->iface);
    *out_sc = s;
    return S_OK;
}

static const vk_sc_factory_vtbl_t kVkScFactoryVtbl = {
    .QueryInterface  = sub_qi,
    .AddRef          = sub_addref,
    .Release         = sub_release,
    .CreateSwapChain = vk_sf_create,
};

void d3d12_pe_queue_init_swapchain_factories(d3d12_pe_queue_t *q) {
    if (!q) return;
    q->wine_sc_factory.lpVtbl = &kWineScFactoryVtbl;
    q->wine_sc_factory.owner  = q;
    q->vk_sc_factory.lpVtbl   = &kVkScFactoryVtbl;
    q->vk_sc_factory.owner    = q;
}

HRESULT d3d12_pe_queue_qi_swapchain(d3d12_pe_queue_t *q, REFIID riid, void **ppv) {
    if (!q || !ppv) return E_NOINTERFACE;
    if (d3d12_pe_guid_eq(riid, &kIID_IWineDXGISwapChainFactory)) {
        q->iface.lpVtbl->AddRef(&q->iface);
        *ppv = &q->wine_sc_factory;
        return S_OK;
    }
    if (d3d12_pe_guid_eq(riid, &kIID_IDXGIVkSwapChainFactory)) {
        q->iface.lpVtbl->AddRef(&q->iface);
        *ppv = &q->vk_sc_factory;
        return S_OK;
    }
    return E_NOINTERFACE;
}

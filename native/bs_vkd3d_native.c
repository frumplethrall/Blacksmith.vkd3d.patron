/*
 * vkd3d.patron/native/bs_vkd3d_native.c
 * Quarantined native arm64 macOS vkd3d-proton 3.2 DIP backend adapter.
 *
 * Exports STRICTLY one symbol: bs_vkd3d_native_get_backend_v1()
 * implementing p_vkd3d_backend_v1_t over vkd3d.patron's borrowed Khronos
 * Vulkan 1.4 bridge (ZERO external libvulkan/MoltenVK, ZERO Metal/AppKit).
 */
#include "bs_vkd3d_rpc_internal.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BS_VKD3D_NATIVE_EXPORT __attribute__((visibility("default")))

typedef struct bs_vkd3d_native_state {
    pthread_mutex_t     lock;
    int                 bound;
    p_vkd3d_vk_env_v1_t env;
    bs_vkd3d_rpc_t     *rpc;
    int                 has_temper;
    bs_temper_profile_t temper;
} bs_vkd3d_native_state_t;

static bs_vkd3d_native_state_t g_native = {
    .lock  = PTHREAD_MUTEX_INITIALIZER,
    .bound = 0,
};

/* Required debug-control hooks normally supplied by libs/d3d12core/main.c. */
uint32_t vkd3d_debug_control_get_behavior_flags(void) { return 0u; }
bool     vkd3d_debug_control_mute_message_id(const char *vuid) { (void)vuid; return false; }
bool     vkd3d_debug_control_is_test_suite(void) { return false; }
bool     vkd3d_debug_control_explode_on_vvl_error(void) { return false; }
bool     vkd3d_debug_control_has_out_of_spec_test_behavior(uint32_t behavior) { (void)behavior; return false; }

static VkResult VKAPI_PTR bs_vkd3d_shim_create_instance(
    const VkInstanceCreateInfo *create_info,
    const VkAllocationCallbacks *allocator,
    VkInstance *out_instance) {
    (void)allocator;
    if (!out_instance) return VK_ERROR_INITIALIZATION_FAILED;
    *out_instance = VK_NULL_HANDLE;

    int (*create_fn)(void *, const void *, void **) = NULL;
    void *bridge_ctx = NULL;
    pthread_mutex_lock(&g_native.lock);
    if (g_native.bound) {
        create_fn  = g_native.env.create_borrowed_instance;
        bridge_ctx = g_native.env.bridge_ctx;
    }
    pthread_mutex_unlock(&g_native.lock);

    if (!create_fn || !bridge_ctx) return VK_ERROR_INITIALIZATION_FAILED;
    void *raw_inst = NULL;
    int rc = create_fn(bridge_ctx, create_info, &raw_inst);
    if (rc == (int)VK_SUCCESS && raw_inst) {
        *out_instance = (VkInstance)raw_inst;
        return VK_SUCCESS;
    }
    return (rc != 0) ? (VkResult)rc : VK_ERROR_INITIALIZATION_FAILED;
}

static PFN_vkVoidFunction VKAPI_PTR bs_vkd3d_gipa_shim(VkInstance instance, const char *name) {
    if (!name || !name[0]) return NULL;
    if (strcmp(name, "vkCreateInstance") == 0) {
        return (PFN_vkVoidFunction)(void *)bs_vkd3d_shim_create_instance;
    }
    p_vkd3d_gipa_fn_t gipa = NULL;
    pthread_mutex_lock(&g_native.lock);
    if (g_native.bound) gipa = g_native.env.get_instance_proc_addr;
    pthread_mutex_unlock(&g_native.lock);
    if (!gipa) return NULL;
    return (PFN_vkVoidFunction)(void *)gipa((void *)instance, name);
}

static int native_bind_vk_env(void *vctx, const p_vkd3d_vk_env_v1_t *env) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    if (!st || !env || env->size < (uint32_t)sizeof(*env) ||
        env->abi_version != P_VKD3D_ABI_V1 ||
        !env->get_instance_proc_addr || !env->create_borrowed_instance || !env->bridge_ctx) {
        return P_VKD3D_ERR_INVALID;
    }
    pthread_mutex_lock(&st->lock);
    st->env   = *env;
    st->bound = 1;
    pthread_mutex_unlock(&st->lock);
    return P_VKD3D_OK;
}

static void native_unbind_vk_env(void *vctx) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    if (!st) return;
    bs_vkd3d_rpc_t *rpc = NULL;
    pthread_mutex_lock(&st->lock);
    rpc = st->rpc;
    pthread_mutex_unlock(&st->lock);
    if (rpc) bs_vkd3d_rpc_reset(rpc);

    pthread_mutex_lock(&st->lock);
    st->bound = 0;
    memset(&st->env, 0, sizeof(st->env));
    pthread_mutex_unlock(&st->lock);
}

static int native_create_d3d12_device(void *vctx, const p_vkd3d_d3d12_desc_t *desc,
                                      const void *riid, void **out_device) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    if (!st || !out_device) return P_VKD3D_ERR_INVALID;
    *out_device = NULL;

    int is_bound = 0;
    pthread_mutex_lock(&st->lock);
    is_bound = st->bound;
    pthread_mutex_unlock(&st->lock);
    if (!is_bound) return P_VKD3D_ERR_NO_VK;

    static const char *const kInstExts[1] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
    };
    static const char *const kOptInstExts[1] = {
        VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME,
    };
    static const char *const kDevExts[1] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    struct vkd3d_instance_create_info inst_ci;
    memset(&inst_ci, 0, sizeof(inst_ci));
    inst_ci.pfn_vkGetInstanceProcAddr        = bs_vkd3d_gipa_shim;
    inst_ci.instance_extensions              = kInstExts;
    inst_ci.instance_extension_count         = 1u;
    inst_ci.optional_instance_extensions     = kOptInstExts;
    inst_ci.optional_instance_extension_count = 1u;

    struct vkd3d_instance *vkd3d_inst = NULL;
    HRESULT hr = vkd3d_create_instance(&inst_ci, &vkd3d_inst);
    if (FAILED(hr) || !vkd3d_inst) return P_VKD3D_ERR_VK_FAIL;

    uint32_t min_fl = (desc && desc->min_feature_level)
        ? desc->min_feature_level : (uint32_t)D3D_FEATURE_LEVEL_11_0;
    struct vkd3d_device_create_info dev_ci;
    memset(&dev_ci, 0, sizeof(dev_ci));
    dev_ci.minimum_feature_level  = (D3D_FEATURE_LEVEL)min_fl;
    dev_ci.instance               = vkd3d_inst;
    dev_ci.device_extensions      = kDevExts;
    dev_ci.device_extension_count = 1u;

    REFIID use_iid = riid ? (REFIID)riid : &IID_ID3D12Device;
    hr = vkd3d_create_device(&dev_ci, use_iid, out_device);
    vkd3d_instance_decref(vkd3d_inst);

    if (FAILED(hr) || !*out_device) {
        *out_device = NULL;
        return P_VKD3D_ERR_FAILED;
    }
    return P_VKD3D_OK;
}

static HRESULT STDMETHODCALLTYPE native_D3D12CreateDevice(
    IUnknown *adapter, D3D_FEATURE_LEVEL min_fl, REFIID riid, void **out_dev) {
    if (!out_dev) return E_INVALIDARG;
    p_vkd3d_d3d12_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.size              = (uint32_t)sizeof(desc);
    desc.min_feature_level = (uint32_t)min_fl;
    desc.adapter_or_null   = adapter;
    int rc = native_create_d3d12_device(&g_native, &desc, riid, out_dev);
    return (rc == P_VKD3D_OK) ? S_OK : E_FAIL;
}

typedef struct native_proc_entry {
    const char *name;
    void       *fn;
} native_proc_entry_t;

static void *native_get_proc_addr(void *vctx, const char *sym_name) {
    (void)vctx;
    if (!sym_name || !sym_name[0]) return NULL;
    static const native_proc_entry_t kProcs[] = {
        { "D3D12CreateDevice",                         (void *)native_D3D12CreateDevice },
        { "D3D12SerializeRootSignature",               (void *)vkd3d_serialize_root_signature },
        { "D3D12SerializeVersionedRootSignature",      (void *)vkd3d_serialize_versioned_root_signature },
        { "D3D12CreateRootSignatureDeserializer",      (void *)vkd3d_create_root_signature_deserializer },
        { "D3D12CreateVersionedRootSignatureDeserializer", (void *)vkd3d_create_versioned_root_signature_deserializer },
        { "vkd3d_create_instance",                     (void *)vkd3d_create_instance },
        { "vkd3d_create_device",                       (void *)vkd3d_create_device },
        { "vkd3d_get_vk_device",                       (void *)vkd3d_get_vk_device },
        { "vkd3d_get_vk_physical_device",              (void *)vkd3d_get_vk_physical_device },
        { "vkd3d_instance_from_device",                (void *)vkd3d_instance_from_device },
        { "vkd3d_instance_get_vk_instance",            (void *)vkd3d_instance_get_vk_instance },
        { "vkd3d_acquire_vk_queue",                    (void *)vkd3d_acquire_vk_queue },
        { "vkd3d_release_vk_queue",                    (void *)vkd3d_release_vk_queue },
        { "vkd3d_get_vk_queue_family_index",           (void *)vkd3d_get_vk_queue_family_index },
        { "vkd3d_get_vk_queue_index",                  (void *)vkd3d_get_vk_queue_index },
        { "vkd3d_get_vk_format",                       (void *)vkd3d_get_vk_format },
        { "vkd3d_get_dxgi_format",                     (void *)vkd3d_get_dxgi_format },
    };
    for (size_t i = 0u; i < sizeof(kProcs) / sizeof(kProcs[0]); i++) {
        if (strcmp(sym_name, kProcs[i].name) == 0) return kProcs[i].fn;
    }
    return NULL;
}

/* ---- Quarantined IDXGIVkSurfaceFactory + IDXGIVkSwapChain Bridge ---- */

typedef struct bs_vkd3d_surface_factory {
    IDXGIVkSurfaceFactory    iface;
    bs_vkd3d_native_state_t *st;
    uint32_t                 refcount;
} bs_vkd3d_surface_factory_t;

struct p_vkd3d_swapchain {
    IDXGIVkSwapChain     *chain;
    DXGI_SWAP_CHAIN_DESC1 desc;
};

static HRESULT STDMETHODCALLTYPE bs_sf_QueryInterface(
    IDXGIVkSurfaceFactory *iface, REFIID riid, void **out_obj) {
    if (!iface || !out_obj) return E_POINTER;
    *out_obj = NULL;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDXGIVkSurfaceFactory)) {
        IDXGIVkSurfaceFactory_AddRef(iface);
        *out_obj = iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE bs_sf_AddRef(IDXGIVkSurfaceFactory *iface) {
    bs_vkd3d_surface_factory_t *sf = (bs_vkd3d_surface_factory_t *)iface;
    return (ULONG)__atomic_add_fetch(&sf->refcount, 1u, __ATOMIC_RELAXED);
}

static ULONG STDMETHODCALLTYPE bs_sf_Release(IDXGIVkSurfaceFactory *iface) {
    bs_vkd3d_surface_factory_t *sf = (bs_vkd3d_surface_factory_t *)iface;
    uint32_t ref = __atomic_sub_fetch(&sf->refcount, 1u, __ATOMIC_ACQ_REL);
    if (ref == 0u) free(sf);
    return (ULONG)ref;
}

static VkResult STDMETHODCALLTYPE bs_sf_CreateSurface(
    IDXGIVkSurfaceFactory *iface, VkInstance instance, VkPhysicalDevice adapter,
    VkSurfaceKHR *pSurface) {
    (void)adapter;
    bs_vkd3d_surface_factory_t *sf = (bs_vkd3d_surface_factory_t *)iface;
    if (!sf || !sf->st || !instance || !pSurface) return VK_ERROR_SURFACE_LOST_KHR;
    *pSurface = VK_NULL_HANDLE;

    int (*create_surf_fn)(void *, void *, void **) = NULL;
    void *bridge_ctx = NULL;
    pthread_mutex_lock(&sf->st->lock);
    if (sf->st->bound) {
        create_surf_fn = sf->st->env.create_host_surface;
        bridge_ctx     = sf->st->env.bridge_ctx;
    }
    pthread_mutex_unlock(&sf->st->lock);
    if (!create_surf_fn || !bridge_ctx) return VK_ERROR_SURFACE_LOST_KHR;

    void *raw_surf = NULL;
    int rc = create_surf_fn(bridge_ctx, (void *)instance, &raw_surf);
    if (rc == (int)VK_SUCCESS && raw_surf) {
        *pSurface = (VkSurfaceKHR)(uintptr_t)raw_surf;
        return VK_SUCCESS;
    }
    return (rc != 0) ? (VkResult)rc : VK_ERROR_SURFACE_LOST_KHR;
}

static const IDXGIVkSurfaceFactoryVtbl kSurfaceFactoryVtbl = {
    .QueryInterface = bs_sf_QueryInterface,
    .AddRef         = bs_sf_AddRef,
    .Release        = bs_sf_Release,
    .CreateSurface  = bs_sf_CreateSurface,
};

static uint32_t clamp_buf_count(uint32_t n) {
    if (n == 0u) return 3u;
    if (n < 2u)  return 2u;
    if (n > 16u) return 16u;
    return n;
}

static int native_create_swapchain(void *vctx, const p_vkd3d_swapchain_desc_t *desc,
                                   p_vkd3d_swapchain_t **out_sc) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    if (!st || !desc || desc->size < (uint32_t)sizeof(*desc) ||
        !desc->command_queue || desc->width == 0u || desc->height == 0u || !out_sc) {
        return P_VKD3D_ERR_INVALID;
    }
    *out_sc = NULL;

    int is_bound = 0;
    pthread_mutex_lock(&st->lock);
    is_bound = (st->bound && st->env.create_host_surface != NULL) ? 1 : 0;
    pthread_mutex_unlock(&st->lock);
    if (!is_bound) return P_VKD3D_ERR_NO_VK;

    ID3D12CommandQueue *queue = (ID3D12CommandQueue *)desc->command_queue;
    IDXGIVkSwapChainFactory *factory = NULL;
    HRESULT hr = ID3D12CommandQueue_QueryInterface(
        queue, &IID_IDXGIVkSwapChainFactory, (void **)&factory);
    if (FAILED(hr) || !factory) return P_VKD3D_ERR_FAILED;

    bs_vkd3d_surface_factory_t *sf =
        (bs_vkd3d_surface_factory_t *)calloc(1u, sizeof(*sf));
    if (!sf) {
        IDXGIVkSwapChainFactory_Release(factory);
        return P_VKD3D_ERR_NOMEM;
    }
    sf->iface.lpVtbl = &kSurfaceFactoryVtbl;
    sf->st           = st;
    sf->refcount     = 1u;

    DXGI_SWAP_CHAIN_DESC1 sc_desc;
    memset(&sc_desc, 0, sizeof(sc_desc));
    sc_desc.Width            = desc->width;
    sc_desc.Height           = desc->height;
    sc_desc.Format           = desc->dxgi_format
                                   ? (DXGI_FORMAT)desc->dxgi_format
                                   : DXGI_FORMAT_B8G8R8A8_UNORM;
    sc_desc.SampleDesc.Count = 1u;
    sc_desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc_desc.BufferCount      = clamp_buf_count(desc->buffer_count);
    sc_desc.Scaling          = DXGI_SCALING_STRETCH;
    sc_desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sc_desc.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;
    sc_desc.Flags            = desc->flags;

    IDXGIVkSwapChain *chain = NULL;
    hr = IDXGIVkSwapChainFactory_CreateSwapChain(factory, &sf->iface, &sc_desc, &chain);
    IDXGIVkSurfaceFactory_Release(&sf->iface);
    IDXGIVkSwapChainFactory_Release(factory);
    if (FAILED(hr) || !chain) return P_VKD3D_ERR_FAILED;

    p_vkd3d_swapchain_t *sc = (p_vkd3d_swapchain_t *)calloc(1u, sizeof(*sc));
    if (!sc) {
        IDXGIVkSwapChain_Release(chain);
        return P_VKD3D_ERR_NOMEM;
    }
    sc->chain = chain;
    sc->desc  = sc_desc;
    *out_sc   = sc;
    return P_VKD3D_OK;
}

static void native_destroy_swapchain(void *vctx, p_vkd3d_swapchain_t *sc) {
    (void)vctx;
    if (!sc) return;
    if (sc->chain) IDXGIVkSwapChain_Release(sc->chain);
    free(sc);
}

static int native_swapchain_get_backbuffer(void *vctx, p_vkd3d_swapchain_t *sc, uint32_t index,
                                           const void *riid, void **out_resource) {
    (void)vctx;
    if (!sc || !sc->chain || !out_resource) return P_VKD3D_ERR_INVALID;
    *out_resource = NULL;
    REFIID use_iid = riid ? (REFIID)riid : &IID_ID3D12Resource;
    HRESULT hr = IDXGIVkSwapChain_GetImage(sc->chain, index, use_iid, out_resource);
    return (SUCCEEDED(hr) && *out_resource) ? P_VKD3D_OK : P_VKD3D_ERR_FAILED;
}

static uint32_t native_swapchain_get_current_index(void *vctx, const p_vkd3d_swapchain_t *sc) {
    (void)vctx;
    if (!sc || !sc->chain) return 0u;
    return (uint32_t)IDXGIVkSwapChain_GetImageIndex(sc->chain);
}

static int native_swapchain_present(void *vctx, p_vkd3d_swapchain_t *sc,
                                    uint32_t sync_interval, uint32_t flags) {
    (void)vctx;
    if (!sc || !sc->chain) return P_VKD3D_ERR_INVALID;
    HRESULT hr = IDXGIVkSwapChain_Present(sc->chain, sync_interval, flags, NULL);
    return SUCCEEDED(hr) ? P_VKD3D_OK : P_VKD3D_ERR_FAILED;
}

static int native_swapchain_resize(void *vctx, p_vkd3d_swapchain_t *sc, uint32_t width,
                                   uint32_t height, uint32_t buffer_count, uint32_t dxgi_format) {
    (void)vctx;
    if (!sc || !sc->chain || width == 0u || height == 0u) return P_VKD3D_ERR_INVALID;
    DXGI_SWAP_CHAIN_DESC1 next = sc->desc;
    next.Width  = width;
    next.Height = height;
    if (buffer_count != 0u) next.BufferCount = clamp_buf_count(buffer_count);
    if (dxgi_format != 0u)  next.Format      = (DXGI_FORMAT)dxgi_format;

    HRESULT hr = IDXGIVkSwapChain_ChangeProperties(sc->chain, &next, NULL, NULL);
    if (FAILED(hr)) {
        return (hr == DXGI_ERROR_INVALID_CALL) ? P_VKD3D_ERR_STATE : P_VKD3D_ERR_FAILED;
    }
    sc->desc = next;
    return P_VKD3D_OK;
}

static bs_vkd3d_rpc_t *native_ensure_rpc(bs_vkd3d_native_state_t *st) {
    if (!st) return NULL;
    pthread_mutex_lock(&st->lock);
    if (!st->rpc) {
        st->rpc = bs_vkd3d_rpc_create(st);
        if (st->rpc && st->has_temper) {
            bs_vkd3d_rpc_set_temper(st->rpc, &st->temper);
        }
    }
    bs_vkd3d_rpc_t *rpc = st->rpc;
    pthread_mutex_unlock(&st->lock);
    return rpc;
}

static void native_set_temper(void *vctx, const struct bs_temper_profile *profile) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    if (!st) return;
    pthread_mutex_lock(&st->lock);
    if (profile) {
        st->temper     = *profile;
        st->has_temper = 1;
    } else {
        memset(&st->temper, 0, sizeof(st->temper));
        st->has_temper = 0;
    }
    bs_vkd3d_rpc_t *rpc = st->rpc;
    pthread_mutex_unlock(&st->lock);
    if (rpc) bs_vkd3d_rpc_set_temper(rpc, profile);
}

static int native_get_wine_ops(void *vctx, void *out_ops, uint32_t ops_size, void **out_user_ctx) {
    if (!out_ops || ops_size != (uint32_t)sizeof(p_vkd3d_wine_ops_t) || !out_user_ctx) {
        return P_VKD3D_ERR_INVALID;
    }
    bs_vkd3d_rpc_t *rpc = native_ensure_rpc((bs_vkd3d_native_state_t *)vctx);
    if (!rpc) return P_VKD3D_ERR_NOMEM;
    bs_vkd3d_rpc_fill_wine_ops((p_vkd3d_wine_ops_t *)out_ops);
    *out_user_ctx = rpc;
    return P_VKD3D_OK;
}

/* Internal hooks for bs_vkd3d_rpc_objs.c (hidden visibility, not exported). */
int bs_vkd3d_native_create_device_raw(void *native_ctx, uint32_t min_fl, void **out_dev) {
    p_vkd3d_d3d12_desc_t desc = { (uint32_t)sizeof(desc), min_fl, NULL };
    return native_create_d3d12_device(native_ctx, &desc, &IID_ID3D12Device, out_dev);
}

int bs_vkd3d_native_create_swapchain_raw(void *native_ctx, const p_vkd3d_swapchain_desc_t *desc,
                                         p_vkd3d_swapchain_t **out_sc) {
    return native_create_swapchain(native_ctx, desc, out_sc);
}

void bs_vkd3d_native_destroy_swapchain_raw(void *native_ctx, p_vkd3d_swapchain_t *sc) {
    native_destroy_swapchain(native_ctx, sc);
}

int bs_vkd3d_native_sc_get_backbuffer_raw(void *native_ctx, p_vkd3d_swapchain_t *sc,
                                          uint32_t index, void **out_res) {
    return native_swapchain_get_backbuffer(native_ctx, sc, index, &IID_ID3D12Resource, out_res);
}

uint32_t bs_vkd3d_native_sc_get_index_raw(void *native_ctx, const p_vkd3d_swapchain_t *sc) {
    return native_swapchain_get_current_index(native_ctx, sc);
}

int bs_vkd3d_native_sc_present_raw(void *native_ctx, p_vkd3d_swapchain_t *sc,
                                   uint32_t sync_interval, uint32_t flags) {
    return native_swapchain_present(native_ctx, sc, sync_interval, flags);
}

int bs_vkd3d_native_sc_resize_raw(void *native_ctx, p_vkd3d_swapchain_t *sc, uint32_t width,
                                  uint32_t height, uint32_t buffer_count, uint32_t dxgi_format) {
    return native_swapchain_resize(native_ctx, sc, width, height, buffer_count, dxgi_format);
}

uint32_t bs_vkd3d_native_get_vk_api_version(void *native_ctx) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)native_ctx;
    if (!st) return 0u;
    pthread_mutex_lock(&st->lock);
    uint32_t ver = st->bound ? st->env.vk_api_version : 0u;
    pthread_mutex_unlock(&st->lock);
    return ver;
}

static void native_shutdown(void *vctx) {
    bs_vkd3d_native_state_t *st = (bs_vkd3d_native_state_t *)vctx;
    native_unbind_vk_env(vctx);
    if (!st) return;
    pthread_mutex_lock(&st->lock);
    bs_vkd3d_rpc_t *rpc = st->rpc;
    st->rpc = NULL;
    pthread_mutex_unlock(&st->lock);
    if (rpc) bs_vkd3d_rpc_destroy(rpc);
}

static const p_vkd3d_backend_v1_t kNativeBackend = {
    .size                        = (uint32_t)sizeof(p_vkd3d_backend_v1_t),
    .abi_version                 = P_VKD3D_ABI_V1,
    .ctx                         = &g_native,
    .bind_vk_env                 = native_bind_vk_env,
    .unbind_vk_env               = native_unbind_vk_env,
    .get_proc_addr               = native_get_proc_addr,
    .create_d3d12_device         = native_create_d3d12_device,
    .shutdown                    = native_shutdown,
    .create_swapchain            = native_create_swapchain,
    .destroy_swapchain           = native_destroy_swapchain,
    .swapchain_get_backbuffer    = native_swapchain_get_backbuffer,
    .swapchain_get_current_index = native_swapchain_get_current_index,
    .swapchain_present           = native_swapchain_present,
    .swapchain_resize            = native_swapchain_resize,
    .set_temper                  = native_set_temper,
    .get_wine_ops                = native_get_wine_ops,
};

BS_VKD3D_NATIVE_EXPORT const p_vkd3d_backend_v1_t *bs_vkd3d_native_get_backend_v1(void) {
    return &kNativeBackend;
}

/*
 * Blacksmith/patrons/patron_vkd3d/include/p_vkd3d_contract.h
 * Sealed Pure-C23 Public ABI for VKD3D-Proton Translation Patron ("vkd3d.v1", ID 97).
 *
 * Wraps quarantined external vkd3d-proton runtimes over "vk.v1"'s borrowed Khronos
 * Vulkan 1.4 dispatch bridge without double-booting Shopkeep, Core, or Window.
 * Publishes upgradeable capability "driver.d3d12" at BS_CAP_PRIO_BUILTIN so a
 * future direct-to-Forge C23 D3D12 Patron overrides cleanly via Forge priority.
 *
 * ZERO Metal, Objective-C, Swift, C++, Vulkan SDK, Win32, COM, or Wine headers.
 * ZERO static inline functions; ZERO mutable globals.
 */
#ifndef P_VKD3D_CONTRACT_H
#define P_VKD3D_CONTRACT_H

#include "bs_forge_services_contract.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P_VKD3D_PATRON_ID          97u
#define P_VKD3D_SERVICE_NAME       "vkd3d.v1"
#define P_VKD3D_CAP_D3D12          "driver.d3d12"
#define P_VKD3D_GUEST_RPC_CAP      "guest.rpc.d3d12"
#define P_VKD3D_ABI_V1             1u
#define P_VKD3D_NATIVE_BACKEND_SYM "bs_vkd3d_native_get_backend_v1"

struct bs_temper_profile;

enum p_vkd3d_status_code {
    P_VKD3D_OK             =  0,
    P_VKD3D_ERR_INVALID    = -90,
    P_VKD3D_ERR_NO_VK      = -91,
    P_VKD3D_ERR_NO_RUNTIME = -92,
    P_VKD3D_ERR_VK_FAIL    = -93,
    P_VKD3D_ERR_STATE      = -94,
    P_VKD3D_ERR_NOMEM      = -95,
    P_VKD3D_ERR_FAILED     = -96,
};

enum p_vkd3d_ext_bits {
    P_VKD3D_EXT_DESC_INDEXING    = (1u << 0), /* VkPhysicalDeviceVulkan12Features descriptorIndexing + runtimeDescriptorArray + mirrorClamp */
    P_VKD3D_EXT_UAB_1M           = (1u << 1), /* max*UpdateAfterBind* >= 1,000,000 (vkd3d-proton hard requirement) */
    P_VKD3D_EXT_ROBUSTNESS2      = (1u << 2), /* robustBufferAccess2 + nullDescriptor */
    P_VKD3D_EXT_PUSH_DESCRIPTOR  = (1u << 3), /* VK_KHR_push_descriptor advertised */
    P_VKD3D_EXT_TIMELINE_SEM     = (1u << 4), /* timelineSemaphore */
    P_VKD3D_EXT_BDA              = (1u << 5), /* bufferDeviceAddress */
    P_VKD3D_EXT_MUTABLE_DESC     = (1u << 6), /* VK_EXT_mutable_descriptor_type (recommended) */
    P_VKD3D_EXT_IMAGE_MIN_LOD    = (1u << 7), /* VK_EXT_image_view_min_lod (optional) */
    P_VKD3D_EXT_BASELINE_CURRENT = 0x7Fu,     /* All required vkd3d-proton bits + VK_EXT_mutable_descriptor_type */
    P_VKD3D_EXT_ALL_REQUIRED     = 0x3Fu,     /* Hard vkd3d-proton init bits (0..5) */
};

/* Pure-C23 Vulkan proc signature (C-ABI identical to PFN_vkVoidFunction). */
typedef void (*p_vkd3d_proc_fn_t)(void);
typedef p_vkd3d_proc_fn_t (*p_vkd3d_gipa_fn_t)(void *vk_instance, const char *name);

/* Borrowed Khronos Vulkan 1.4 handoff for quarantined vkd3d-proton backends. */
typedef struct p_vkd3d_vk_env_v1 {
    uint32_t           size;
    uint32_t           abi_version; /* P_VKD3D_ABI_V1 */
    void              *bridge_ctx;
    void              *vk_instance;
    void              *vk_surface;
    p_vkd3d_gipa_fn_t  get_instance_proc_addr;
    int              (*create_borrowed_instance)(void *bridge_ctx,
                                                 const void *vk_create_info_or_null,
                                                 void **out_vk_instance);
    int              (*create_host_surface)(void *bridge_ctx,
                                            void *vk_instance,
                                            void **out_vk_surface);
    const char *const *enabled_extensions;
    uint32_t           enabled_extension_count;
    uint32_t           vk_api_version;
    uint32_t           vkd3d_ext_mask; /* P_VKD3D_EXT_* bitmask */
    uint32_t           vk_max_uab_descs;
} p_vkd3d_vk_env_v1_t;

/* Pure-C23 D3D12 device creation descriptor (zero Win32/COM headers). */
typedef struct p_vkd3d_d3d12_desc {
    uint32_t size;
    uint32_t min_feature_level; /* D3D_FEATURE_LEVEL (default 0xB000 = 11_0) */
    void    *adapter_or_null;   /* IUnknown * / IDXGIAdapter * */
} p_vkd3d_d3d12_desc_t;

/* Opaque D3D12 swapchain handle owned by the active vkd3d backend. */
typedef struct p_vkd3d_swapchain p_vkd3d_swapchain_t;

/* Pure-C23 D3D12 swapchain creation descriptor (zero DXGI/Vulkan headers). */
typedef struct p_vkd3d_swapchain_desc {
    uint32_t size;
    uint32_t width;
    uint32_t height;
    uint32_t buffer_count;  /* 2..16, default 3 */
    uint32_t dxgi_format;   /* DXGI_FORMAT, default 87 (B8G8R8A8_UNORM) */
    uint32_t flags;         /* DXGI_SWAP_CHAIN_FLAG_* */
    void    *command_queue; /* ID3D12CommandQueue * */
} p_vkd3d_swapchain_desc_t;

/* Read-only status & telemetry snapshot for "vkd3d.v1". */
typedef struct p_vkd3d_status {
    uint32_t vk_bridge_ready;
    uint32_t vk_session_active;
    uint32_t vk_api_version;
    uint32_t vk_vkd3d_ext_mask; /* P_VKD3D_EXT_* bitmask */
    uint32_t vk_max_uab_descs;  /* Min probed UpdateAfterBind non-UBO descriptor limit */
    uint32_t backend_loaded;
    uint32_t active_devices;
    uint32_t sessions_opened;
    char     vk_device_name[128];
} p_vkd3d_status_t;

/* DIP backend vtable exported by quarantined external libvkd3d_native or injected in tests. */
typedef struct p_vkd3d_backend_v1 {
    uint32_t size;
    uint32_t abi_version; /* P_VKD3D_ABI_V1 */
    void    *ctx;

    int      (*bind_vk_env)(void *ctx, const p_vkd3d_vk_env_v1_t *env);
    void     (*unbind_vk_env)(void *ctx);
    void    *(*get_proc_addr)(void *ctx, const char *sym_name);
    int      (*create_d3d12_device)(void *ctx, const p_vkd3d_d3d12_desc_t *desc,
                                    const void *riid, void **out_device);
    void     (*shutdown)(void *ctx);
    int      (*create_swapchain)(void *ctx, const p_vkd3d_swapchain_desc_t *desc,
                                 p_vkd3d_swapchain_t **out_sc);
    void     (*destroy_swapchain)(void *ctx, p_vkd3d_swapchain_t *sc);
    int      (*swapchain_get_backbuffer)(void *ctx, p_vkd3d_swapchain_t *sc, uint32_t index,
                                         const void *riid, void **out_resource);
    uint32_t (*swapchain_get_current_index)(void *ctx, const p_vkd3d_swapchain_t *sc);
    int      (*swapchain_present)(void *ctx, p_vkd3d_swapchain_t *sc,
                                  uint32_t sync_interval, uint32_t flags);
    int      (*swapchain_resize)(void *ctx, p_vkd3d_swapchain_t *sc, uint32_t width, uint32_t height,
                                 uint32_t buffer_count, uint32_t dxgi_format);
    /* Optional v1 extension fields (checked via size + non-NULL): */
    void     (*set_temper)(void *ctx, const struct bs_temper_profile *profile);
    int      (*get_wine_ops)(void *ctx, void *out_ops, uint32_t ops_size, void **out_user_ctx);
} p_vkd3d_backend_v1_t;

typedef const p_vkd3d_backend_v1_t *(*p_vkd3d_get_native_backend_fn_t)(void);

/* Published "vkd3d.v1" service table. */
typedef struct p_vkd3d_service_v1 {
    uint32_t size;
    uint32_t abi_version; /* P_VKD3D_ABI_V1 */
    void    *ctx;

    int      (*get_status)(const void *ctx, p_vkd3d_status_t *out);
    int      (*acquire_vk_env)(void *ctx, p_vkd3d_vk_env_v1_t *out);
    int      (*release_vk_env)(void *ctx);
    void    *(*get_proc_addr)(void *ctx, const char *sym_name);
    int      (*create_d3d12_device)(void *ctx, const p_vkd3d_d3d12_desc_t *desc,
                                    const void *riid, void **out_device);
    int      (*set_backend)(void *ctx, const p_vkd3d_backend_v1_t *backend_or_null);
    int      (*set_runtime_dir)(void *ctx, const char *dir_path_or_null);
    int      (*create_swapchain)(void *ctx, const p_vkd3d_swapchain_desc_t *desc,
                                 p_vkd3d_swapchain_t **out_sc);
    void     (*destroy_swapchain)(void *ctx, p_vkd3d_swapchain_t *sc);
    int      (*swapchain_get_backbuffer)(void *ctx, p_vkd3d_swapchain_t *sc, uint32_t index,
                                         const void *riid, void **out_resource);
    uint32_t (*swapchain_get_current_index)(void *ctx, const p_vkd3d_swapchain_t *sc);
    int      (*swapchain_present)(void *ctx, p_vkd3d_swapchain_t *sc,
                                  uint32_t sync_interval, uint32_t flags);
    int      (*swapchain_resize)(void *ctx, p_vkd3d_swapchain_t *sc, uint32_t width, uint32_t height,
                                 uint32_t buffer_count, uint32_t dxgi_format);
} p_vkd3d_service_v1_t;

/* Tier-1 Forge Patron entry point. */
const bs_forge_services_contract_v1_t *p_vkd3d_get_contract_v1(void);

#ifdef __cplusplus
}
#endif

#endif /* P_VKD3D_CONTRACT_H */

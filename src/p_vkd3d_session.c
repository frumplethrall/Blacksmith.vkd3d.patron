/*
 * Blacksmith/patrons/patron_vkd3d/src/p_vkd3d_session.c
 * Opaque borrowed Khronos Vulkan 1.4 session module for patron_vkd3d.
 *
 * Uses private, _Static_assert-verified Khronos Vulkan 1.4 C ABI PODs so
 * p_vkd3d.dylib has zero compile-time dependency on external Vulkan SDK headers.
 * ZERO Apple frameworks, ZERO mutable globals, 100% Bellows memory & locks.
 */
#include "p_vkd3d_session.h"

#include "bs_bellows_lock.h"
#include "bs_bellows_mem_ops.h"
#include "bs_nibbler.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Verified Khronos Vulkan 1.4 C ABI constants & POD layouts (arm64 Darwin). */
#define VKD3D_VK_SUCCESS                         0
#define VKD3D_VK_API_1_3                         0x00403000u
#define VKD3D_VK_STYPE_APP_INFO                  0u
#define VKD3D_VK_STYPE_INSTANCE_CREATE_INFO      1u
#define VKD3D_VK_STYPE_V12_FEATS                 51u
#define VKD3D_VK_STYPE_V12_PROPS                 52u
#define VKD3D_VK_STYPE_PHYS_DEV_FEATURES_2       1000059000u
#define VKD3D_VK_STYPE_PHYS_DEV_PROPS_2          1000059001u
#define VKD3D_VK_STYPE_ROBUSTNESS_2_FEAT         1000286000u
#define VKD3D_VK_STYPE_MUTABLE_DESC_FEAT         1000351000u
#define VKD3D_VK_STYPE_IMAGE_MIN_LOD_FEAT        1000391000u
#define VKD3D_UAB_REQUIRED_MIN                   1000000u

typedef struct vkd3d_vk_app_info {
    uint32_t    sType;
    uint32_t    pad0_;
    const void *pNext;
    const char *pApplicationName;
    uint32_t    applicationVersion;
    uint32_t    pad1_;
    const char *pEngineName;
    uint32_t    engineVersion;
    uint32_t    apiVersion;
} vkd3d_vk_app_info_t;

typedef struct vkd3d_vk_inst_ci {
    uint32_t                   sType;
    uint32_t                   pad0_;
    const void                *pNext;
    uint32_t                   flags;
    uint32_t                   pad1_;
    const vkd3d_vk_app_info_t *pApplicationInfo;
    uint32_t                   enabledLayerCount;
    uint32_t                   pad2_;
    const char *const         *ppEnabledLayerNames;
    uint32_t                   enabledExtensionCount;
    uint32_t                   pad3_;
    const char *const         *ppEnabledExtensionNames;
} vkd3d_vk_inst_ci_t;

typedef struct vkd3d_vk_pd_props {
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t deviceType;
    char     deviceName[256];
    uint8_t  tail_pad_[824u - 276u];
} vkd3d_vk_pd_props_t;

typedef struct vkd3d_vk_pd_props2 {
    uint32_t            sType;
    uint32_t            pad0_;
    void               *pNext;
    vkd3d_vk_pd_props_t properties;
} vkd3d_vk_pd_props2_t;

typedef struct vkd3d_vk_v12_props {
    uint32_t sType;
    uint32_t pad0_;
    void    *pNext;
    uint8_t  pre_uab_[604u - 16u];
    uint32_t maxUpdateAfterBindDescriptorsInAllPools;
    uint8_t  mid_uab_[664u - 608u];
    uint32_t maxDescriptorSetUpdateAfterBindSamplers;
    uint32_t maxDescriptorSetUpdateAfterBindUniformBuffers;
    uint32_t maxDescriptorSetUpdateAfterBindUniformBuffersDynamic;
    uint32_t maxDescriptorSetUpdateAfterBindStorageBuffers;
    uint32_t maxDescriptorSetUpdateAfterBindStorageBuffersDynamic;
    uint32_t maxDescriptorSetUpdateAfterBindSampledImages;
    uint32_t maxDescriptorSetUpdateAfterBindStorageImages;
    uint8_t  tail_pad_[736u - 692u];
} vkd3d_vk_v12_props_t;

typedef struct vkd3d_vk_pd_features2 {
    uint32_t sType;
    uint32_t pad0_;
    void    *pNext;
    uint32_t features[55];
    uint32_t pad1_;
} vkd3d_vk_pd_features2_t;

typedef struct vkd3d_vk_v12_feats {
    uint32_t sType;
    uint32_t pad0_;
    void    *pNext;
    uint32_t samplerMirrorClampToEdge;
    uint8_t  mid0_[52u - 20u];
    uint32_t descriptorIndexing;
    uint8_t  mid1_[132u - 56u];
    uint32_t runtimeDescriptorArray;
    uint8_t  mid2_[164u - 136u];
    uint32_t timelineSemaphore;
    uint32_t bufferDeviceAddress;
    uint8_t  tail_pad_[208u - 172u];
} vkd3d_vk_v12_feats_t;

typedef struct vkd3d_vk_rob2_feat {
    uint32_t sType;
    uint32_t pad0_;
    void    *pNext;
    uint32_t robustBufferAccess2;
    uint32_t robustImageAccess2;
    uint32_t nullDescriptor;
    uint32_t pad1_;
} vkd3d_vk_rob2_feat_t;

typedef struct vkd3d_vk_bool1_feat {
    uint32_t sType;
    uint32_t pad0_;
    void    *pNext;
    uint32_t enabled;
    uint32_t pad1_;
} vkd3d_vk_bool1_feat_t;

typedef struct vkd3d_vk_ext_prop {
    char     extensionName[256];
    uint32_t specVersion;
} vkd3d_vk_ext_prop_t;

_Static_assert(sizeof(vkd3d_vk_app_info_t) == 48u, "VkApplicationInfo ABI mismatch");
_Static_assert(sizeof(vkd3d_vk_inst_ci_t) == 64u, "VkInstanceCreateInfo ABI mismatch");
_Static_assert(sizeof(vkd3d_vk_pd_props2_t) == 840u, "VkPhysicalDeviceProperties2 ABI mismatch");
_Static_assert(sizeof(vkd3d_vk_v12_props_t) == 736u, "VkPhysicalDeviceVulkan12Properties ABI mismatch");
_Static_assert(offsetof(vkd3d_vk_v12_props_t, maxUpdateAfterBindDescriptorsInAllPools) == 604u, "uab_all offset");
_Static_assert(offsetof(vkd3d_vk_v12_props_t, maxDescriptorSetUpdateAfterBindSamplers) == 664u, "uab_smp offset");
_Static_assert(offsetof(vkd3d_vk_v12_props_t, maxDescriptorSetUpdateAfterBindStorageBuffers) == 676u, "uab_ssbo offset");
_Static_assert(offsetof(vkd3d_vk_v12_props_t, maxDescriptorSetUpdateAfterBindSampledImages) == 684u, "uab_simg offset");
_Static_assert(offsetof(vkd3d_vk_v12_props_t, maxDescriptorSetUpdateAfterBindStorageImages) == 688u, "uab_stimg offset");
_Static_assert(sizeof(vkd3d_vk_pd_features2_t) == 240u, "VkPhysicalDeviceFeatures2 ABI mismatch");
_Static_assert(sizeof(vkd3d_vk_v12_feats_t) == 208u, "VkPhysicalDeviceVulkan12Features ABI mismatch");
_Static_assert(offsetof(vkd3d_vk_v12_feats_t, samplerMirrorClampToEdge) == 16u, "mirror offset");
_Static_assert(offsetof(vkd3d_vk_v12_feats_t, descriptorIndexing) == 52u, "di offset");
_Static_assert(offsetof(vkd3d_vk_v12_feats_t, runtimeDescriptorArray) == 132u, "rt_arr offset");
_Static_assert(offsetof(vkd3d_vk_v12_feats_t, timelineSemaphore) == 164u, "ts offset");
_Static_assert(offsetof(vkd3d_vk_v12_feats_t, bufferDeviceAddress) == 168u, "bda offset");
_Static_assert(sizeof(vkd3d_vk_rob2_feat_t) == 32u, "VkPhysicalDeviceRobustness2FeaturesEXT mismatch");
_Static_assert(sizeof(vkd3d_vk_bool1_feat_t) == 24u, "VkPhysicalDeviceBool1FeaturesEXT mismatch");
_Static_assert(sizeof(vkd3d_vk_ext_prop_t) == 260u, "VkExtensionProperties ABI mismatch");

typedef void (*vkd3d_pfn_destroy_inst_t)(void *inst, const void *alloc);
typedef void (*vkd3d_pfn_destroy_surf_t)(void *inst, void *surf, const void *alloc);
typedef int  (*vkd3d_pfn_enum_phys_t)(void *inst, uint32_t *count, void **pds);
typedef void (*vkd3d_pfn_get_props2_t)(void *pd, vkd3d_vk_pd_props2_t *p2);
typedef void (*vkd3d_pfn_get_feats2_t)(void *pd, vkd3d_vk_pd_features2_t *f2);
typedef int  (*vkd3d_pfn_enum_dev_exts_t)(void *pd, const char *layer, uint32_t *count,
                                          vkd3d_vk_ext_prop_t *props);

static const char *const kVkd3dInstExts[1] = { "VK_KHR_surface" };

struct p_vkd3d_session {
    struct bs_nibbler       *nibbler;
    bs_lock_t                lock;
    const p_vk_service_v1_t *bound_vk;
    p_vk_khronos_bridge_v1_t bridge;
    void                    *vk_instance;
    void                    *vk_surface;
    uint32_t                 ref_count;
    uint32_t                 sessions_opened;
    uint32_t                 probed_once;
    uint32_t                 vk_api_version;
    uint32_t                 vkd3d_ext_mask;
    uint32_t                 vk_max_uab_descs;
    char                     vk_device_name[128];
};

static int sess_bridge_valid(const p_vk_khronos_bridge_v1_t *b) {
    return (b && b->size >= (uint32_t)sizeof(*b) &&
            b->abi_version == P_VK_KHRONOS_BRIDGE_ABI_V1 &&
            b->get_instance_proc_addr && b->create_borrowed_instance &&
            b->create_host_surface && b->bridge_ctx) ? 1 : 0;
}

static void sess_copy_cstr(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= dst_cap) n = dst_cap - 1u;
    if (n > 0u) (void)bs_mem_copy(NULL, dst, dst_cap, src, n);
    dst[n] = '\0';
}

static uint32_t sess_min_u32(uint32_t a, uint32_t b) { return (a < b) ? a : b; }

static uint32_t sess_probe_dev_exts(const p_vk_khronos_bridge_v1_t *b, void *inst, void *pd) {
    vkd3d_pfn_enum_dev_exts_t enum_exts =
        (vkd3d_pfn_enum_dev_exts_t)b->get_instance_proc_addr(inst, "vkEnumerateDeviceExtensionProperties");
    if (!enum_exts) return 0u;
    uint32_t cnt = 0u;
    if (enum_exts(pd, NULL, &cnt, NULL) != VKD3D_VK_SUCCESS || cnt == 0u) return 0u;
    if (cnt > 512u) cnt = 512u;
    vkd3d_vk_ext_prop_t *exts = (vkd3d_vk_ext_prop_t *)bs_mem_host_calloc(NULL, cnt, sizeof(*exts));
    if (!exts) return 0u;
    uint32_t mask = 0u;
    if (enum_exts(pd, NULL, &cnt, exts) == VKD3D_VK_SUCCESS) {
        for (uint32_t i = 0u; i < cnt; i++) {
            if (strcmp(exts[i].extensionName, "VK_KHR_push_descriptor") == 0) {
                mask |= P_VKD3D_EXT_PUSH_DESCRIPTOR;
            } else if (strcmp(exts[i].extensionName, "VK_EXT_mutable_descriptor_type") == 0) {
                mask |= P_VKD3D_EXT_MUTABLE_DESC;
            } else if (strcmp(exts[i].extensionName, "VK_EXT_image_view_min_lod") == 0) {
                mask |= P_VKD3D_EXT_IMAGE_MIN_LOD;
            }
        }
    }
    bs_mem_host_free(NULL, exts);
    return mask;
}

static void sess_probe_vk_instance(const p_vk_khronos_bridge_v1_t *b, void *inst,
                                   uint32_t *out_api, uint32_t *out_mask, uint32_t *out_uab,
                                   char *out_name, size_t out_name_cap) {
    *out_api  = 0u;
    *out_mask = 0u;
    *out_uab  = 0u;
    if (out_name && out_name_cap > 0u) out_name[0] = '\0';
    if (!b || !b->get_instance_proc_addr || !inst) return;

    vkd3d_pfn_enum_phys_t  enum_phys  = (vkd3d_pfn_enum_phys_t)b->get_instance_proc_addr(inst, "vkEnumeratePhysicalDevices");
    vkd3d_pfn_get_props2_t get_props2 = (vkd3d_pfn_get_props2_t)b->get_instance_proc_addr(inst, "vkGetPhysicalDeviceProperties2");
    vkd3d_pfn_get_feats2_t get_feats2 = (vkd3d_pfn_get_feats2_t)b->get_instance_proc_addr(inst, "vkGetPhysicalDeviceFeatures2");
    if (!enum_phys || !get_props2 || !get_feats2) return;

    uint32_t cnt = 1u;
    void *pd = NULL;
    if (enum_phys(inst, &cnt, &pd) != VKD3D_VK_SUCCESS || cnt == 0u || !pd) return;

    vkd3d_vk_v12_props_t p12;
    vkd3d_vk_pd_props2_t p2;
    (void)bs_mem_zero(NULL, &p12, sizeof(p12));
    (void)bs_mem_zero(NULL, &p2, sizeof(p2));
    p12.sType = VKD3D_VK_STYPE_V12_PROPS;
    p2.sType  = VKD3D_VK_STYPE_PHYS_DEV_PROPS_2;
    p2.pNext  = &p12;
    get_props2(pd, &p2);
    *out_api = p2.properties.apiVersion;
    sess_copy_cstr(out_name, out_name_cap, p2.properties.deviceName);

    uint32_t min_uab = p12.maxUpdateAfterBindDescriptorsInAllPools;
    min_uab = sess_min_u32(min_uab, p12.maxDescriptorSetUpdateAfterBindSamplers);
    min_uab = sess_min_u32(min_uab, p12.maxDescriptorSetUpdateAfterBindStorageBuffers);
    min_uab = sess_min_u32(min_uab, p12.maxDescriptorSetUpdateAfterBindSampledImages);
    min_uab = sess_min_u32(min_uab, p12.maxDescriptorSetUpdateAfterBindStorageImages);
    *out_uab = min_uab;

    vkd3d_vk_bool1_feat_t minlod, mutdesc;
    vkd3d_vk_rob2_feat_t  rob2;
    vkd3d_vk_v12_feats_t  f12;
    vkd3d_vk_pd_features2_t f2;
    (void)bs_mem_zero(NULL, &minlod, sizeof(minlod));
    (void)bs_mem_zero(NULL, &mutdesc, sizeof(mutdesc));
    (void)bs_mem_zero(NULL, &rob2, sizeof(rob2));
    (void)bs_mem_zero(NULL, &f12, sizeof(f12));
    (void)bs_mem_zero(NULL, &f2, sizeof(f2));
    minlod.sType  = VKD3D_VK_STYPE_IMAGE_MIN_LOD_FEAT;
    mutdesc.sType = VKD3D_VK_STYPE_MUTABLE_DESC_FEAT;
    mutdesc.pNext = &minlod;
    rob2.sType    = VKD3D_VK_STYPE_ROBUSTNESS_2_FEAT;
    rob2.pNext    = &mutdesc;
    f12.sType     = VKD3D_VK_STYPE_V12_FEATS;
    f12.pNext     = &rob2;
    f2.sType      = VKD3D_VK_STYPE_PHYS_DEV_FEATURES_2;
    f2.pNext      = &f12;
    get_feats2(pd, &f2);

    uint32_t dev_ext_bits = sess_probe_dev_exts(b, inst, pd);
    uint32_t mask = (dev_ext_bits & P_VKD3D_EXT_PUSH_DESCRIPTOR);
    if (f12.descriptorIndexing && f12.runtimeDescriptorArray && f12.samplerMirrorClampToEdge) {
        mask |= P_VKD3D_EXT_DESC_INDEXING;
    }
    if (min_uab >= VKD3D_UAB_REQUIRED_MIN)                mask |= P_VKD3D_EXT_UAB_1M;
    if (rob2.robustBufferAccess2 && rob2.nullDescriptor)  mask |= P_VKD3D_EXT_ROBUSTNESS2;
    if (f12.timelineSemaphore)                            mask |= P_VKD3D_EXT_TIMELINE_SEM;
    if (f12.bufferDeviceAddress)                          mask |= P_VKD3D_EXT_BDA;
    if ((dev_ext_bits & P_VKD3D_EXT_MUTABLE_DESC) && mutdesc.enabled) {
        mask |= P_VKD3D_EXT_MUTABLE_DESC;
    }
    if ((dev_ext_bits & P_VKD3D_EXT_IMAGE_MIN_LOD) && minlod.enabled) {
        mask |= P_VKD3D_EXT_IMAGE_MIN_LOD;
    }
    *out_mask = mask;
}

static void sess_destroy_vk_handles(const p_vk_khronos_bridge_v1_t *b, void *inst, void *surf) {
    if (!b || !b->get_instance_proc_addr || !inst) return;
    if (surf) {
        vkd3d_pfn_destroy_surf_t ds =
            (vkd3d_pfn_destroy_surf_t)b->get_instance_proc_addr(inst, "vkDestroySurfaceKHR");
        if (ds) ds(inst, surf, NULL);
    }
    vkd3d_pfn_destroy_inst_t di =
        (vkd3d_pfn_destroy_inst_t)b->get_instance_proc_addr(inst, "vkDestroyInstance");
    if (di) di(inst, NULL);
}

static void sess_fill_env_locked(const p_vkd3d_session_t *s, p_vkd3d_vk_env_v1_t *out) {
    (void)bs_mem_zero(NULL, out, sizeof(*out));
    out->size                     = (uint32_t)sizeof(*out);
    out->abi_version              = P_VKD3D_ABI_V1;
    out->bridge_ctx               = s->bridge.bridge_ctx;
    out->vk_instance              = s->vk_instance;
    out->vk_surface               = s->vk_surface;
    out->get_instance_proc_addr   = s->bridge.get_instance_proc_addr;
    out->create_borrowed_instance = s->bridge.create_borrowed_instance;
    out->create_host_surface      = s->bridge.create_host_surface;
    out->enabled_extensions       = kVkd3dInstExts;
    out->enabled_extension_count  = 1u;
    out->vk_api_version           = s->vk_api_version;
    out->vkd3d_ext_mask           = s->vkd3d_ext_mask;
    out->vk_max_uab_descs         = s->vk_max_uab_descs;
}

p_vkd3d_session_t *p_vkd3d_session_create(struct bs_nibbler *nibbler) {
    p_vkd3d_session_t *s = (p_vkd3d_session_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*s));
    if (!s) return NULL;
    s->nibbler = nibbler;
    s->lock    = (bs_lock_t)BS_LOCK_INIT;
    return s;
}

void p_vkd3d_session_force_close(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null) {
    if (!s) return;
    bs_lock_lock(&s->lock);
    p_vk_khronos_bridge_v1_t b = s->bridge;
    const p_vk_service_v1_t *bvk = s->bound_vk;
    void *inst = s->vk_instance;
    void *surf = s->vk_surface;
    s->vk_instance = NULL;
    s->vk_surface  = NULL;
    s->ref_count   = 0u;
    s->bound_vk    = NULL;
    (void)bs_mem_zero(NULL, &s->bridge, sizeof(s->bridge));
    bs_lock_unlock(&s->lock);

    if (inst && bvk && live_vk_or_null == bvk) {
        sess_destroy_vk_handles(&b, inst, surf);
    }
}

void p_vkd3d_session_destroy(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null) {
    if (!s) return;
    p_vkd3d_session_force_close(s, live_vk_or_null);
    bs_mem_host_free(NULL, s);
}

int p_vkd3d_session_acquire(p_vkd3d_session_t *s, const p_vk_service_v1_t *vk_svc,
                            p_vkd3d_vk_env_v1_t *out_env) {
    if (!s || !out_env) return P_VKD3D_ERR_INVALID;
    if (!vk_svc || !vk_svc->get_khronos_bridge) return P_VKD3D_ERR_NO_VK;

    bs_lock_lock(&s->lock);
    if (s->vk_instance && s->bound_vk == vk_svc) {
        s->ref_count++;
        sess_fill_env_locked(s, out_env);
        bs_lock_unlock(&s->lock);
        return P_VKD3D_OK;
    }
    bs_lock_unlock(&s->lock);

    p_vk_khronos_bridge_v1_t b;
    (void)bs_mem_zero(NULL, &b, sizeof(b));
    int brc = vk_svc->get_khronos_bridge(vk_svc->ctx, &b);
    if (brc != BS_FORGE_OK || !sess_bridge_valid(&b)) {
        bs_nibbler_fault(s->nibbler, "patron.vkd3d", BS_NIB_LEVEL_WARN, "vk_bridge_unavailable",
                         __func__, (uint32_t)brc, 0u, BS_NIB_FMT_I32, "rc", (uint32_t)brc);
        return P_VKD3D_ERR_NO_VK;
    }

    vkd3d_vk_app_info_t app;
    vkd3d_vk_inst_ci_t ici;
    (void)bs_mem_zero(NULL, &app, sizeof(app));
    (void)bs_mem_zero(NULL, &ici, sizeof(ici));
    app.sType                   = VKD3D_VK_STYPE_APP_INFO;
    app.pApplicationName        = "BlacksmithVKD3D";
    app.pEngineName             = "patron_vkd3d";
    app.apiVersion              = VKD3D_VK_API_1_3;
    ici.sType                   = VKD3D_VK_STYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo        = &app;
    ici.enabledExtensionCount   = 1u;
    ici.ppEnabledExtensionNames = kVkd3dInstExts;

    void *inst = NULL;
    int irc = b.create_borrowed_instance(b.bridge_ctx, &ici, &inst);
    if (irc != VKD3D_VK_SUCCESS || !inst) {
        bs_nibbler_fault(s->nibbler, "patron.vkd3d", BS_NIB_LEVEL_ERROR, "vk_instance_fail",
                         __func__, (uint32_t)irc, 0u, BS_NIB_FMT_I32, "vk_rc", (uint32_t)irc);
        return P_VKD3D_ERR_VK_FAIL;
    }

    uint32_t api_ver = 0u, ext_mask = 0u, max_uab = 0u;
    char dev_name[128];
    sess_probe_vk_instance(&b, inst, &api_ver, &ext_mask, &max_uab, dev_name, sizeof(dev_name));

    void *surf = NULL;
    if (b.create_host_surface(b.bridge_ctx, inst, &surf) != VKD3D_VK_SUCCESS) surf = NULL;

    bs_lock_lock(&s->lock);
    if (s->vk_instance && s->bound_vk == vk_svc) {
        s->ref_count++;
        sess_fill_env_locked(s, out_env);
        bs_lock_unlock(&s->lock);
        sess_destroy_vk_handles(&b, inst, surf);
        return P_VKD3D_OK;
    }
    s->bound_vk         = vk_svc;
    s->bridge           = b;
    s->vk_instance      = inst;
    s->vk_surface       = surf;
    s->ref_count        = 1u;
    s->sessions_opened++;
    s->probed_once      = 1u;
    s->vk_api_version   = api_ver;
    s->vkd3d_ext_mask   = ext_mask;
    s->vk_max_uab_descs = max_uab;
    sess_copy_cstr(s->vk_device_name, sizeof(s->vk_device_name), dev_name);
    sess_fill_env_locked(s, out_env);
    bs_lock_unlock(&s->lock);
    return P_VKD3D_OK;
}

int p_vkd3d_session_release(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null) {
    if (!s) return P_VKD3D_ERR_INVALID;
    bs_lock_lock(&s->lock);
    if (s->ref_count == 0u) {
        bs_lock_unlock(&s->lock);
        return P_VKD3D_ERR_STATE;
    }
    s->ref_count--;
    if (s->ref_count > 0u) {
        bs_lock_unlock(&s->lock);
        return P_VKD3D_OK;
    }
    p_vk_khronos_bridge_v1_t b = s->bridge;
    const p_vk_service_v1_t *bvk = s->bound_vk;
    void *inst = s->vk_instance;
    void *surf = s->vk_surface;
    s->vk_instance = NULL;
    s->vk_surface  = NULL;
    s->bound_vk    = NULL;
    (void)bs_mem_zero(NULL, &s->bridge, sizeof(s->bridge));
    bs_lock_unlock(&s->lock);

    if (inst && bvk && live_vk_or_null == bvk) {
        sess_destroy_vk_handles(&b, inst, surf);
    }
    return P_VKD3D_OK;
}

void p_vkd3d_session_fill_status(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null,
                                 p_vkd3d_status_t *out) {
    if (!s || !out) return;
    int need_probe = 0;
    bs_lock_lock(&s->lock);
    if (!s->probed_once && live_vk_or_null && live_vk_or_null->get_khronos_bridge) {
        need_probe = 1;
    }
    bs_lock_unlock(&s->lock);

    if (need_probe) {
        p_vkd3d_vk_env_v1_t tmp;
        if (p_vkd3d_session_acquire(s, live_vk_or_null, &tmp) == P_VKD3D_OK) {
            (void)p_vkd3d_session_release(s, live_vk_or_null);
        }
    }

    bs_lock_lock(&s->lock);
    out->vk_bridge_ready   = (live_vk_or_null && live_vk_or_null->get_khronos_bridge) ? 1u : 0u;
    out->vk_session_active = (s->vk_instance != NULL && s->ref_count > 0u) ? 1u : 0u;
    out->vk_api_version    = s->vk_api_version;
    out->vk_vkd3d_ext_mask = s->vkd3d_ext_mask;
    out->vk_max_uab_descs  = s->vk_max_uab_descs;
    out->sessions_opened   = s->sessions_opened;
    sess_copy_cstr(out->vk_device_name, sizeof(out->vk_device_name), s->vk_device_name);
    bs_lock_unlock(&s->lock);
}

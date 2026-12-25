/*
 * Blacksmith/patrons/patron_vkd3d/src/p_vkd3d_core.c
 * Tier-1 Forge Patron "vkd3d.v1" (ID 97): pure-C23 VKD3D-Proton Patron over "vk.v1".
 *
 * - Lazily resolves "vk.v1" via svc->lookup_service() (zero _p_vk_* symbols,
 *   safe regardless of Patrons/ load order).
 * - Publishes upgradeable "driver.d3d12" capability at BS_CAP_PRIO_BUILTIN.
 * - Unloads external backends and guards borrowed Vulkan teardown against
 *   reverse-order peer shutdown.
 * - ZERO Apple frameworks, ZERO mutable globals, 100% Bellows memory & Nibbler logging.
 */
#include "bs_abi_guest_rpc.h"
#include "bs_abi_patron_services.h"
#include "p_vkd3d_contract.h"
#include "p_vkd3d_loader.h"
#include "p_vkd3d_rpc_pod.h"
#include "p_vkd3d_session.h"
#include "vkd3d_wine_host.h"

#include "bs_bellows_lock.h"
#include "bs_bellows_mem_ops.h"
#include "bs_forge_runtime_contract.h"
#include "bs_forge_temper_contract.h"
#include "bs_forge_window_contract.h"
#include "bs_nibbler.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef P_PATRON_VERSION_STR
#define P_PATRON_VERSION_STR "0.1.1.1"
#endif

#define P_VKD3D_HR_OK          0
#define P_VKD3D_HR_INVALIDARG  ((int32_t)0x80070057u)
#define P_VKD3D_HR_UNSUPPORTED ((int32_t)0x887A0004u)
#define P_VKD3D_VK_API_1_3     0x00403000u

enum {
    P_VKD3D_RPC_OP_GET_INFO         = 1u,
    P_VKD3D_RPC_OP_SWAPCHAIN_CREATE = 33u,
    P_VKD3D_RPC_OP_SWAPCHAIN_RESIZE = 37u,
};

typedef struct p_vkd3d_ctx {
    bs_forge_services_v1_t    svc;
    bs_nibbler_t             *nibbler;
    bs_lock_t                 lock;
    p_vkd3d_session_t        *session;
    p_vkd3d_loader_t         *loader;
    uint32_t                  loader_holds_env;
    uint32_t                  wine_rpc_ready;
    p_vkd3d_service_v1_t      service;
    bs_guest_rpc_service_v1_t guest_rpc;
    p_vkd3d_wine_rpc_t        probe_rpc;
    p_vkd3d_wine_rpc_t        wine_rpc;
} p_vkd3d_ctx_t;

static void vkd3d_announce_active_patron(const p_vkd3d_ctx_t *c) {
    if (!c) return;
    const bs_forge_window_service_v1_t *win_svc = bs_forge_lookup_window_v1(&c->svc);
    if (win_svc &&
        win_svc->size >= (uint32_t)(offsetof(bs_forge_window_service_v1_t, set_active_patron) +
                                    sizeof(win_svc->set_active_patron)) &&
        win_svc->set_active_patron) {
        win_svc->set_active_patron(win_svc->ctx, "vkd3d", P_PATRON_VERSION_STR);
    }
}

static const p_vk_service_v1_t *vkd3d_lookup_vk(const p_vkd3d_ctx_t *c) {
    if (!c || !c->svc.lookup_service) return NULL;
    const p_vk_service_v1_t *vk =
        (const p_vk_service_v1_t *)c->svc.lookup_service(c->svc.host_ctx, P_VK_SERVICE_NAME);
    if (!vk || vk->size < (uint32_t)sizeof(p_vk_service_v1_t) || !vk->get_khronos_bridge) {
        return NULL;
    }
    return vk;
}

static int vkd3d_ensure_backend_bound(p_vkd3d_ctx_t *c) {
    if (!c || !c->session || !c->loader) return P_VKD3D_ERR_STATE;
    if (__atomic_load_n(&c->loader_holds_env, __ATOMIC_ACQUIRE) != 0u) return P_VKD3D_OK;

    const p_vk_service_v1_t *vk = vkd3d_lookup_vk(c);
    if (!vk) return P_VKD3D_ERR_NO_VK;

    p_vkd3d_vk_env_v1_t env;
    int arc = p_vkd3d_session_acquire(c->session, vk, &env);
    if (arc != P_VKD3D_OK) return arc;

    int lrc = p_vkd3d_loader_ensure_ready(c->loader, &env);
    if (lrc != P_VKD3D_OK) {
        (void)p_vkd3d_session_release(c->session, vkd3d_lookup_vk(c));
        return lrc;
    }

    bs_lock_lock(&c->lock);
    if (__atomic_load_n(&c->loader_holds_env, __ATOMIC_RELAXED) != 0u) {
        bs_lock_unlock(&c->lock);
        (void)p_vkd3d_session_release(c->session, vkd3d_lookup_vk(c));
    } else {
        __atomic_store_n(&c->loader_holds_env, 1u, __ATOMIC_RELEASE);
        bs_lock_unlock(&c->lock);
    }
    return P_VKD3D_OK;
}

static int vkd3d_ensure_wine_rpc_bound(p_vkd3d_ctx_t *c) {
    if (!c) return P_VKD3D_ERR_STATE;
    if (__atomic_load_n(&c->wine_rpc_ready, __ATOMIC_ACQUIRE) != 0u) return P_VKD3D_OK;

    int brc = vkd3d_ensure_backend_bound(c);
    if (brc != P_VKD3D_OK) return brc;

    p_vkd3d_wine_ops_t ops;
    void *user_ctx = NULL;
    (void)bs_mem_zero(NULL, &ops, sizeof(ops));
    int orc = p_vkd3d_loader_get_wine_ops(c->loader, &ops, (uint32_t)sizeof(ops), &user_ctx);
    if (orc != P_VKD3D_OK) return orc;

    bs_lock_lock(&c->lock);
    if (__atomic_load_n(&c->wine_rpc_ready, __ATOMIC_RELAXED) == 0u) {
        p_vkd3d_wine_init_rpc(&c->wine_rpc, &ops, user_ctx);
        __atomic_store_n(&c->wine_rpc_ready, 1u, __ATOMIC_RELEASE);
    }
    bs_lock_unlock(&c->lock);
    return P_VKD3D_OK;
}

static void vkd3d_release_loader_env(p_vkd3d_ctx_t *c) {
    if (!c) return;
    uint32_t had_env = 0u;
    bs_lock_lock(&c->lock);
    had_env = __atomic_load_n(&c->loader_holds_env, __ATOMIC_RELAXED);
    __atomic_store_n(&c->wine_rpc_ready, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&c->loader_holds_env, 0u, __ATOMIC_RELEASE);
    (void)bs_mem_zero(NULL, &c->wine_rpc, sizeof(c->wine_rpc));
    bs_lock_unlock(&c->lock);
    p_vkd3d_loader_unbind(c->loader);
    if (had_env && c->session) {
        (void)p_vkd3d_session_release(c->session, vkd3d_lookup_vk(c));
    }
}

/* ---- Published "vkd3d.v1" Service Methods ---- */

static int svc_get_status(const void *vctx, p_vkd3d_status_t *out) {
    const p_vkd3d_ctx_t *c = (const p_vkd3d_ctx_t *)vctx;
    if (!c || !out) return P_VKD3D_ERR_INVALID;
    (void)bs_mem_zero(NULL, out, sizeof(*out));
    p_vkd3d_session_fill_status(c->session, vkd3d_lookup_vk(c), out);
    p_vkd3d_loader_fill_status(c->loader, out);
    return P_VKD3D_OK;
}

static int svc_acquire_vk_env(void *vctx, p_vkd3d_vk_env_v1_t *out) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !out) return P_VKD3D_ERR_INVALID;
    return p_vkd3d_session_acquire(c->session, vkd3d_lookup_vk(c), out);
}

static int svc_release_vk_env(void *vctx) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c) return P_VKD3D_ERR_INVALID;
    return p_vkd3d_session_release(c->session, vkd3d_lookup_vk(c));
}

static void *svc_get_proc_addr(void *vctx, const char *sym_name) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sym_name || !sym_name[0]) return NULL;
    if (vkd3d_ensure_backend_bound(c) != P_VKD3D_OK) return NULL;
    return p_vkd3d_loader_get_proc_addr(c->loader, sym_name);
}

static int svc_create_d3d12_device(void *vctx, const p_vkd3d_d3d12_desc_t *desc,
                                   const void *riid, void **out_device) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !out_device) return P_VKD3D_ERR_INVALID;
    int brc = vkd3d_ensure_backend_bound(c);
    if (brc != P_VKD3D_OK) return brc;
    return p_vkd3d_loader_create_d3d12_device(c->loader, desc, riid, out_device);
}

static int svc_set_backend(void *vctx, const p_vkd3d_backend_v1_t *backend_or_null) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c) return P_VKD3D_ERR_INVALID;
    vkd3d_release_loader_env(c);
    return p_vkd3d_loader_set_backend(c->loader, backend_or_null);
}

static int svc_set_runtime_dir(void *vctx, const char *dir_path_or_null) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c) return P_VKD3D_ERR_INVALID;
    return p_vkd3d_loader_set_runtime_dir(c->loader, dir_path_or_null);
}

static int svc_create_swapchain(void *vctx, const p_vkd3d_swapchain_desc_t *desc,
                                p_vkd3d_swapchain_t **out_sc) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !out_sc) return P_VKD3D_ERR_INVALID;
    int brc = vkd3d_ensure_backend_bound(c);
    if (brc != P_VKD3D_OK) return brc;
    int rc = p_vkd3d_loader_create_swapchain(c->loader, desc, out_sc);
    if (rc == P_VKD3D_OK) vkd3d_announce_active_patron(c);
    return rc;
}

static void svc_destroy_swapchain(void *vctx, p_vkd3d_swapchain_t *sc) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sc) return;
    p_vkd3d_loader_destroy_swapchain(c->loader, sc);
}

static int svc_swapchain_get_backbuffer(void *vctx, p_vkd3d_swapchain_t *sc, uint32_t index,
                                        const void *riid, void **out_resource) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sc || !out_resource) return P_VKD3D_ERR_INVALID;
    return p_vkd3d_loader_swapchain_get_backbuffer(c->loader, sc, index, riid, out_resource);
}

static uint32_t svc_swapchain_get_current_index(void *vctx, const p_vkd3d_swapchain_t *sc) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sc) return 0u;
    return p_vkd3d_loader_swapchain_get_current_index(c->loader, sc);
}

static int svc_swapchain_present(void *vctx, p_vkd3d_swapchain_t *sc,
                                 uint32_t sync_interval, uint32_t flags) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sc) return P_VKD3D_ERR_INVALID;
    return p_vkd3d_loader_swapchain_present(c->loader, sc, sync_interval, flags);
}

static int svc_swapchain_resize(void *vctx, p_vkd3d_swapchain_t *sc, uint32_t width, uint32_t height,
                                uint32_t buffer_count, uint32_t dxgi_format) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !sc) return P_VKD3D_ERR_INVALID;
    int rc = p_vkd3d_loader_swapchain_resize(c->loader, sc, width, height, buffer_count, dxgi_format);
    if (rc == P_VKD3D_OK) vkd3d_announce_active_patron(c);
    return rc;
}

/* ---- Lightweight Guest Probe Handler (Zero Native dlopen / Persistent VkInstance) ---- */

static size_t vkd3d_append_cstr(char *dst, size_t pos, size_t cap, const char *src) {
    if (!dst || cap == 0u || !src) return pos;
    while (*src != '\0' && pos + 1u < cap) {
        dst[pos++] = *src++;
    }
    dst[pos] = '\0';
    return pos;
}

static int core_op_get_info(void *vctx, void *info_buf, uint32_t info_cap, int32_t *out_ret) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !out_ret) return BS_FORGE_ERR_INVALID;
    if (!info_buf || info_cap < (uint32_t)sizeof(p_vkd3d_rpc_info_t)) {
        *out_ret = P_VKD3D_HR_INVALIDARG;
        return BS_FORGE_OK;
    }

    p_vkd3d_status_t st;
    (void)bs_mem_zero(NULL, &st, sizeof(st));
    p_vkd3d_session_fill_status(c->session, vkd3d_lookup_vk(c), &st);
    if (!st.vk_bridge_ready || st.vk_api_version < P_VKD3D_VK_API_1_3 ||
        (st.vk_vkd3d_ext_mask & P_VKD3D_EXT_ALL_REQUIRED) != P_VKD3D_EXT_ALL_REQUIRED ||
        !p_vkd3d_loader_has_runtime(c->loader)) {
        (void)bs_mem_zero(NULL, info_buf, sizeof(p_vkd3d_rpc_info_t));
        *out_ret = P_VKD3D_HR_UNSUPPORTED;
        return BS_FORGE_OK;
    }

    p_vkd3d_rpc_info_t info;
    (void)bs_mem_zero(NULL, &info, sizeof(info));
    info.pod_version    = P_VKD3D_RPC_POD_VER;
    info.vk_api_version = st.vk_api_version;

    const bs_forge_temper_service_v1_t *temper = bs_forge_lookup_temper_v1(&c->svc);
    if (temper && temper->profile) {
        const bs_temper_profile_t *tp = temper->profile;
        info.temper_present    = 1u;
        info.temper_overridden = tp->is_overridden;
        info.gpu_family        = tp->apple_gpu_family;
        info.feature_mask      = (uint32_t)(tp->hw_features & 0xFFFFFFFFull);
        info.max_tex_2d        = tp->max_tex_dim_2d;
        info.max_buffer_bytes  = tp->max_buffer_bytes;
        info.unified_mem_bytes = tp->phys_mem_bytes;
        (void)vkd3d_append_cstr(info.chip_name, 0u, sizeof(info.chip_name), tp->chip_name);
        size_t p = vkd3d_append_cstr(info.device_name, 0u, sizeof(info.device_name), "Blacksmith ");
        p = vkd3d_append_cstr(info.device_name, p, sizeof(info.device_name), tp->chip_name);
        p = vkd3d_append_cstr(info.device_name, p, sizeof(info.device_name), " (");
        p = vkd3d_append_cstr(info.device_name, p, sizeof(info.device_name),
                              tp->gpu_arch[0] ? tp->gpu_arch : "Metal 4");
        (void)vkd3d_append_cstr(info.device_name, p, sizeof(info.device_name), ")");
    }
    (void)bs_mem_copy(NULL, info_buf, info_cap, &info, sizeof(info));
    *out_ret = P_VKD3D_HR_OK;
    return BS_FORGE_OK;
}

/* ---- Published "guest.rpc.d3d12" Guest RPC Service (backed by bs-patron-winegen) ---- */

static int guest_rpc_call(void *vctx, uint32_t sub_op, const void *in_buf, uint32_t in_len,
                          void *out_buf, uint32_t out_cap, uint32_t *out_len) {
    if (out_len) *out_len = 0u;
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c) return BS_FORGE_ERR_INVALID;
    if (sub_op == P_VKD3D_RPC_OP_GET_INFO && c->probe_rpc.service.call) {
        return c->probe_rpc.service.call(c->probe_rpc.service.ctx, sub_op,
                                         in_buf, in_len, out_buf, out_cap, out_len);
    }
    if (vkd3d_ensure_wine_rpc_bound(c) != P_VKD3D_OK || !c->wine_rpc.service.call) {
        return BS_FORGE_ERR_NOENT;
    }
    int rc = c->wine_rpc.service.call(c->wine_rpc.service.ctx, sub_op,
                                      in_buf, in_len, out_buf, out_cap, out_len);
    if (rc == BS_FORGE_OK &&
        (sub_op == P_VKD3D_RPC_OP_SWAPCHAIN_CREATE || sub_op == P_VKD3D_RPC_OP_SWAPCHAIN_RESIZE)) {
        vkd3d_announce_active_patron(c);
    }
    return rc;
}

static int guest_rpc_exec_batch(void *vctx, const uint8_t *stream, uint32_t stream_bytes) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !stream || stream_bytes == 0u) return BS_FORGE_ERR_INVALID;
    if (vkd3d_ensure_wine_rpc_bound(c) != P_VKD3D_OK || !c->wine_rpc.service.exec_batch) {
        return BS_FORGE_ERR_NOENT;
    }
    return c->wine_rpc.service.exec_batch(c->wine_rpc.service.ctx, stream, stream_bytes);
}

/* ---- Forge Patron Lifecycle ---- */

static int vkd3d_subsys_on_event(void *vctx, uint32_t kind, const void *body, uint32_t len) {
    (void)body;
    (void)len;
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (c && kind == BS_FORGE_EVENT_SHUTDOWN) {
        vkd3d_release_loader_env(c);
        p_vkd3d_session_force_close(c->session, vkd3d_lookup_vk(c));
    }
    return BS_FORGE_OK;
}

static void vkd3d_subsys_shutdown(void *vctx) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c) return;
    vkd3d_release_loader_env(c);
    p_vkd3d_loader_destroy(c->loader);
    c->loader = NULL;
    p_vkd3d_session_destroy(c->session, vkd3d_lookup_vk(c));
    c->session = NULL;
    bs_mem_host_free(NULL, c);
}

static int vkd3d_subsys_init(const bs_forge_services_v1_t *svc, void **out_ctx) {
    if (!svc || !out_ctx) return BS_FORGE_ERR_INVALID;
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*c));
    if (!c) return BS_FORGE_ERR_NOMEM;

    size_t csz = (svc->size < (uint32_t)sizeof(c->svc)) ? (size_t)svc->size : sizeof(c->svc);
    (void)bs_mem_copy(NULL, &c->svc, sizeof(c->svc), svc, csz);
    c->nibbler = bs_forge_lookup_nibbler_v1(svc);
    c->lock    = (bs_lock_t)BS_LOCK_INIT;
    c->session = p_vkd3d_session_create(c->nibbler);
    c->loader  = p_vkd3d_loader_create(c->nibbler);
    if (!c->session || !c->loader) {
        p_vkd3d_loader_destroy(c->loader);
        p_vkd3d_session_destroy(c->session, NULL);
        bs_mem_host_free(NULL, c);
        return BS_FORGE_ERR_NOMEM;
    }

    const bs_forge_temper_service_v1_t *temper = bs_forge_lookup_temper_v1(svc);
    if (temper && temper->profile) {
        p_vkd3d_loader_set_temper(c->loader, temper->profile);
    }
    p_vkd3d_loader_set_config(c->loader, bs_forge_lookup_config_v1(svc));

    c->service.size                = (uint32_t)sizeof(c->service);
    c->service.abi_version         = P_VKD3D_ABI_V1;
    c->service.ctx                 = c;
    c->service.get_status          = svc_get_status;
    c->service.acquire_vk_env      = svc_acquire_vk_env;
    c->service.release_vk_env      = svc_release_vk_env;
    c->service.get_proc_addr       = svc_get_proc_addr;
    c->service.create_d3d12_device = svc_create_d3d12_device;
    c->service.set_backend                 = svc_set_backend;
    c->service.set_runtime_dir             = svc_set_runtime_dir;
    c->service.create_swapchain            = svc_create_swapchain;
    c->service.destroy_swapchain           = svc_destroy_swapchain;
    c->service.swapchain_get_backbuffer    = svc_swapchain_get_backbuffer;
    c->service.swapchain_get_current_index = svc_swapchain_get_current_index;
    c->service.swapchain_present           = svc_swapchain_present;
    c->service.swapchain_resize            = svc_swapchain_resize;

    static const p_vkd3d_wine_ops_t kProbeOps = {
        .Vkd3dRpcGetInfo = core_op_get_info,
    };
    p_vkd3d_wine_init_rpc(&c->probe_rpc, &kProbeOps, c);

    c->guest_rpc.size        = (uint32_t)sizeof(c->guest_rpc);
    c->guest_rpc.abi_version = BS_GUEST_RPC_ABI_V1;
    c->guest_rpc.ctx         = c;
    c->guest_rpc.call        = guest_rpc_call;
    c->guest_rpc.exec_batch  = guest_rpc_exec_batch;

    if (svc->size >= (uint32_t)sizeof(bs_forge_services_v1_t) && svc->register_capability) {
        bs_cap_desc_v1_t cap = {
            (uint32_t)sizeof(bs_cap_desc_v1_t), BS_CAP_DOMAIN_DRIVER,
            P_VKD3D_CAP_D3D12, "vkd3d.d3d12.3.2", BS_CAP_VERSION(3u, 2u, 0u),
            BS_CAP_PRIO_BUILTIN, P_VKD3D_ABI_V1, 0u, &c->service
        };
        (void)svc->register_capability(svc->host_ctx, svc->self_service_id, &cap);

        bs_cap_desc_v1_t rpc_cap = {
            (uint32_t)sizeof(bs_cap_desc_v1_t), BS_CAP_DOMAIN_DRIVER,
            P_VKD3D_WINE_CAP_NAME, "vkd3d.d3d12.rpc.3.2", BS_CAP_VERSION(3u, 2u, 0u),
            BS_CAP_PRIO_BUILTIN, BS_GUEST_RPC_ABI_V1, 0u, &c->guest_rpc
        };
        (void)svc->register_capability(svc->host_ctx, svc->self_service_id, &rpc_cap);
    }
    *out_ctx = c;
    return BS_FORGE_OK;
}

static void *vkd3d_subsys_query_service(void *vctx, const char *service_name) {
    p_vkd3d_ctx_t *c = (p_vkd3d_ctx_t *)vctx;
    if (!c || !service_name) return NULL;
    return (strcmp(service_name, P_VKD3D_SERVICE_NAME) == 0) ? &c->service : NULL;
}

static const bs_forge_services_contract_v1_t kVkd3dPatronAbi = {
    .size           = (uint32_t)sizeof(bs_forge_services_contract_v1_t),
    .abi_version    = BS_FORGE_ABI_VERSION,
    .service_id     = P_VKD3D_PATRON_ID,
    .name           = P_VKD3D_SERVICE_NAME,
    .init           = vkd3d_subsys_init,
    .shutdown       = vkd3d_subsys_shutdown,
    .on_event       = vkd3d_subsys_on_event,
    .on_async_job   = NULL,
    .query_service  = vkd3d_subsys_query_service,
    .event_priority = BS_FORGE_PRIO_NORMAL,
    .display_name   = "VKD3D-Proton (D3D12 over Vulkan)",
};

const bs_forge_services_contract_v1_t *p_vkd3d_get_contract_v1(void) {
    return &kVkd3dPatronAbi;
}

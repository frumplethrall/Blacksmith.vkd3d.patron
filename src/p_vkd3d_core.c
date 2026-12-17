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
#include "bs_abi_patron_services.h"
#include "p_vkd3d_contract.h"
#include "p_vkd3d_loader.h"
#include "p_vkd3d_session.h"

#include "bs_bellows_lock.h"
#include "bs_bellows_mem_ops.h"
#include "bs_forge_runtime_contract.h"
#include "bs_nibbler.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct p_vkd3d_ctx {
    bs_forge_services_v1_t svc;
    bs_nibbler_t          *nibbler;
    bs_lock_t              lock;
    p_vkd3d_session_t     *session;
    p_vkd3d_loader_t      *loader;
    uint32_t               loader_holds_env;
    p_vkd3d_service_v1_t   service;
} p_vkd3d_ctx_t;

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
    if (c->loader_holds_env) {
        bs_lock_unlock(&c->lock);
        (void)p_vkd3d_session_release(c->session, vkd3d_lookup_vk(c));
    } else {
        c->loader_holds_env = 1u;
        bs_lock_unlock(&c->lock);
    }
    return P_VKD3D_OK;
}

static void vkd3d_release_loader_env(p_vkd3d_ctx_t *c) {
    if (!c) return;
    p_vkd3d_loader_unbind(c->loader);
    uint32_t had_env = 0u;
    bs_lock_lock(&c->lock);
    had_env = c->loader_holds_env;
    c->loader_holds_env = 0u;
    bs_lock_unlock(&c->lock);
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

    c->service.size                = (uint32_t)sizeof(c->service);
    c->service.abi_version         = P_VKD3D_ABI_V1;
    c->service.ctx                 = c;
    c->service.get_status          = svc_get_status;
    c->service.acquire_vk_env      = svc_acquire_vk_env;
    c->service.release_vk_env      = svc_release_vk_env;
    c->service.get_proc_addr       = svc_get_proc_addr;
    c->service.create_d3d12_device = svc_create_d3d12_device;
    c->service.set_backend         = svc_set_backend;
    c->service.set_runtime_dir     = svc_set_runtime_dir;

    if (svc->size >= (uint32_t)sizeof(bs_forge_services_v1_t) && svc->register_capability) {
        bs_cap_desc_v1_t cap = {
            (uint32_t)sizeof(bs_cap_desc_v1_t), BS_CAP_DOMAIN_DRIVER,
            P_VKD3D_CAP_D3D12, "vkd3d.d3d12.3.2", BS_CAP_VERSION(3u, 2u, 0u),
            BS_CAP_PRIO_BUILTIN, P_VKD3D_ABI_V1, 0u, &c->service
        };
        (void)svc->register_capability(svc->host_ctx, svc->self_service_id, &cap);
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

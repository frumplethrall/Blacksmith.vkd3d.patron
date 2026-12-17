/*
 * Blacksmith/patrons/patron_vkd3d/src/p_vkd3d_loader.c
 * Quarantined external vkd3d-proton Bellows loader & DIP backend adapter.
 *
 * Discovery order (first valid wins):
 *   1. Injected DIP p_vkd3d_backend_v1_t (set_backend)
 *   2. Unified quarantined dylib via BLACKSMITH_VKD3D_NATIVE_LIB or <dir>/libvkd3d_native.dylib
 *      exporting P_VKD3D_NATIVE_BACKEND_SYM ("bs_vkd3d_native_get_backend_v1")
 *   3. Standalone native libvkd3d-proton.dylib exporting D3D12CreateDevice
 *   4. Fail closed with P_VKD3D_ERR_NO_RUNTIME
 *
 * ZERO Apple frameworks, ZERO mutable globals, 100% Bellows OS/memory/locks.
 */
#include "p_vkd3d_loader.h"

#include "bs_bellows_lock.h"
#include "bs_bellows_mem_ops.h"
#include "bs_bellows_os.h"
#include "bs_forge_runtime_contract.h"
#include "bs_nibbler.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int32_t (*vkd3d_fn_create_device_t)(void *adapter, uint32_t min_fl,
                                            const void *riid, void **out_dev);

static const char *const kUnifiedNames[2] = {
    "libvkd3d_native.dylib",
    "libbs_vkd3d_native.dylib",
};

static const char *const kDirectNames[2] = {
    "libvkd3d-proton.dylib",
    "libvkd3d-proton-d3d12.dylib",
};

static const char *const kDefaultDirs[2] = {
    "runtime/vkd3d",
    "/Applications/Blacksmith/Blacksmith.app/Contents/Resources/runtime/vkd3d",
};

enum vkd3d_loader_kind {
    VKD3D_LDR_NONE     = 0u,
    VKD3D_LDR_INJECTED = 1u,
    VKD3D_LDR_UNIFIED  = 2u,
    VKD3D_LDR_DIRECT   = 3u,
};

struct p_vkd3d_loader {
    struct bs_nibbler          *nibbler;
    bs_lock_t                   lock;
    uint32_t                    kind;
    uint32_t                    env_bound;
    uint32_t                    active_devices;
    p_vkd3d_backend_v1_t        injected;
    bs_os_dl_t                 *unified_dl;
    const p_vkd3d_backend_v1_t *unified_be;
    bs_os_dl_t                 *direct_dl;
    char                        runtime_dir[512];
};

static int ldr_backend_valid(const p_vkd3d_backend_v1_t *b) {
    return (b && b->size >= (uint32_t)sizeof(*b) && b->abi_version == P_VKD3D_ABI_V1) ? 1 : 0;
}

static int ldr_join_path(char *out, size_t cap, const char *dir, const char *file) {
    if (!out || cap == 0u || !dir || !dir[0] || !file || !file[0]) return 0;
    size_t dn = strlen(dir);
    size_t fn = strlen(file);
    int need_slash = (dir[dn - 1u] != '/') ? 1 : 0;
    size_t total = dn + (size_t)need_slash + fn;
    if (total + 1u > cap) return 0;
    (void)bs_mem_copy(NULL, out, cap, dir, dn);
    if (need_slash) out[dn] = '/';
    (void)bs_mem_copy(NULL, out + dn + (size_t)need_slash, cap - dn - (size_t)need_slash, file, fn);
    out[total] = '\0';
    return 1;
}

static const p_vkd3d_backend_v1_t *ldr_active_backend_locked(const p_vkd3d_loader_t *l) {
    if (l->kind == VKD3D_LDR_INJECTED) return &l->injected;
    if (l->kind == VKD3D_LDR_UNIFIED)  return l->unified_be;
    return NULL;
}

static void ldr_close_dls_locked(p_vkd3d_loader_t *l) {
    if (l->unified_dl) {
        bs_os_dl_close(l->unified_dl);
        l->unified_dl = NULL;
    }
    l->unified_be = NULL;
    if (l->direct_dl) {
        bs_os_dl_close(l->direct_dl);
        l->direct_dl = NULL;
    }
}

static int ldr_try_unified_path(p_vkd3d_loader_t *l, const char *path) {
    if (!path || !path[0]) return 0;
    bs_os_dl_t *dl = bs_os_dl_open(path);
    if (!dl) return 0;
    p_vkd3d_get_native_backend_fn_t fn =
        (p_vkd3d_get_native_backend_fn_t)bs_os_dl_sym(dl, P_VKD3D_NATIVE_BACKEND_SYM);
    const p_vkd3d_backend_v1_t *be = fn ? fn() : NULL;
    if (!ldr_backend_valid(be)) {
        bs_os_dl_close(dl);
        return 0;
    }
    l->unified_dl = dl;
    l->unified_be = be;
    l->kind       = VKD3D_LDR_UNIFIED;
    return 1;
}

static int ldr_try_direct_dir(p_vkd3d_loader_t *l, const char *dir) {
    if (!dir || !dir[0]) return 0;
    char path[640];
    for (uint32_t i = 0u; i < 2u; i++) {
        if (!ldr_join_path(path, sizeof(path), dir, kDirectNames[i])) continue;
        bs_os_dl_t *dl = bs_os_dl_open(path);
        if (!dl) continue;
        if (!bs_os_dl_sym(dl, "D3D12CreateDevice")) {
            bs_os_dl_close(dl);
            continue;
        }
        l->direct_dl = dl;
        l->kind      = VKD3D_LDR_DIRECT;
        return 1;
    }
    return 0;
}

static int ldr_discover_locked(p_vkd3d_loader_t *l) {
    if (l->kind != VKD3D_LDR_NONE) return 1;
    const char *env_lib = bs_forge_env_path("BLACKSMITH_VKD3D_NATIVE_LIB");
    if (env_lib && ldr_try_unified_path(l, env_lib)) return 1;

    const char *dirs[4];
    uint32_t nd = 0u;
    if (l->runtime_dir[0]) dirs[nd++] = l->runtime_dir;
    const char *env_dir = bs_forge_env_path("BLACKSMITH_VKD3D_DIR");
    if (env_dir && env_dir[0]) dirs[nd++] = env_dir;
    dirs[nd++] = kDefaultDirs[0];
    dirs[nd++] = kDefaultDirs[1];

    char path[640];
    for (uint32_t d = 0u; d < nd; d++) {
        for (uint32_t u = 0u; u < 2u; u++) {
            if (ldr_join_path(path, sizeof(path), dirs[d], kUnifiedNames[u]) &&
                ldr_try_unified_path(l, path)) {
                return 1;
            }
        }
        if (ldr_try_direct_dir(l, dirs[d])) return 1;
    }
    return 0;
}

p_vkd3d_loader_t *p_vkd3d_loader_create(struct bs_nibbler *nibbler) {
    p_vkd3d_loader_t *l = (p_vkd3d_loader_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*l));
    if (!l) return NULL;
    l->nibbler = nibbler;
    l->lock    = (bs_lock_t)BS_LOCK_INIT;
    return l;
}

void p_vkd3d_loader_unbind(p_vkd3d_loader_t *l) {
    if (!l) return;
    p_vkd3d_backend_v1_t snap;
    int do_unbind = 0;
    (void)bs_mem_zero(NULL, &snap, sizeof(snap));

    bs_lock_lock(&l->lock);
    const p_vkd3d_backend_v1_t *be = ldr_active_backend_locked(l);
    if (be && l->env_bound) {
        snap      = *be;
        do_unbind = 1;
    }
    l->env_bound = 0u;
    bs_lock_unlock(&l->lock);

    if (do_unbind && snap.unbind_vk_env) snap.unbind_vk_env(snap.ctx);
}

void p_vkd3d_loader_destroy(p_vkd3d_loader_t *l) {
    if (!l) return;
    p_vkd3d_loader_unbind(l);

    p_vkd3d_backend_v1_t snap;
    int do_shut = 0;
    (void)bs_mem_zero(NULL, &snap, sizeof(snap));

    bs_lock_lock(&l->lock);
    const p_vkd3d_backend_v1_t *be = ldr_active_backend_locked(l);
    if (be && be->shutdown) {
        snap    = *be;
        do_shut = 1;
    }
    bs_lock_unlock(&l->lock);

    if (do_shut) snap.shutdown(snap.ctx);

    bs_lock_lock(&l->lock);
    ldr_close_dls_locked(l);
    l->kind = VKD3D_LDR_NONE;
    bs_lock_unlock(&l->lock);
    bs_mem_host_free(NULL, l);
}

int p_vkd3d_loader_set_backend(p_vkd3d_loader_t *l, const p_vkd3d_backend_v1_t *backend_or_null) {
    if (!l) return P_VKD3D_ERR_INVALID;
    if (backend_or_null && !ldr_backend_valid(backend_or_null)) return P_VKD3D_ERR_INVALID;
    p_vkd3d_loader_unbind(l);

    bs_lock_lock(&l->lock);
    ldr_close_dls_locked(l);
    (void)bs_mem_zero(NULL, &l->injected, sizeof(l->injected));
    if (backend_or_null) {
        l->injected = *backend_or_null;
        l->kind     = VKD3D_LDR_INJECTED;
    } else {
        l->kind = VKD3D_LDR_NONE;
    }
    l->env_bound = 0u;
    bs_lock_unlock(&l->lock);
    return P_VKD3D_OK;
}

int p_vkd3d_loader_set_runtime_dir(p_vkd3d_loader_t *l, const char *dir_path_or_null) {
    if (!l) return P_VKD3D_ERR_INVALID;
    bs_lock_lock(&l->lock);
    if (!dir_path_or_null || !dir_path_or_null[0]) {
        l->runtime_dir[0] = '\0';
    } else {
        size_t n = strlen(dir_path_or_null);
        if (n >= sizeof(l->runtime_dir)) {
            bs_lock_unlock(&l->lock);
            return P_VKD3D_ERR_INVALID;
        }
        (void)bs_mem_copy(NULL, l->runtime_dir, sizeof(l->runtime_dir), dir_path_or_null, n);
        l->runtime_dir[n] = '\0';
    }
    bs_lock_unlock(&l->lock);
    return P_VKD3D_OK;
}

int p_vkd3d_loader_ensure_ready(p_vkd3d_loader_t *l, const p_vkd3d_vk_env_v1_t *env) {
    if (!l || !env) return P_VKD3D_ERR_INVALID;
    p_vkd3d_backend_v1_t snap;
    int need_bind = 0;
    (void)bs_mem_zero(NULL, &snap, sizeof(snap));

    bs_lock_lock(&l->lock);
    if (!ldr_discover_locked(l)) {
        bs_lock_unlock(&l->lock);
        bs_nibbler_fault(l->nibbler, "patron.vkd3d", BS_NIB_LEVEL_WARN, "vkd3d_runtime_missing",
                         __func__, 0u, 0u, BS_NIB_FMT_U32, "err", 1u);
        return P_VKD3D_ERR_NO_RUNTIME;
    }
    const p_vkd3d_backend_v1_t *be = ldr_active_backend_locked(l);
    if (be && !l->env_bound && be->bind_vk_env) {
        snap      = *be;
        need_bind = 1;
    } else if (!be) {
        l->env_bound = 1u;
    }
    bs_lock_unlock(&l->lock);

    if (need_bind) {
        int rc = snap.bind_vk_env(snap.ctx, env);
        if (rc != P_VKD3D_OK) return rc;
        bs_lock_lock(&l->lock);
        l->env_bound = 1u;
        bs_lock_unlock(&l->lock);
    }
    return P_VKD3D_OK;
}

void *p_vkd3d_loader_get_proc_addr(p_vkd3d_loader_t *l, const char *sym_name) {
    if (!l || !sym_name || !sym_name[0]) return NULL;
    p_vkd3d_backend_v1_t snap;
    bs_os_dl_t *dl = NULL;
    uint32_t kind = VKD3D_LDR_NONE;
    (void)bs_mem_zero(NULL, &snap, sizeof(snap));

    bs_lock_lock(&l->lock);
    kind = l->kind;
    const p_vkd3d_backend_v1_t *be = ldr_active_backend_locked(l);
    if (be) snap = *be;
    else if (kind == VKD3D_LDR_DIRECT) dl = l->direct_dl;
    bs_lock_unlock(&l->lock);

    if ((kind == VKD3D_LDR_INJECTED || kind == VKD3D_LDR_UNIFIED) && snap.get_proc_addr) {
        return snap.get_proc_addr(snap.ctx, sym_name);
    }
    if (kind == VKD3D_LDR_DIRECT && dl) return bs_os_dl_sym(dl, sym_name);
    return NULL;
}

int p_vkd3d_loader_create_d3d12_device(p_vkd3d_loader_t *l, const p_vkd3d_d3d12_desc_t *desc,
                                       const void *riid, void **out_device) {
    if (!l || !out_device) return P_VKD3D_ERR_INVALID;
    *out_device = NULL;
    p_vkd3d_backend_v1_t be;
    uint32_t kind = VKD3D_LDR_NONE;
    (void)bs_mem_zero(NULL, &be, sizeof(be));

    bs_lock_lock(&l->lock);
    kind = l->kind;
    const p_vkd3d_backend_v1_t *cur = ldr_active_backend_locked(l);
    if (cur) be = *cur;
    bs_lock_unlock(&l->lock);
    if (kind == VKD3D_LDR_NONE) return P_VKD3D_ERR_NO_RUNTIME;

    p_vkd3d_d3d12_desc_t def;
    (void)bs_mem_zero(NULL, &def, sizeof(def));
    def.size              = (uint32_t)sizeof(def);
    def.min_feature_level = 0xB000u; /* D3D_FEATURE_LEVEL_11_0 */
    const p_vkd3d_d3d12_desc_t *d = desc ? desc : &def;

    int rc = P_VKD3D_ERR_NO_RUNTIME;
    if (kind != VKD3D_LDR_DIRECT) {
        if (!be.create_d3d12_device) return P_VKD3D_ERR_NO_RUNTIME;
        rc = be.create_d3d12_device(be.ctx, d, riid, out_device);
    } else {
        vkd3d_fn_create_device_t fn =
            (vkd3d_fn_create_device_t)p_vkd3d_loader_get_proc_addr(l, "D3D12CreateDevice");
        if (!fn) return P_VKD3D_ERR_NO_RUNTIME;
        uint32_t fl = d->min_feature_level ? d->min_feature_level : 0xB000u;
        int32_t hr = fn(d->adapter_or_null, fl, riid, out_device);
        rc = (hr >= 0 && *out_device) ? P_VKD3D_OK : P_VKD3D_ERR_FAILED;
    }
    if (rc == P_VKD3D_OK) {
        bs_lock_lock(&l->lock);
        l->active_devices++;
        bs_lock_unlock(&l->lock);
    }
    return rc;
}

void p_vkd3d_loader_fill_status(p_vkd3d_loader_t *l, p_vkd3d_status_t *out) {
    if (!l || !out) return;
    bs_lock_lock(&l->lock);
    out->backend_loaded = (l->kind != VKD3D_LDR_NONE) ? 1u : 0u;
    out->active_devices = l->active_devices;
    bs_lock_unlock(&l->lock);
}

/*
 * vkd3d.patron/native/bs_vkd3d_rpc.c
 * Opaque generation-tagged D3D12 handle pool, Temper profile store, and
 * p_vkd3d_wine_ops_t binder for bs-patron-winegen's generated host dispatcher.
 * (Zero hand-rolled wire structs, dispatch tables, or batch loops.)
 */
#include "bs_vkd3d_rpc_internal.h"

#include <stdlib.h>
#include <string.h>

#define RPC_HANDLE_INIT_CAP  256u
#define RPC_HANDLE_MAX_SLOTS (1u << 20)
#define RPC_HANDLE_GEN_MASK  0xFFFFFFu
#define RPC_HANDLE_KIND_SH   56u
#define RPC_HANDLE_GEN_SH    32u
#define RPC_HANDLE_SLOT_MASK 0xFFFFFFFFull

typedef struct rpc_obj_slot {
    void                *obj;
    bs_vkd3d_cl_stage_t *cl_stage;
    uint32_t             gen;
    uint32_t             kind;
    uint32_t             next_free;
    uint32_t             in_use;
} rpc_obj_slot_t;

struct bs_vkd3d_rpc {
    void               *native_ctx;
    pthread_rwlock_t    tbl_lock;
    rpc_obj_slot_t     *slots;
    uint32_t            cap;
    uint32_t            free_head;
    pthread_mutex_t     temper_lock;
    int                 has_temper;
    bs_temper_profile_t temper;
};

static uint64_t pack_handle(uint32_t slot, uint32_t gen, uint32_t kind) {
    return ((uint64_t)(kind & 0xFFu) << RPC_HANDLE_KIND_SH) |
           ((uint64_t)(gen & RPC_HANDLE_GEN_MASK) << RPC_HANDLE_GEN_SH) |
           (uint64_t)slot;
}

static uint32_t bump_gen(uint32_t g) {
    uint32_t next = (g + 1u) & RPC_HANDLE_GEN_MASK;
    return (next == 0u) ? 1u : next;
}

static int rpc_grow_locked(bs_vkd3d_rpc_t *rpc) {
    uint32_t old_cap = rpc->cap;
    uint32_t new_cap = (old_cap == 0u) ? RPC_HANDLE_INIT_CAP : (old_cap * 2u);
    if (new_cap > RPC_HANDLE_MAX_SLOTS) return 0;

    rpc_obj_slot_t *next = (rpc_obj_slot_t *)realloc(rpc->slots, (size_t)new_cap * sizeof(*next));
    if (!next) return 0;
    rpc->slots = next;

    uint32_t start = (old_cap == 0u) ? 1u : old_cap;
    if (old_cap == 0u) memset(&rpc->slots[0], 0, sizeof(rpc->slots[0]));
    for (uint32_t i = start; i < new_cap; i++) {
        memset(&rpc->slots[i], 0, sizeof(rpc->slots[i]));
        rpc->slots[i].gen       = 1u;
        rpc->slots[i].next_free = (i + 1u < new_cap) ? (i + 1u) : rpc->free_head;
    }
    rpc->free_head = start;
    rpc->cap       = new_cap;
    return 1;
}

bs_vkd3d_rpc_t *bs_vkd3d_rpc_create(void *native_ctx) {
    bs_vkd3d_rpc_t *rpc = (bs_vkd3d_rpc_t *)calloc(1u, sizeof(*rpc));
    if (!rpc) return NULL;
    rpc->native_ctx = native_ctx;
    pthread_rwlock_init(&rpc->tbl_lock, NULL);
    pthread_mutex_init(&rpc->temper_lock, NULL);
    return rpc;
}

void bs_vkd3d_rpc_set_temper(bs_vkd3d_rpc_t *rpc, const bs_temper_profile_t *profile) {
    if (!rpc) return;
    pthread_mutex_lock(&rpc->temper_lock);
    if (profile) {
        rpc->temper     = *profile;
        rpc->has_temper = 1;
    } else {
        memset(&rpc->temper, 0, sizeof(rpc->temper));
        rpc->has_temper = 0;
    }
    pthread_mutex_unlock(&rpc->temper_lock);
}

int bs_vkd3d_rpc_get_temper(const bs_vkd3d_rpc_t *rpc, bs_temper_profile_t *out) {
    if (!rpc || !out) return 0;
    bs_vkd3d_rpc_t *m = (bs_vkd3d_rpc_t *)rpc;
    pthread_mutex_lock(&m->temper_lock);
    int has = m->has_temper;
    if (has) *out = m->temper;
    else memset(out, 0, sizeof(*out));
    pthread_mutex_unlock(&m->temper_lock);
    return has;
}

void *bs_vkd3d_rpc_native_ctx(const bs_vkd3d_rpc_t *rpc) {
    return rpc ? rpc->native_ctx : NULL;
}

uint64_t bs_vkd3d_rpc_handle_alloc(bs_vkd3d_rpc_t *rpc, uint32_t kind, void *obj) {
    if (!rpc || !obj || kind == BS_VKD3D_OBJ_NONE || kind >= BS_VKD3D_OBJ_KIND_COUNT) return 0ull;
    bs_vkd3d_cl_stage_t *stage = NULL;
    if (kind == BS_VKD3D_OBJ_CMDLIST) {
        stage = bs_vkd3d_cl_stage_create();
        if (!stage) return 0ull;
    }
    pthread_rwlock_wrlock(&rpc->tbl_lock);
    if (rpc->free_head == 0u && !rpc_grow_locked(rpc)) {
        pthread_rwlock_unlock(&rpc->tbl_lock);
        bs_vkd3d_cl_stage_unref(stage);
        return 0ull;
    }
    uint32_t idx = rpc->free_head;
    rpc_obj_slot_t *s = &rpc->slots[idx];
    rpc->free_head = s->next_free;
    s->obj      = obj;
    s->cl_stage = stage;
    s->kind     = kind;
    s->in_use   = 1u;
    if (s->gen == 0u) s->gen = 1u;
    uint64_t h = pack_handle(idx, s->gen, kind);
    pthread_rwlock_unlock(&rpc->tbl_lock);
    return h;
}

bs_vkd3d_cl_stage_t *bs_vkd3d_rpc_cl_stage_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle,
                                                   void **out_cl) {
    if (out_cl) *out_cl = NULL;
    if (!rpc || handle == 0ull) return NULL;
    uint32_t slot  = (uint32_t)(handle & RPC_HANDLE_SLOT_MASK);
    uint32_t gen   = (uint32_t)((handle >> RPC_HANDLE_GEN_SH) & RPC_HANDLE_GEN_MASK);
    uint32_t hkind = (uint32_t)(handle >> RPC_HANDLE_KIND_SH);
    if (slot == 0u || hkind != BS_VKD3D_OBJ_CMDLIST) return NULL;

    bs_vkd3d_cl_stage_t *stage = NULL;
    void *obj = NULL;
    pthread_rwlock_rdlock(&rpc->tbl_lock);
    if (slot < rpc->cap) {
        const rpc_obj_slot_t *s = &rpc->slots[slot];
        if (s->in_use && s->gen == gen && s->kind == BS_VKD3D_OBJ_CMDLIST && s->obj && s->cl_stage) {
            obj   = s->obj;
            stage = s->cl_stage;
            IUnknown_AddRef((IUnknown *)obj);
            bs_vkd3d_cl_stage_addref(stage);
        }
    }
    pthread_rwlock_unlock(&rpc->tbl_lock);
    if (out_cl) *out_cl = obj;
    return stage;
}

void *bs_vkd3d_rpc_handle_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle, uint32_t kind) {
    if (!rpc || handle == 0ull || kind == BS_VKD3D_OBJ_NONE || kind == BS_VKD3D_OBJ_SWAPCHAIN) {
        return NULL;
    }
    uint32_t slot  = (uint32_t)(handle & RPC_HANDLE_SLOT_MASK);
    uint32_t gen   = (uint32_t)((handle >> RPC_HANDLE_GEN_SH) & RPC_HANDLE_GEN_MASK);
    uint32_t hkind = (uint32_t)(handle >> RPC_HANDLE_KIND_SH);
    if (slot == 0u || hkind != kind) return NULL;

    void *obj = NULL;
    pthread_rwlock_rdlock(&rpc->tbl_lock);
    if (slot < rpc->cap) {
        const rpc_obj_slot_t *s = &rpc->slots[slot];
        if (s->in_use && s->gen == gen && s->kind == kind && s->obj) {
            obj = s->obj;
            IUnknown_AddRef((IUnknown *)obj);
        }
    }
    pthread_rwlock_unlock(&rpc->tbl_lock);
    return obj;
}

void bs_vkd3d_rpc_handle_unref(void *obj) {
    if (obj) IUnknown_Release((IUnknown *)obj);
}

bs_vkd3d_rpc_sc_box_t *bs_vkd3d_rpc_sc_acquire(bs_vkd3d_rpc_t *rpc, uint64_t handle) {
    if (!rpc || handle == 0ull) return NULL;
    uint32_t slot  = (uint32_t)(handle & RPC_HANDLE_SLOT_MASK);
    uint32_t gen   = (uint32_t)((handle >> RPC_HANDLE_GEN_SH) & RPC_HANDLE_GEN_MASK);
    uint32_t hkind = (uint32_t)(handle >> RPC_HANDLE_KIND_SH);
    if (slot == 0u || hkind != BS_VKD3D_OBJ_SWAPCHAIN) return NULL;

    bs_vkd3d_rpc_sc_box_t *box = NULL;
    pthread_rwlock_rdlock(&rpc->tbl_lock);
    if (slot < rpc->cap) {
        const rpc_obj_slot_t *s = &rpc->slots[slot];
        if (s->in_use && s->gen == gen && s->kind == BS_VKD3D_OBJ_SWAPCHAIN && s->obj) {
            box = (bs_vkd3d_rpc_sc_box_t *)s->obj;
            __atomic_add_fetch(&box->refs, 1u, __ATOMIC_RELAXED);
        }
    }
    pthread_rwlock_unlock(&rpc->tbl_lock);
    return box;
}

void bs_vkd3d_rpc_sc_unref(bs_vkd3d_rpc_t *rpc, bs_vkd3d_rpc_sc_box_t *box) {
    if (!box) return;
    if (__atomic_sub_fetch(&box->refs, 1u, __ATOMIC_ACQ_REL) == 0u) {
        if (box->sc && rpc) {
            bs_vkd3d_native_destroy_swapchain_raw(rpc->native_ctx, box->sc);
        }
        free(box);
    }
}

int bs_vkd3d_rpc_handle_release(bs_vkd3d_rpc_t *rpc, uint64_t handle) {
    if (!rpc || handle == 0ull) return 0;
    uint32_t slot  = (uint32_t)(handle & RPC_HANDLE_SLOT_MASK);
    uint32_t gen   = (uint32_t)((handle >> RPC_HANDLE_GEN_SH) & RPC_HANDLE_GEN_MASK);
    uint32_t hkind = (uint32_t)(handle >> RPC_HANDLE_KIND_SH);
    if (slot == 0u) return 0;

    void *obj = NULL;
    bs_vkd3d_cl_stage_t *stage = NULL;
    uint32_t kind = BS_VKD3D_OBJ_NONE;
    pthread_rwlock_wrlock(&rpc->tbl_lock);
    if (slot < rpc->cap) {
        rpc_obj_slot_t *s = &rpc->slots[slot];
        if (s->in_use && s->gen == gen && s->kind == hkind) {
            obj            = s->obj;
            stage          = s->cl_stage;
            kind           = s->kind;
            s->obj         = NULL;
            s->cl_stage    = NULL;
            s->kind        = BS_VKD3D_OBJ_NONE;
            s->in_use      = 0u;
            s->gen         = bump_gen(s->gen);
            s->next_free   = rpc->free_head;
            rpc->free_head = slot;
        }
    }
    pthread_rwlock_unlock(&rpc->tbl_lock);

    if (stage) bs_vkd3d_cl_stage_unref(stage);
    if (!obj) return 0;
    if (kind == BS_VKD3D_OBJ_SWAPCHAIN) {
        bs_vkd3d_rpc_sc_unref(rpc, (bs_vkd3d_rpc_sc_box_t *)obj);
    } else {
        IUnknown_Release((IUnknown *)obj);
    }
    return 1;
}

void bs_vkd3d_rpc_reset(bs_vkd3d_rpc_t *rpc) {
    if (!rpc) return;
    static const uint32_t kTeardownOrder[13] = {
        BS_VKD3D_OBJ_SWAPCHAIN, BS_VKD3D_OBJ_CMDLIST,    BS_VKD3D_OBJ_ALLOCATOR,
        BS_VKD3D_OBJ_QUEUE,     BS_VKD3D_OBJ_PSO,        BS_VKD3D_OBJ_CMD_SIG,
        BS_VKD3D_OBJ_ROOT_SIG,  BS_VKD3D_OBJ_FENCE,      BS_VKD3D_OBJ_QUERY_HEAP,
        BS_VKD3D_OBJ_DESC_HEAP, BS_VKD3D_OBJ_RESOURCE,   BS_VKD3D_OBJ_HEAP,
        BS_VKD3D_OBJ_DEVICE,
    };
    for (size_t pass = 0u; pass < 13u; pass++) {
        uint32_t want = kTeardownOrder[pass];
        for (;;) {
            void *victim = NULL;
            bs_vkd3d_cl_stage_t *vstage = NULL;
            pthread_rwlock_wrlock(&rpc->tbl_lock);
            for (uint32_t i = 1u; i < rpc->cap; i++) {
                rpc_obj_slot_t *s = &rpc->slots[i];
                if (s->in_use && s->kind == want) {
                    victim         = s->obj;
                    vstage         = s->cl_stage;
                    s->obj         = NULL;
                    s->cl_stage    = NULL;
                    s->kind        = BS_VKD3D_OBJ_NONE;
                    s->in_use      = 0u;
                    s->gen         = bump_gen(s->gen);
                    s->next_free   = rpc->free_head;
                    rpc->free_head = i;
                    break;
                }
            }
            pthread_rwlock_unlock(&rpc->tbl_lock);
            if (vstage) bs_vkd3d_cl_stage_unref(vstage);
            if (!victim) break;
            if (want == BS_VKD3D_OBJ_SWAPCHAIN) {
                bs_vkd3d_rpc_sc_unref(rpc, (bs_vkd3d_rpc_sc_box_t *)victim);
            } else {
                IUnknown_Release((IUnknown *)victim);
            }
        }
    }
}

void bs_vkd3d_rpc_destroy(bs_vkd3d_rpc_t *rpc) {
    if (!rpc) return;
    bs_vkd3d_rpc_reset(rpc);
    free(rpc->slots);
    rpc->slots = NULL;
    rpc->cap   = 0u;
    pthread_rwlock_destroy(&rpc->tbl_lock);
    pthread_mutex_destroy(&rpc->temper_lock);
    free(rpc);
}

void bs_vkd3d_rpc_fill_wine_ops(p_vkd3d_wine_ops_t *out_ops) {
    if (!out_ops) return;
    memset(out_ops, 0, sizeof(*out_ops));
    bs_vkd3d_rpc_register_obj_ops(out_ops);
    bs_vkd3d_rpc_register_cmd_ops(out_ops);
}

/*
 * vkd3d.patron/native/bs_vkd3d_rpc_cmd.c
 * Typed p_vkd3d_wine_ops_t handlers for Group D (ID3D12GraphicsCommandList).
 * Dispatched strictly by bs-patron-winegen's generated vkd3d_wine_host.c.
 */
#include "bs_vkd3d_rpc_internal.h"

#include <stdlib.h>
#include <string.h>

#define RPC_MAX_VIEWPORTS   16u
#define RPC_MAX_SCISSORS    16u
#define RPC_MAX_CLEAR_RECTS 32u
#define CL_STAGE_RP_SLOTS   10u
#define CL_STAGE_MAX_SUBS   256u

typedef struct cl_stage_rp_resolve {
    uint8_t                                                         active;
    ID3D12Resource                                                 *src;
    ID3D12Resource                                                 *dst;
    D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *subs;
    uint32_t                                                        sub_cnt;
    uint32_t                                                        sub_cap;
    DXGI_FORMAT                                                     fmt;
    D3D12_RESOLVE_MODE                                              mode;
    BOOL                                                            preserve;
} cl_stage_rp_resolve_t;

struct bs_vkd3d_cl_stage {
    uint32_t                             refs;
    D3D12_RESOURCE_BARRIER              *bars;
    ID3D12Resource                     **bar_refs;
    uint32_t                             bar_cnt;
    uint32_t                             bar_cap;
    uint32_t                             bar_ref_cnt;
    uint32_t                             bar_ref_cap;
    D3D12_RENDER_PASS_RENDER_TARGET_DESC rp_rts[P_VKD3D_RPC_MAX_RTVS];
    D3D12_RENDER_PASS_DEPTH_STENCIL_DESC rp_ds;
    uint32_t                             rp_num_rt;
    uint8_t                              rp_has_ds;
    cl_stage_rp_resolve_t                rp_res[CL_STAGE_RP_SLOTS];
};

static void cl_stage_clear_bars(bs_vkd3d_cl_stage_t *st) {
    if (!st) return;
    for (uint32_t i = 0u; i < st->bar_ref_cnt; i++) bs_vkd3d_rpc_handle_unref(st->bar_refs[i]);
    st->bar_cnt     = 0u;
    st->bar_ref_cnt = 0u;
}

static void cl_stage_flush_bars(ID3D12GraphicsCommandList *cl, bs_vkd3d_cl_stage_t *st) {
    if (!st) return;
    if (cl && st->bar_cnt > 0u) {
        ID3D12GraphicsCommandList_ResourceBarrier(cl, st->bar_cnt, st->bars);
    }
    cl_stage_clear_bars(st);
}

static void cl_stage_clear_rp(bs_vkd3d_cl_stage_t *st) {
    if (!st) return;
    for (uint32_t i = 0u; i < CL_STAGE_RP_SLOTS; i++) {
        bs_vkd3d_rpc_handle_unref(st->rp_res[i].src);
        bs_vkd3d_rpc_handle_unref(st->rp_res[i].dst);
        st->rp_res[i].src     = NULL;
        st->rp_res[i].dst     = NULL;
        st->rp_res[i].active  = 0u;
        st->rp_res[i].sub_cnt = 0u;
    }
    st->rp_num_rt = 0u;
    st->rp_has_ds = 0u;
}

bs_vkd3d_cl_stage_t *bs_vkd3d_cl_stage_create(void) {
    bs_vkd3d_cl_stage_t *st = (bs_vkd3d_cl_stage_t *)calloc(1u, sizeof(*st));
    if (st) st->refs = 1u;
    return st;
}

void bs_vkd3d_cl_stage_addref(bs_vkd3d_cl_stage_t *st) {
    if (st) __atomic_add_fetch(&st->refs, 1u, __ATOMIC_RELAXED);
}

void bs_vkd3d_cl_stage_clear(bs_vkd3d_cl_stage_t *st) {
    cl_stage_clear_bars(st);
    cl_stage_clear_rp(st);
}

void bs_vkd3d_cl_stage_unref(bs_vkd3d_cl_stage_t *st) {
    if (!st) return;
    if (__atomic_sub_fetch(&st->refs, 1u, __ATOMIC_ACQ_REL) == 0u) {
        bs_vkd3d_cl_stage_clear(st);
        free(st->bars);
        free(st->bar_refs);
        for (uint32_t i = 0u; i < CL_STAGE_RP_SLOTS; i++) free(st->rp_res[i].subs);
        free(st);
    }
}

static int cl_stage_push_barrier(ID3D12GraphicsCommandList *cl, bs_vkd3d_cl_stage_t *st,
                                 const D3D12_RESOURCE_BARRIER *b, ID3D12Resource *ra,
                                 ID3D12Resource *rb, uint32_t raw_flags) {
    int defer = (raw_flags & P_VKD3D_BARRIER_DEFER_BIT) != 0u;
    if (!defer && st->bar_cnt == 0u) {
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, b);
        bs_vkd3d_rpc_handle_unref(rb);
        bs_vkd3d_rpc_handle_unref(ra);
        return BS_FORGE_OK;
    }
    if (st->bar_cnt >= st->bar_cap) {
        uint32_t ncap = st->bar_cap ? (st->bar_cap * 2u) : 16u;
        D3D12_RESOURCE_BARRIER *nb = (D3D12_RESOURCE_BARRIER *)realloc(st->bars, (size_t)ncap * sizeof(*nb));
        if (!nb) {
            bs_vkd3d_rpc_handle_unref(rb); bs_vkd3d_rpc_handle_unref(ra);
            if (!defer) cl_stage_flush_bars(cl, st);
            return BS_FORGE_ERR_INVALID;
        }
        st->bars    = nb;
        st->bar_cap = ncap;
    }
    uint32_t add_refs = (ra ? 1u : 0u) + (rb ? 1u : 0u);
    if (st->bar_ref_cnt + add_refs > st->bar_ref_cap) {
        uint32_t ncap = st->bar_ref_cap ? (st->bar_ref_cap * 2u) : 32u;
        while (ncap < st->bar_ref_cnt + add_refs) ncap *= 2u;
        ID3D12Resource **nr = (ID3D12Resource **)realloc(st->bar_refs, (size_t)ncap * sizeof(*nr));
        if (!nr) {
            bs_vkd3d_rpc_handle_unref(rb); bs_vkd3d_rpc_handle_unref(ra);
            if (!defer) cl_stage_flush_bars(cl, st);
            return BS_FORGE_ERR_INVALID;
        }
        st->bar_refs    = nr;
        st->bar_ref_cap = ncap;
    }
    st->bars[st->bar_cnt++] = *b;
    if (ra) st->bar_refs[st->bar_ref_cnt++] = ra;
    if (rb) st->bar_refs[st->bar_ref_cnt++] = rb;
    if (!defer) {
        cl_stage_flush_bars(cl, st);
    }
    return BS_FORGE_OK;
}

static ID3D12GraphicsCommandList *acq_cl(void *vctx, uint64_t h) {
    return (ID3D12GraphicsCommandList *)bs_vkd3d_rpc_handle_acquire(
        (bs_vkd3d_rpc_t *)vctx, h, BS_VKD3D_OBJ_CMDLIST);
}

static int op_cmd_reset(void *vctx, uint64_t cl_h, uint64_t alloc_h, uint64_t init_pso_h) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire(r, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    ID3D12CommandAllocator *al = (ID3D12CommandAllocator *)bs_vkd3d_rpc_handle_acquire(r, alloc_h, BS_VKD3D_OBJ_ALLOCATOR);
    ID3D12PipelineState *pso = init_pso_h ? (ID3D12PipelineState *)bs_vkd3d_rpc_handle_acquire(r, init_pso_h, BS_VKD3D_OBJ_PSO) : NULL;
    if (st) bs_vkd3d_cl_stage_clear(st);
    HRESULT hr = (cl && al && (!init_pso_h || pso)) ? ID3D12GraphicsCommandList_Reset(cl, al, pso) : E_INVALIDARG;
    bs_vkd3d_rpc_handle_unref(pso); bs_vkd3d_rpc_handle_unref(al);
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
    return SUCCEEDED(hr) ? BS_FORGE_OK : BS_FORGE_ERR_INVALID;
}

static int op_cmd_close(void *vctx, uint64_t cl_h) {
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire((bs_vkd3d_rpc_t *)vctx, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    if (!cl || !st) { bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    cl_stage_flush_bars(cl, st);
    cl_stage_clear_rp(st);
    HRESULT hr = ID3D12GraphicsCommandList_Close(cl);
    bs_vkd3d_cl_stage_unref(st);
    bs_vkd3d_rpc_handle_unref(cl);
    return SUCCEEDED(hr) ? BS_FORGE_OK : BS_FORGE_ERR_INVALID;
}

static int op_cmd_barrier_transition(void *vctx, uint64_t cl_h, uint64_t res_h,
                                     uint32_t subres, uint32_t before, uint32_t after, uint32_t flags) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire(r, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !st || !res) {
        if (st && !(flags & P_VKD3D_BARRIER_DEFER_BIT)) cl_stage_flush_bars(cl, st);
        bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Flags = (D3D12_RESOURCE_BARRIER_FLAGS)(flags & ~P_VKD3D_BARRIER_DEFER_BIT);
    b.Transition.pResource = res; b.Transition.Subresource = subres;
    b.Transition.StateBefore = (D3D12_RESOURCE_STATES)before; b.Transition.StateAfter = (D3D12_RESOURCE_STATES)after;
    int rc = cl_stage_push_barrier(cl, st, &b, res, NULL, flags);
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
    return rc;
}

static int op_cmd_barrier_uav(void *vctx, uint64_t cl_h, uint64_t res_h, uint32_t flags) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire(r, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    ID3D12Resource *res = res_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!cl || !st || (res_h && !res)) {
        if (st && !(flags & P_VKD3D_BARRIER_DEFER_BIT)) cl_stage_flush_bars(cl, st);
        bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.Flags = (D3D12_RESOURCE_BARRIER_FLAGS)(flags & ~P_VKD3D_BARRIER_DEFER_BIT);
    b.UAV.pResource = res;
    int rc = cl_stage_push_barrier(cl, st, &b, res, NULL, flags);
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
    return rc;
}

static int op_cmd_barrier_aliasing(void *vctx, uint64_t cl_h, uint64_t before_h,
                                   uint64_t after_h, uint32_t flags) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire(r, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    ID3D12Resource *ra = before_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, before_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    ID3D12Resource *rb = after_h  ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, after_h,  BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!cl || !st || (before_h && !ra) || (after_h && !rb)) {
        if (st && !(flags & P_VKD3D_BARRIER_DEFER_BIT)) cl_stage_flush_bars(cl, st);
        bs_vkd3d_rpc_handle_unref(rb); bs_vkd3d_rpc_handle_unref(ra);
        bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    b.Flags = (D3D12_RESOURCE_BARRIER_FLAGS)(flags & ~P_VKD3D_BARRIER_DEFER_BIT);
    b.Aliasing.pResourceBefore = ra;
    b.Aliasing.pResourceAfter  = rb;
    int rc = cl_stage_push_barrier(cl, st, &b, ra, rb, flags);
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
    return rc;
}

static int op_cmd_set_pso(void *vctx, uint64_t cl_h, uint64_t pso_h) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12PipelineState *pso = (ID3D12PipelineState *)bs_vkd3d_rpc_handle_acquire(r, pso_h, BS_VKD3D_OBJ_PSO);
    if (!cl || !pso) { bs_vkd3d_rpc_handle_unref(pso); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    ID3D12GraphicsCommandList_SetPipelineState(cl, pso);
    bs_vkd3d_rpc_handle_unref(pso); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_root_sig(void *vctx, uint64_t cl_h, uint32_t is_compute, uint64_t rs_h) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12RootSignature *rs = rs_h ? (ID3D12RootSignature *)bs_vkd3d_rpc_handle_acquire(r, rs_h, BS_VKD3D_OBJ_ROOT_SIG) : NULL;
    if (!cl || (rs_h && !rs)) { bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    if (is_compute) ID3D12GraphicsCommandList_SetComputeRootSignature(cl, rs);
    else            ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, rs);
    bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_desc_heaps(void *vctx, uint64_t cl_h, uint32_t count, uint64_t h0, uint64_t h1) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (count > 2u) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    uint64_t hs[2] = { h0, h1 };
    ID3D12DescriptorHeap *dh[2] = { NULL, NULL };
    for (uint32_t i = 0u; i < count; i++) {
        dh[i] = (ID3D12DescriptorHeap *)bs_vkd3d_rpc_handle_acquire(r, hs[i], BS_VKD3D_OBJ_DESC_HEAP);
        if (!dh[i]) {
            if (i > 0u) bs_vkd3d_rpc_handle_unref(dh[0]);
            bs_vkd3d_rpc_handle_unref(cl);
            return BS_FORGE_ERR_INVALID;
        }
    }
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, count, dh);
    for (uint32_t i = 0u; i < count; i++) bs_vkd3d_rpc_handle_unref(dh[i]);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_root_view(void *vctx, uint64_t cl_h, uint32_t is_compute, uint32_t kind,
                                uint32_t root_idx, uint64_t gpu_va) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl || kind > P_VKD3D_ROOT_VIEW_UAV) { bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    if (is_compute) {
        if (kind == P_VKD3D_ROOT_VIEW_CBV)      ID3D12GraphicsCommandList_SetComputeRootConstantBufferView(cl, root_idx, gpu_va);
        else if (kind == P_VKD3D_ROOT_VIEW_SRV) ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(cl, root_idx, gpu_va);
        else                                    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(cl, root_idx, gpu_va);
    } else {
        if (kind == P_VKD3D_ROOT_VIEW_CBV)      ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(cl, root_idx, gpu_va);
        else if (kind == P_VKD3D_ROOT_VIEW_SRV) ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(cl, root_idx, gpu_va);
        else                                    ID3D12GraphicsCommandList_SetGraphicsRootUnorderedAccessView(cl, root_idx, gpu_va);
    }
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_root_table(void *vctx, uint64_t cl_h, uint32_t is_compute, uint32_t root_idx, uint64_t gpu_h) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_GPU_DESCRIPTOR_HANDLE gh = { gpu_h };
    if (is_compute) ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(cl, root_idx, gh);
    else            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, root_idx, gh);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_ia_set_topology(void *vctx, uint64_t cl_h, uint32_t topo) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, (D3D12_PRIMITIVE_TOPOLOGY)topo);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_ia_set_vb1(void *vctx, uint64_t cl_h, uint32_t slot, uint64_t loc, uint32_t size, uint32_t stride) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_VERTEX_BUFFER_VIEW v = { loc, size, stride };
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, slot, 1u, &v);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_ia_set_ib(void *vctx, uint64_t cl_h, uint32_t has_ib, uint64_t loc, uint32_t size, uint32_t fmt) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_INDEX_BUFFER_VIEW v = { loc, size, (DXGI_FORMAT)fmt };
    ID3D12GraphicsCommandList_IASetIndexBuffer(cl, has_ib ? &v : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_rs_set_vp1(void *vctx, uint64_t cl_h, float x, float y, float w, float h, float min_d, float max_d) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_VIEWPORT vp = { x, y, w, h, min_d, max_d };
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_rs_set_vps_n(void *vctx, uint64_t cl_h, const void *vps, uint32_t count, int32_t *out_ret) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl || count > RPC_MAX_VIEWPORTS) { bs_vkd3d_rpc_handle_unref(cl); *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    ID3D12GraphicsCommandList_RSSetViewports(cl, count, count ? (const D3D12_VIEWPORT *)vps : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_cmd_rs_set_sc1(void *vctx, uint64_t cl_h, int32_t left, int32_t top, int32_t right, int32_t bottom) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_RECT rc = { left, top, right, bottom };
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &rc);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_rs_set_scs_n(void *vctx, uint64_t cl_h, const void *rects, uint32_t count, int32_t *out_ret) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl || count > RPC_MAX_SCISSORS) { bs_vkd3d_rpc_handle_unref(cl); *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, count, count ? (const D3D12_RECT *)rects : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_cmd_om_set_rt1(void *vctx, uint64_t cl_h, uint32_t has_rtv, uint64_t rtv, uint32_t has_dsv, uint64_t dsv) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_CPU_DESCRIPTOR_HANDLE rh = { (SIZE_T)rtv }, dh = { (SIZE_T)dsv };
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, has_rtv ? 1u : 0u, has_rtv ? &rh : NULL, FALSE, has_dsv ? &dh : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_om_blend(void *vctx, uint64_t cl_h, float r, float g, float b, float a) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    const float bf[4] = { r, g, b, a };
    ID3D12GraphicsCommandList_OMSetBlendFactor(cl, bf);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_om_stencil(void *vctx, uint64_t cl_h, uint32_t ref) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList_OMSetStencilRef(cl, ref);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_clear_rtv(void *vctx, uint64_t cl_h, uint64_t rtv, float r, float g, float b, float a) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_CPU_DESCRIPTOR_HANDLE rh = { (SIZE_T)rtv };
    const float rgba[4] = { r, g, b, a };
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rh, rgba, 0u, NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_clear_rtv_rects(void *vctx, uint64_t cl_h, uint64_t rtv, float r, float g, float b, float a,
                                  const void *rects, uint32_t num_rects, int32_t *out_ret) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl || num_rects > RPC_MAX_CLEAR_RECTS) { bs_vkd3d_rpc_handle_unref(cl); *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    D3D12_CPU_DESCRIPTOR_HANDLE rh = { (SIZE_T)rtv };
    const float rgba[4] = { r, g, b, a };
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rh, rgba, num_rects, num_rects ? (const D3D12_RECT *)rects : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_cmd_clear_dsv(void *vctx, uint64_t cl_h, uint64_t dsv, uint32_t flags, float depth, uint32_t stencil) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    D3D12_CPU_DESCRIPTOR_HANDLE dh = { (SIZE_T)dsv };
    ID3D12GraphicsCommandList_ClearDepthStencilView(cl, dh, (D3D12_CLEAR_FLAGS)flags, depth, (UINT8)(stencil & 0xFFu), 0u, NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_draw(void *vctx, uint64_t cl_h, uint32_t vcnt, uint32_t icnt, uint32_t sv, uint32_t si) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList_DrawInstanced(cl, vcnt, icnt, sv, si);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_draw_indexed(void *vctx, uint64_t cl_h, uint32_t icnt, uint32_t inst, uint32_t si, int32_t bv, uint32_t sinst) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList_DrawIndexedInstanced(cl, icnt, inst, si, bv, sinst);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_dispatch(void *vctx, uint64_t cl_h, uint32_t x, uint32_t y, uint32_t z) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList_Dispatch(cl, x, y, z);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_exec_indirect(void *vctx, uint64_t cl_h, uint64_t csig_h, uint32_t max_cnt,
                                uint64_t arg_h, uint64_t arg_off, uint64_t cnt_h, uint64_t cnt_off) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12CommandSignature *csig = (ID3D12CommandSignature *)bs_vkd3d_rpc_handle_acquire(r, csig_h, BS_VKD3D_OBJ_CMD_SIG);
    ID3D12Resource *arg = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, arg_h, BS_VKD3D_OBJ_RESOURCE);
    ID3D12Resource *cnt = cnt_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, cnt_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!cl || !csig || !arg || (cnt_h && !cnt)) {
        bs_vkd3d_rpc_handle_unref(cnt); bs_vkd3d_rpc_handle_unref(arg);
        bs_vkd3d_rpc_handle_unref(csig); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    ID3D12GraphicsCommandList_ExecuteIndirect(cl, csig, max_cnt, arg, arg_off, cnt, cnt_off);
    bs_vkd3d_rpc_handle_unref(cnt); bs_vkd3d_rpc_handle_unref(arg);
    bs_vkd3d_rpc_handle_unref(csig); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_copy_buf(void *vctx, uint64_t cl_h, uint64_t dst_h, uint64_t dst_off,
                           uint64_t src_h, uint64_t src_off, uint64_t bytes) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *dst = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dst_h, BS_VKD3D_OBJ_RESOURCE);
    ID3D12Resource *src = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, src_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !dst || !src) {
        bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    ID3D12GraphicsCommandList_CopyBufferRegion(cl, dst, dst_off, src, src_off, bytes);
    bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_copy_res(void *vctx, uint64_t cl_h, uint64_t dst_h, uint64_t src_h) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *dst = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dst_h, BS_VKD3D_OBJ_RESOURCE);
    ID3D12Resource *src = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, src_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !dst || !src) {
        bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    ID3D12GraphicsCommandList_CopyResource(cl, dst, src);
    bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static void fill_tex_loc(const p_vkd3d_rpc_tex_loc_t *w, ID3D12Resource *res, D3D12_TEXTURE_COPY_LOCATION *out) {
    memset(out, 0, sizeof(*out));
    out->pResource = res;
    out->Type      = (D3D12_TEXTURE_COPY_TYPE)w->type;
    if (w->type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT) {
        out->PlacedFootprint.Offset             = w->footprint_offset;
        out->PlacedFootprint.Footprint.Format   = (DXGI_FORMAT)w->footprint_format;
        out->PlacedFootprint.Footprint.Width    = w->footprint_width;
        out->PlacedFootprint.Footprint.Height   = w->footprint_height;
        out->PlacedFootprint.Footprint.Depth    = w->footprint_depth;
        out->PlacedFootprint.Footprint.RowPitch = w->footprint_row_pitch;
    } else {
        out->SubresourceIndex = w->subresource_index;
    }
}

static int op_cmd_copy_tex(void *vctx, uint64_t cl_h, const void *dst_loc, uint32_t dx,
                           uint32_t dy, uint32_t dz, const void *src_loc, const void *src_box,
                           int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!dst_loc || !src_loc) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    p_vkd3d_rpc_tex_loc_t dw, sw;
    memcpy(&dw, dst_loc, sizeof(dw));
    memcpy(&sw, src_loc, sizeof(sw));
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *dr = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dw.res_h, BS_VKD3D_OBJ_RESOURCE);
    ID3D12Resource *sr = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, sw.res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !dr || !sr) {
        bs_vkd3d_rpc_handle_unref(sr); bs_vkd3d_rpc_handle_unref(dr); bs_vkd3d_rpc_handle_unref(cl);
        *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK;
    }
    D3D12_TEXTURE_COPY_LOCATION dloc, sloc;
    fill_tex_loc(&dw, dr, &dloc);
    fill_tex_loc(&sw, sr, &sloc);
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dloc, dx, dy, dz, &sloc, (const D3D12_BOX *)src_box);
    bs_vkd3d_rpc_handle_unref(sr); bs_vkd3d_rpc_handle_unref(dr); bs_vkd3d_rpc_handle_unref(cl);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_cmd_resolve(void *vctx, uint64_t cl_h, uint64_t dst_h, uint32_t dst_sub,
                          uint64_t src_h, uint32_t src_sub, uint32_t fmt) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *dst = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dst_h, BS_VKD3D_OBJ_RESOURCE);
    ID3D12Resource *src = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, src_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !dst || !src) {
        bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    ID3D12GraphicsCommandList_ResolveSubresource(cl, dst, dst_sub, src, src_sub, (DXGI_FORMAT)fmt);
    bs_vkd3d_rpc_handle_unref(src); bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_begin_query(void *vctx, uint64_t cl_h, uint64_t qh_h, uint32_t type, uint32_t index) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12QueryHeap *qh = (ID3D12QueryHeap *)bs_vkd3d_rpc_handle_acquire(r, qh_h, BS_VKD3D_OBJ_QUERY_HEAP);
    if (!cl || !qh) { bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    ID3D12GraphicsCommandList_BeginQuery(cl, qh, (D3D12_QUERY_TYPE)type, index);
    bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_end_query(void *vctx, uint64_t cl_h, uint64_t qh_h, uint32_t type, uint32_t index) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12QueryHeap *qh = (ID3D12QueryHeap *)bs_vkd3d_rpc_handle_acquire(r, qh_h, BS_VKD3D_OBJ_QUERY_HEAP);
    if (!cl || !qh) { bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    ID3D12GraphicsCommandList_EndQuery(cl, qh, (D3D12_QUERY_TYPE)type, index);
    bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_resolve_query(void *vctx, uint64_t cl_h, uint64_t qh_h, uint32_t type,
                                uint32_t start_idx, uint32_t count, uint64_t dst_h, uint64_t dst_off) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12QueryHeap *qh = (ID3D12QueryHeap *)bs_vkd3d_rpc_handle_acquire(r, qh_h, BS_VKD3D_OBJ_QUERY_HEAP);
    ID3D12Resource *dst = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dst_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !qh || !dst) {
        bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl);
        return BS_FORGE_ERR_INVALID;
    }
    ID3D12GraphicsCommandList_ResolveQueryData(cl, qh, (D3D12_QUERY_TYPE)type, start_idx, count, dst, dst_off);
    bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(qh); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_clear_uav_u(void *vctx, uint64_t cl_h, uint64_t gpu_h, uint64_t cpu_h, uint64_t res_h,
                              uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !res) { bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    D3D12_GPU_DESCRIPTOR_HANDLE gh = { gpu_h };
    D3D12_CPU_DESCRIPTOR_HANDLE ch = { (SIZE_T)cpu_h };
    const UINT vals[4] = { v0, v1, v2, v3 };
    ID3D12GraphicsCommandList_ClearUnorderedAccessViewUint(cl, gh, ch, res, vals, 0u, NULL);
    bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_clear_uav_f(void *vctx, uint64_t cl_h, uint64_t gpu_h, uint64_t cpu_h, uint64_t res_h,
                              float v0, float v1, float v2, float v3) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !res) { bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    D3D12_GPU_DESCRIPTOR_HANDLE gh = { gpu_h };
    D3D12_CPU_DESCRIPTOR_HANDLE ch = { (SIZE_T)cpu_h };
    const float vals[4] = { v0, v1, v2, v3 };
    ID3D12GraphicsCommandList_ClearUnorderedAccessViewFloat(cl, gh, ch, res, vals, 0u, NULL);
    bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_predication(void *vctx, uint64_t cl_h, uint64_t buf_h, uint64_t aligned_off, uint32_t op) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *buf = buf_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, buf_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!cl || (buf_h && !buf)) { bs_vkd3d_rpc_handle_unref(buf); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    ID3D12GraphicsCommandList_SetPredication(cl, buf, aligned_off, (D3D12_PREDICATION_OP)op);
    bs_vkd3d_rpc_handle_unref(buf); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_om_depth_bounds(void *vctx, uint64_t cl_h, float min_d, float max_d) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList1 *cl1 = NULL;
    if (SUCCEEDED(ID3D12GraphicsCommandList_QueryInterface(cl, &IID_ID3D12GraphicsCommandList1, (void **)&cl1)) && cl1) {
        ID3D12GraphicsCommandList1_OMSetDepthBounds(cl1, min_d, max_d);
        ID3D12GraphicsCommandList1_Release(cl1);
    }
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_exec_bundle(void *vctx, uint64_t cl_h, uint64_t bundle_h) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12GraphicsCommandList *bd = acq_cl(vctx, bundle_h);
    if (!cl || !bd) { bs_vkd3d_rpc_handle_unref(bd); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    ID3D12GraphicsCommandList_ExecuteBundle(cl, bd);
    bs_vkd3d_rpc_handle_unref(bd); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_write_buf_imm1(void *vctx, uint64_t cl_h, uint64_t dst_va,
                                 uint32_t value, uint32_t mode) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList2 *cl2 = NULL;
    if (SUCCEEDED(ID3D12GraphicsCommandList_QueryInterface(cl, &IID_ID3D12GraphicsCommandList2, (void **)&cl2)) && cl2) {
        D3D12_WRITEBUFFERIMMEDIATE_PARAMETER p = { dst_va, value };
        D3D12_WRITEBUFFERIMMEDIATE_MODE m = (D3D12_WRITEBUFFERIMMEDIATE_MODE)mode;
        ID3D12GraphicsCommandList2_WriteBufferImmediate(cl2, 1u, &p, &m);
        ID3D12GraphicsCommandList2_Release(cl2);
    }
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_set_root_consts8(void *vctx, uint64_t cl_h, uint32_t meta,
                                   uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3,
                                   uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    uint32_t is_compute = meta & 1u;
    uint32_t cnt        = (meta >> 4u) & 0xFu;
    uint32_t root_idx   = (meta >> 8u) & 0xFFu;
    uint32_t dst_off    = (meta >> 16u) & 0xFFFFu;
    if (!cl || cnt == 0u || cnt > 8u) { bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    const UINT vals[8] = { v0, v1, v2, v3, v4, v5, v6, v7 };
    if (is_compute) ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, root_idx, cnt, vals, dst_off);
    else            ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(cl, root_idx, cnt, vals, dst_off);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_om_set_rts8(void *vctx, uint64_t cl_h, uint32_t meta,
                              uint64_t r0, uint64_t r1, uint64_t r2, uint64_t r3,
                              uint64_t r4, uint64_t r5, uint64_t r6, uint64_t r7, uint64_t dsv) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    uint32_t num_rtvs     = meta & 0xFu;
    uint32_t single_range = (meta & P_VKD3D_OM_RTS_SINGLE_RANGE_BIT) != 0u;
    uint32_t has_dsv      = (meta & P_VKD3D_OM_RTS_HAS_DSV_BIT) != 0u;
    if (!cl || num_rtvs > P_VKD3D_RPC_MAX_RTVS) { bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[8] = {
        { (SIZE_T)r0 }, { (SIZE_T)r1 }, { (SIZE_T)r2 }, { (SIZE_T)r3 },
        { (SIZE_T)r4 }, { (SIZE_T)r5 }, { (SIZE_T)r6 }, { (SIZE_T)r7 }
    };
    D3D12_CPU_DESCRIPTOR_HANDLE dh = { (SIZE_T)dsv };
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, num_rtvs, num_rtvs ? rtvs : NULL,
                                                 single_range ? TRUE : FALSE, has_dsv ? &dh : NULL);
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_discard_res(void *vctx, uint64_t cl_h, uint64_t res_h,
                              uint32_t has_region, uint32_t first_sub, uint32_t num_sub) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!cl || !res) { bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    D3D12_DISCARD_REGION reg = { 0u, NULL, first_sub, num_sub };
    ID3D12GraphicsCommandList_DiscardResource(cl, res, has_region ? &reg : NULL);
    bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_begin_rp_rt(void *vctx, uint64_t cl_h, uint32_t slot_meta, uint64_t cpu_h,
                              uint32_t clear_fmt, float c0, float c1, float c2, float c3) {
    uint32_t slot = slot_meta & 0xFu;
    if (slot >= P_VKD3D_RPC_MAX_RTVS) return BS_FORGE_ERR_INVALID;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire((bs_vkd3d_rpc_t *)vctx, cl_h, &cl_v);
    if (!st) { bs_vkd3d_rpc_handle_unref(cl_v); return BS_FORGE_ERR_INVALID; }
    D3D12_RENDER_PASS_RENDER_TARGET_DESC *rt = &st->rp_rts[slot];
    memset(rt, 0, sizeof(*rt));
    rt->cpuDescriptor.ptr    = (SIZE_T)cpu_h;
    rt->BeginningAccess.Type = (D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE)((slot_meta >> 4u) & 0xFu);
    rt->BeginningAccess.Clear.ClearValue.Format   = (DXGI_FORMAT)clear_fmt;
    rt->BeginningAccess.Clear.ClearValue.Color[0] = c0;
    rt->BeginningAccess.Clear.ClearValue.Color[1] = c1;
    rt->BeginningAccess.Clear.ClearValue.Color[2] = c2;
    rt->BeginningAccess.Clear.ClearValue.Color[3] = c3;
    rt->EndingAccess.Type = (D3D12_RENDER_PASS_ENDING_ACCESS_TYPE)((slot_meta >> 8u) & 0xFu);
    if (slot + 1u > st->rp_num_rt) st->rp_num_rt = slot + 1u;
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
    return BS_FORGE_OK;
}

static int op_cmd_begin_rp_ds(void *vctx, uint64_t cl_h, uint32_t types_meta, uint64_t cpu_h,
                              uint32_t clear_fmt, float depth, uint32_t stencil) {
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire((bs_vkd3d_rpc_t *)vctx, cl_h, &cl_v);
    if (!st) { bs_vkd3d_rpc_handle_unref(cl_v); return BS_FORGE_ERR_INVALID; }
    memset(&st->rp_ds, 0, sizeof(st->rp_ds));
    st->rp_ds.cpuDescriptor.ptr        = (SIZE_T)cpu_h;
    st->rp_ds.DepthBeginningAccess.Type   = (D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE)(types_meta & 0xFu);
    st->rp_ds.StencilBeginningAccess.Type = (D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE)((types_meta >> 4u) & 0xFu);
    st->rp_ds.DepthEndingAccess.Type      = (D3D12_RENDER_PASS_ENDING_ACCESS_TYPE)((types_meta >> 8u) & 0xFu);
    st->rp_ds.StencilEndingAccess.Type    = (D3D12_RENDER_PASS_ENDING_ACCESS_TYPE)((types_meta >> 12u) & 0xFu);
    st->rp_ds.DepthBeginningAccess.Clear.ClearValue.Format                = (DXGI_FORMAT)clear_fmt;
    st->rp_ds.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth    = depth;
    st->rp_ds.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Stencil  = (UINT8)(stencil & 0xFFu);
    st->rp_ds.StencilBeginningAccess.Clear.ClearValue.Format              = (DXGI_FORMAT)clear_fmt;
    st->rp_ds.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Depth  = depth;
    st->rp_ds.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil = (UINT8)(stencil & 0xFFu);
    st->rp_has_ds = 1u;
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
    return BS_FORGE_OK;
}

static int op_cmd_begin_rp_resolve(void *vctx, uint64_t cl_h, uint32_t slot_meta, uint64_t src_h,
                                   uint64_t dst_h, uint32_t fmt, uint32_t mode, uint32_t sub_count) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    uint32_t slot = slot_meta & 0xFu;
    if (slot >= CL_STAGE_RP_SLOTS) return BS_FORGE_ERR_INVALID;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire(r, cl_h, &cl_v);
    ID3D12Resource *src = src_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, src_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    ID3D12Resource *dst = dst_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, dst_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!st || (src_h && !src) || (dst_h && !dst)) {
        bs_vkd3d_rpc_handle_unref(dst); bs_vkd3d_rpc_handle_unref(src);
        bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
        return BS_FORGE_ERR_INVALID;
    }
    cl_stage_rp_resolve_t *rr = &st->rp_res[slot];
    bs_vkd3d_rpc_handle_unref(rr->src);
    bs_vkd3d_rpc_handle_unref(rr->dst);
    rr->src      = src;
    rr->dst      = dst;
    rr->fmt      = (DXGI_FORMAT)fmt;
    rr->mode     = (D3D12_RESOLVE_MODE)mode;
    rr->preserve = (slot_meta & P_VKD3D_RP_RESOLVE_PRESERVE_BIT) ? TRUE : FALSE;
    rr->sub_cnt  = 0u;
    rr->active   = 1u;
    if (sub_count > rr->sub_cap && sub_count <= CL_STAGE_MAX_SUBS) {
        D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *ns =
            (D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *)realloc(
                rr->subs, (size_t)sub_count * sizeof(*ns));
        if (ns) { rr->subs = ns; rr->sub_cap = sub_count; }
    }
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
    return BS_FORGE_OK;
}

static int op_cmd_begin_rp_resolve_sub(void *vctx, uint64_t cl_h, uint32_t slot, uint32_t src_sub,
                                       uint32_t dst_sub, uint32_t dst_x, uint32_t dst_y,
                                       int32_t l, int32_t t, int32_t r_px, int32_t b_px) {
    if (slot >= CL_STAGE_RP_SLOTS) return BS_FORGE_ERR_INVALID;
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire((bs_vkd3d_rpc_t *)vctx, cl_h, &cl_v);
    if (!st || !st->rp_res[slot].active || st->rp_res[slot].sub_cnt >= CL_STAGE_MAX_SUBS) {
        bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
        return BS_FORGE_ERR_INVALID;
    }
    cl_stage_rp_resolve_t *rr = &st->rp_res[slot];
    if (rr->sub_cnt >= rr->sub_cap) {
        uint32_t ncap = rr->sub_cap ? (rr->sub_cap * 2u) : 4u;
        if (ncap > CL_STAGE_MAX_SUBS) ncap = CL_STAGE_MAX_SUBS;
        D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *ns =
            (D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *)realloc(
                rr->subs, (size_t)ncap * sizeof(*ns));
        if (!ns) { bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v); return BS_FORGE_ERR_INVALID; }
        rr->subs = ns; rr->sub_cap = ncap;
    }
    D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *sp = &rr->subs[rr->sub_cnt++];
    sp->SrcSubresource = src_sub; sp->DstSubresource = dst_sub;
    sp->DstX = dst_x; sp->DstY = dst_y;
    sp->SrcRect.left = l; sp->SrcRect.top = t; sp->SrcRect.right = r_px; sp->SrcRect.bottom = b_px;
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl_v);
    return BS_FORGE_OK;
}

static void bind_rp_resolve(D3D12_RENDER_PASS_ENDING_ACCESS *ea, const cl_stage_rp_resolve_t *rr) {
    if (!ea || !rr || !rr->active || ea->Type != D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE) return;
    ea->Resolve.pSrcResource           = rr->src;
    ea->Resolve.pDstResource           = rr->dst;
    ea->Resolve.SubresourceCount       = rr->sub_cnt;
    ea->Resolve.pSubresourceParameters = rr->sub_cnt ? rr->subs : NULL;
    ea->Resolve.Format                 = rr->fmt;
    ea->Resolve.ResolveMode            = rr->mode;
    ea->Resolve.PreserveResolveSource  = rr->preserve;
}

static int op_cmd_begin_rp_commit(void *vctx, uint64_t cl_h, uint32_t flags) {
    void *cl_v = NULL;
    bs_vkd3d_cl_stage_t *st = bs_vkd3d_rpc_cl_stage_acquire((bs_vkd3d_rpc_t *)vctx, cl_h, &cl_v);
    ID3D12GraphicsCommandList *cl = (ID3D12GraphicsCommandList *)cl_v;
    if (!cl || !st) { bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl); return BS_FORGE_ERR_INVALID; }
    for (uint32_t i = 0u; i < st->rp_num_rt && i < P_VKD3D_RPC_MAX_RTVS; i++) {
        bind_rp_resolve(&st->rp_rts[i].EndingAccess, &st->rp_res[i]);
    }
    if (st->rp_has_ds) {
        bind_rp_resolve(&st->rp_ds.DepthEndingAccess, &st->rp_res[P_VKD3D_RP_RESOLVE_SLOT_DEPTH]);
        bind_rp_resolve(&st->rp_ds.StencilEndingAccess, &st->rp_res[P_VKD3D_RP_RESOLVE_SLOT_STENCIL]);
    }
    ID3D12GraphicsCommandList4 *cl4 = NULL;
    if (SUCCEEDED(ID3D12GraphicsCommandList_QueryInterface(cl, &IID_ID3D12GraphicsCommandList4, (void **)&cl4)) && cl4) {
        ID3D12GraphicsCommandList4_BeginRenderPass(cl4, st->rp_num_rt,
                                                   st->rp_num_rt ? st->rp_rts : NULL,
                                                   st->rp_has_ds ? &st->rp_ds : NULL,
                                                   (D3D12_RENDER_PASS_FLAGS)flags);
        ID3D12GraphicsCommandList4_Release(cl4);
    }
    cl_stage_clear_rp(st);
    bs_vkd3d_cl_stage_unref(st); bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

static int op_cmd_end_rp(void *vctx, uint64_t cl_h) {
    ID3D12GraphicsCommandList *cl = acq_cl(vctx, cl_h);
    if (!cl) return BS_FORGE_ERR_INVALID;
    ID3D12GraphicsCommandList4 *cl4 = NULL;
    if (SUCCEEDED(ID3D12GraphicsCommandList_QueryInterface(cl, &IID_ID3D12GraphicsCommandList4, (void **)&cl4)) && cl4) {
        ID3D12GraphicsCommandList4_EndRenderPass(cl4);
        ID3D12GraphicsCommandList4_Release(cl4);
    }
    bs_vkd3d_rpc_handle_unref(cl);
    return BS_FORGE_OK;
}

void bs_vkd3d_rpc_register_cmd_ops(p_vkd3d_wine_ops_t *o) {
    o->Vkd3dRpcCmdReset             = op_cmd_reset;
    o->Vkd3dRpcCmdClose             = op_cmd_close;
    o->Vkd3dRpcCmdBarrierTransition = op_cmd_barrier_transition;
    o->Vkd3dRpcCmdBarrierUav        = op_cmd_barrier_uav;
    o->Vkd3dRpcCmdSetPso            = op_cmd_set_pso;
    o->Vkd3dRpcCmdSetRootSig        = op_cmd_set_root_sig;
    o->Vkd3dRpcCmdSetDescHeaps      = op_cmd_set_desc_heaps;
    o->Vkd3dRpcCmdSetRootView       = op_cmd_set_root_view;
    o->Vkd3dRpcCmdSetRootTable      = op_cmd_set_root_table;
    o->Vkd3dRpcCmdIaSetTopology     = op_cmd_ia_set_topology;
    o->Vkd3dRpcCmdIaSetVb1          = op_cmd_ia_set_vb1;
    o->Vkd3dRpcCmdIaSetIb           = op_cmd_ia_set_ib;
    o->Vkd3dRpcCmdRsSetViewport1    = op_cmd_rs_set_vp1;
    o->Vkd3dRpcCmdRsSetViewportsN   = op_cmd_rs_set_vps_n;
    o->Vkd3dRpcCmdRsSetScissor1     = op_cmd_rs_set_sc1;
    o->Vkd3dRpcCmdRsSetScissorsN    = op_cmd_rs_set_scs_n;
    o->Vkd3dRpcCmdOmSetRt1          = op_cmd_om_set_rt1;
    o->Vkd3dRpcCmdOmSetBlendFactor  = op_cmd_om_blend;
    o->Vkd3dRpcCmdOmSetStencilRef   = op_cmd_om_stencil;
    o->Vkd3dRpcCmdClearRtv          = op_cmd_clear_rtv;
    o->Vkd3dRpcCmdClearRtvRects     = op_cmd_clear_rtv_rects;
    o->Vkd3dRpcCmdClearDsv          = op_cmd_clear_dsv;
    o->Vkd3dRpcCmdDrawInstanced     = op_cmd_draw;
    o->Vkd3dRpcCmdDrawIndexed       = op_cmd_draw_indexed;
    o->Vkd3dRpcCmdDispatch          = op_cmd_dispatch;
    o->Vkd3dRpcCmdExecIndirect      = op_cmd_exec_indirect;
    o->Vkd3dRpcCmdCopyBuffer        = op_cmd_copy_buf;
    o->Vkd3dRpcCmdCopyResource      = op_cmd_copy_res;
    o->Vkd3dRpcCmdCopyTexture       = op_cmd_copy_tex;
    o->Vkd3dRpcCmdResolveSubres     = op_cmd_resolve;
    o->Vkd3dRpcCmdBeginQuery        = op_cmd_begin_query;
    o->Vkd3dRpcCmdEndQuery          = op_cmd_end_query;
    o->Vkd3dRpcCmdResolveQuery      = op_cmd_resolve_query;
    o->Vkd3dRpcCmdClearUavUint      = op_cmd_clear_uav_u;
    o->Vkd3dRpcCmdClearUavFloat     = op_cmd_clear_uav_f;
    o->Vkd3dRpcCmdSetPredication    = op_cmd_set_predication;
    o->Vkd3dRpcCmdOmSetDepthBounds  = op_cmd_om_depth_bounds;
    o->Vkd3dRpcCmdExecBundle        = op_cmd_exec_bundle;
    o->Vkd3dRpcCmdWriteBufImm1      = op_cmd_write_buf_imm1;
    o->Vkd3dRpcCmdSetRootConsts8    = op_cmd_set_root_consts8;
    o->Vkd3dRpcCmdOmSetRts8         = op_cmd_om_set_rts8;
    o->Vkd3dRpcCmdBarrierAliasing   = op_cmd_barrier_aliasing;
    o->Vkd3dRpcCmdDiscardRes        = op_cmd_discard_res;
    o->Vkd3dRpcCmdBeginRpRt         = op_cmd_begin_rp_rt;
    o->Vkd3dRpcCmdBeginRpDs         = op_cmd_begin_rp_ds;
    o->Vkd3dRpcCmdBeginRpResolve    = op_cmd_begin_rp_resolve;
    o->Vkd3dRpcCmdBeginRpResolveSub = op_cmd_begin_rp_resolve_sub;
    o->Vkd3dRpcCmdBeginRpCommit     = op_cmd_begin_rp_commit;
    o->Vkd3dRpcCmdEndRp             = op_cmd_end_rp;
}

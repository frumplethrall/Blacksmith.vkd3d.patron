/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_cmdlist.c
 * Thin Win32 COM ID3D12GraphicsCommandList6 vtable routing hot commands
 * directly into bs-patron-winegen's 64 KiB auto-batched Vkd3dRpcCmd* ring.
 */
#include "d3d12_pe_internal.h"

static HRESULT STDMETHODCALLTYPE cl_get_priv(ID3D12GraphicsCommandList6 *This, REFGUID g,
                                             UINT *sz, void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE cl_set_priv(ID3D12GraphicsCommandList6 *This, REFGUID g,
                                             UINT sz, const void *d) {
    (void)This; (void)g; (void)sz; (void)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cl_set_priv_if(ID3D12GraphicsCommandList6 *This, REFGUID g,
                                                const IUnknown *d) {
    (void)This; (void)g; (void)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cl_set_name(ID3D12GraphicsCommandList6 *This, const WCHAR *n) {
    (void)This; (void)n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cl_qi(ID3D12GraphicsCommandList6 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D12Object) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceChild) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12CommandList) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList1) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList2) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList3) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList4) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList5) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12GraphicsCommandList6)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12GraphicsCommandList6", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE cl_addref(ID3D12GraphicsCommandList6 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_cmdlist_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE cl_release(ID3D12GraphicsCommandList6 *This) {
    d3d12_pe_cmdlist_t *c = (d3d12_pe_cmdlist_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&c->refcount);
    if (ref == 0u) {
        if (c->handle) (void)Vkd3dRpcReleaseObj(c->handle);
        d3d12_pe_device_release(c->dev);
        c->magic = 0u;
        bs_wine_patron_free(c);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE cl_get_dev(ID3D12GraphicsCommandList6 *This, REFIID riid, void **dev) {
    return d3d12_pe_device_get_child_ref(((d3d12_pe_cmdlist_t *)This)->dev, riid, dev);
}
static D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE cl_get_type(ID3D12GraphicsCommandList6 *This) {
    return ((d3d12_pe_cmdlist_t *)This)->type;
}

static HRESULT STDMETHODCALLTYPE cl_close(ID3D12GraphicsCommandList6 *This) {
    Vkd3dRpcCmdClose(((d3d12_pe_cmdlist_t *)This)->handle);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cl_reset(ID3D12GraphicsCommandList6 *This,
                                          ID3D12CommandAllocator *alloc,
                                          ID3D12PipelineState *init_pso) {
    uint64_t ah = d3d12_pe_alloc_handle(alloc);
    if (!ah) return E_INVALIDARG;
    d3d12_pe_cmdlist_t *c = (d3d12_pe_cmdlist_t *)This;
    Vkd3dRpcCmdReset(c->handle, ah, d3d12_pe_pso_handle(init_pso));
    return S_OK;
}
static void STDMETHODCALLTYPE cl_clear_state(ID3D12GraphicsCommandList6 *This,
                                             ID3D12PipelineState *pso) {
    uint64_t ph = d3d12_pe_pso_handle(pso);
    if (ph) Vkd3dRpcCmdSetPso(((d3d12_pe_cmdlist_t *)This)->handle, ph);
}
static void STDMETHODCALLTYPE cl_draw_inst(ID3D12GraphicsCommandList6 *This, UINT vcnt, UINT icnt,
                                           UINT sv, UINT si) {
    Vkd3dRpcCmdDrawInstanced(((d3d12_pe_cmdlist_t *)This)->handle, vcnt, icnt, sv, si);
}
static void STDMETHODCALLTYPE cl_draw_idx(ID3D12GraphicsCommandList6 *This, UINT icnt, UINT inst,
                                          UINT si, INT bv, UINT sinst) {
    Vkd3dRpcCmdDrawIndexed(((d3d12_pe_cmdlist_t *)This)->handle, icnt, inst, si, bv, sinst);
}
static void STDMETHODCALLTYPE cl_dispatch(ID3D12GraphicsCommandList6 *This, UINT x, UINT y, UINT z) {
    Vkd3dRpcCmdDispatch(((d3d12_pe_cmdlist_t *)This)->handle, x, y, z);
}
static void STDMETHODCALLTYPE cl_copy_buf(ID3D12GraphicsCommandList6 *This, ID3D12Resource *dst,
                                          UINT64 dst_off, ID3D12Resource *src, UINT64 src_off,
                                          UINT64 bytes) {
    Vkd3dRpcCmdCopyBuffer(((d3d12_pe_cmdlist_t *)This)->handle,
                          d3d12_pe_res_handle(dst), dst_off,
                          d3d12_pe_res_handle(src), src_off, bytes);
}

static void pack_tex_loc(const D3D12_TEXTURE_COPY_LOCATION *in, p_vkd3d_rpc_tex_loc_t *out) {
    bs_wine_patron_zero(out, sizeof(*out));
    if (!in) return;
    out->res_h = d3d12_pe_res_handle(in->pResource);
    out->type  = (uint32_t)in->Type;
    if (in->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX) {
        out->subresource_index = in->SubresourceIndex;
    } else {
        out->footprint_offset    = in->PlacedFootprint.Offset;
        out->footprint_format    = (uint32_t)in->PlacedFootprint.Footprint.Format;
        out->footprint_width     = in->PlacedFootprint.Footprint.Width;
        out->footprint_height    = in->PlacedFootprint.Footprint.Height;
        out->footprint_depth     = in->PlacedFootprint.Footprint.Depth;
        out->footprint_row_pitch = in->PlacedFootprint.Footprint.RowPitch;
    }
}

static void STDMETHODCALLTYPE cl_copy_tex(ID3D12GraphicsCommandList6 *This,
                                          const D3D12_TEXTURE_COPY_LOCATION *dst,
                                          UINT dx, UINT dy, UINT dz,
                                          const D3D12_TEXTURE_COPY_LOCATION *src,
                                          const D3D12_BOX *src_box) {
    p_vkd3d_rpc_tex_loc_t dl, sl;
    pack_tex_loc(dst, &dl);
    pack_tex_loc(src, &sl);
    (void)Vkd3dRpcCmdCopyTexture(((d3d12_pe_cmdlist_t *)This)->handle,
                                 &dl, dx, dy, dz, &sl, src_box);
}
static void STDMETHODCALLTYPE cl_copy_res(ID3D12GraphicsCommandList6 *This,
                                          ID3D12Resource *dst, ID3D12Resource *src) {
    Vkd3dRpcCmdCopyResource(((d3d12_pe_cmdlist_t *)This)->handle,
                            d3d12_pe_res_handle(dst), d3d12_pe_res_handle(src));
}
static void STDMETHODCALLTYPE cl_copy_tiles(ID3D12GraphicsCommandList6 *This, ID3D12Resource *r,
    const D3D12_TILED_RESOURCE_COORDINATE *c, const D3D12_TILE_REGION_SIZE *s, ID3D12Resource *b,
    UINT64 bo, D3D12_TILE_COPY_FLAGS f) {
    (void)This; (void)r; (void)c; (void)s; (void)b; (void)bo; (void)f;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList::CopyTiles");
}
static void STDMETHODCALLTYPE cl_resolve_sub(ID3D12GraphicsCommandList6 *This, ID3D12Resource *dst,
                                             UINT dsub, ID3D12Resource *src, UINT ssub,
                                             DXGI_FORMAT fmt) {
    Vkd3dRpcCmdResolveSubres(((d3d12_pe_cmdlist_t *)This)->handle,
                             d3d12_pe_res_handle(dst), dsub,
                             d3d12_pe_res_handle(src), ssub, (uint32_t)fmt);
}
static void STDMETHODCALLTYPE cl_ia_topo(ID3D12GraphicsCommandList6 *This,
                                         D3D12_PRIMITIVE_TOPOLOGY topo) {
    Vkd3dRpcCmdIaSetTopology(((d3d12_pe_cmdlist_t *)This)->handle, (uint32_t)topo);
}
static void STDMETHODCALLTYPE cl_rs_vps(ID3D12GraphicsCommandList6 *This, UINT cnt,
                                        const D3D12_VIEWPORT *vps) {
    if (cnt == 0u || !vps) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    if (cnt == 1u) {
        Vkd3dRpcCmdRsSetViewport1(h, vps[0].TopLeftX, vps[0].TopLeftY, vps[0].Width,
                                  vps[0].Height, vps[0].MinDepth, vps[0].MaxDepth);
    } else {
        (void)Vkd3dRpcCmdRsSetViewportsN(h, vps, cnt);
    }
}
static void STDMETHODCALLTYPE cl_rs_scissors(ID3D12GraphicsCommandList6 *This, UINT cnt,
                                             const D3D12_RECT *rects) {
    if (cnt == 0u || !rects) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    if (cnt == 1u) {
        Vkd3dRpcCmdRsSetScissor1(h, (int32_t)rects[0].left, (int32_t)rects[0].top,
                                 (int32_t)rects[0].right, (int32_t)rects[0].bottom);
    } else {
        (void)Vkd3dRpcCmdRsSetScissorsN(h, rects, cnt);
    }
}
static void STDMETHODCALLTYPE cl_om_blend(ID3D12GraphicsCommandList6 *This, const FLOAT f[4]) {
    if (!f) return;
    Vkd3dRpcCmdOmSetBlendFactor(((d3d12_pe_cmdlist_t *)This)->handle, f[0], f[1], f[2], f[3]);
}
static void STDMETHODCALLTYPE cl_om_stencil(ID3D12GraphicsCommandList6 *This, UINT ref) {
    Vkd3dRpcCmdOmSetStencilRef(((d3d12_pe_cmdlist_t *)This)->handle, ref);
}
static void STDMETHODCALLTYPE cl_set_pso(ID3D12GraphicsCommandList6 *This, ID3D12PipelineState *pso) {
    Vkd3dRpcCmdSetPso(((d3d12_pe_cmdlist_t *)This)->handle, d3d12_pe_pso_handle(pso));
}
static void STDMETHODCALLTYPE cl_barriers(ID3D12GraphicsCommandList6 *This, UINT cnt,
                                          const D3D12_RESOURCE_BARRIER *bars) {
    if (cnt == 0u || !bars) return;
    UINT last_valid = cnt;
    for (UINT i = cnt; i > 0u; i--) {
        D3D12_RESOURCE_BARRIER_TYPE t = bars[i - 1u].Type;
        if (t == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION ||
            t == D3D12_RESOURCE_BARRIER_TYPE_UAV ||
            t == D3D12_RESOURCE_BARRIER_TYPE_ALIASING) {
            last_valid = i - 1u;
            break;
        }
    }
    if (last_valid == cnt) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    for (UINT i = 0u; i <= last_valid; i++) {
        const D3D12_RESOURCE_BARRIER *b = &bars[i];
        uint32_t fl = ((uint32_t)b->Flags & ~P_VKD3D_BARRIER_DEFER_BIT) |
                      ((i < last_valid) ? P_VKD3D_BARRIER_DEFER_BIT : 0u);
        if (b->Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) {
            Vkd3dRpcCmdBarrierTransition(h, d3d12_pe_res_handle(b->Transition.pResource),
                                         b->Transition.Subresource,
                                         (uint32_t)b->Transition.StateBefore,
                                         (uint32_t)b->Transition.StateAfter, fl);
        } else if (b->Type == D3D12_RESOURCE_BARRIER_TYPE_UAV) {
            Vkd3dRpcCmdBarrierUav(h, d3d12_pe_res_handle(b->UAV.pResource), fl);
        } else if (b->Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING) {
            Vkd3dRpcCmdBarrierAliasing(h, d3d12_pe_res_handle(b->Aliasing.pResourceBefore),
                                       d3d12_pe_res_handle(b->Aliasing.pResourceAfter), fl);
        }
    }
}
static void STDMETHODCALLTYPE cl_exec_bundle(ID3D12GraphicsCommandList6 *This,
                                             ID3D12GraphicsCommandList *bundle) {
    uint64_t bh = d3d12_pe_cmdlist_handle((ID3D12CommandList *)bundle);
    if (bh) Vkd3dRpcCmdExecBundle(((d3d12_pe_cmdlist_t *)This)->handle, bh);
}
static void STDMETHODCALLTYPE cl_set_desc_heaps(ID3D12GraphicsCommandList6 *This, UINT cnt,
                                                ID3D12DescriptorHeap *const *heaps) {
    if (cnt > 2u || (cnt > 0u && !heaps)) return;
    uint64_t h0 = (cnt >= 1u) ? d3d12_pe_desc_heap_handle(heaps[0]) : 0ull;
    uint64_t h1 = (cnt >= 2u) ? d3d12_pe_desc_heap_handle(heaps[1]) : 0ull;
    Vkd3dRpcCmdSetDescHeaps(((d3d12_pe_cmdlist_t *)This)->handle, cnt, h0, h1);
}
static void STDMETHODCALLTYPE cl_set_comp_rs(ID3D12GraphicsCommandList6 *This,
                                             ID3D12RootSignature *rs) {
    Vkd3dRpcCmdSetRootSig(((d3d12_pe_cmdlist_t *)This)->handle, 1u, d3d12_pe_rs_handle(rs));
}
static void STDMETHODCALLTYPE cl_set_gfx_rs(ID3D12GraphicsCommandList6 *This,
                                            ID3D12RootSignature *rs) {
    Vkd3dRpcCmdSetRootSig(((d3d12_pe_cmdlist_t *)This)->handle, 0u, d3d12_pe_rs_handle(rs));
}
static void STDMETHODCALLTYPE cl_set_comp_tbl(ID3D12GraphicsCommandList6 *This, UINT idx,
                                              D3D12_GPU_DESCRIPTOR_HANDLE h) {
    Vkd3dRpcCmdSetRootTable(((d3d12_pe_cmdlist_t *)This)->handle, 1u, idx, h.ptr);
}
static void STDMETHODCALLTYPE cl_set_gfx_tbl(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             D3D12_GPU_DESCRIPTOR_HANDLE h) {
    Vkd3dRpcCmdSetRootTable(((d3d12_pe_cmdlist_t *)This)->handle, 0u, idx, h.ptr);
}
static void pe_emit_root_consts(uint64_t h, uint32_t is_compute, UINT idx,
                                UINT cnt, const void *data, UINT off) {
    if (cnt == 0u || !data) return;
    const uint8_t *src = (const uint8_t *)data;
    UINT done = 0u;
    while (done < cnt) {
        UINT chunk = cnt - done;
        if (chunk > 8u) chunk = 8u;
        uint32_t v[8];
        bs_wine_patron_zero(v, sizeof(v));
        bs_wine_patron_copy(v, src + (size_t)done * 4u, (size_t)chunk * 4u);
        uint32_t meta = (is_compute & 1u) | ((chunk & 0xFu) << 4u) |
                        ((idx & 0xFFu) << 8u) | (((off + done) & 0xFFFFu) << 16u);
        Vkd3dRpcCmdSetRootConsts8(h, meta, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
        done += chunk;
    }
}
static void STDMETHODCALLTYPE cl_set_comp_c1(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             UINT data, UINT off) {
    uint32_t meta = 1u | (1u << 4u) | ((idx & 0xFFu) << 8u) | ((off & 0xFFFFu) << 16u);
    Vkd3dRpcCmdSetRootConsts8(((d3d12_pe_cmdlist_t *)This)->handle, meta,
                              data, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
}
static void STDMETHODCALLTYPE cl_set_gfx_c1(ID3D12GraphicsCommandList6 *This, UINT idx,
                                            UINT data, UINT off) {
    uint32_t meta = (1u << 4u) | ((idx & 0xFFu) << 8u) | ((off & 0xFFFFu) << 16u);
    Vkd3dRpcCmdSetRootConsts8(((d3d12_pe_cmdlist_t *)This)->handle, meta,
                              data, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
}
static void STDMETHODCALLTYPE cl_set_comp_cn(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             UINT cnt, const void *data, UINT off) {
    pe_emit_root_consts(((d3d12_pe_cmdlist_t *)This)->handle, 1u, idx, cnt, data, off);
}
static void STDMETHODCALLTYPE cl_set_gfx_cn(ID3D12GraphicsCommandList6 *This, UINT idx,
                                            UINT cnt, const void *data, UINT off) {
    pe_emit_root_consts(((d3d12_pe_cmdlist_t *)This)->handle, 0u, idx, cnt, data, off);
}
static void STDMETHODCALLTYPE cl_set_comp_cbv(ID3D12GraphicsCommandList6 *This, UINT idx,
                                              D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 1u, P_VKD3D_ROOT_VIEW_CBV, idx, va);
}
static void STDMETHODCALLTYPE cl_set_gfx_cbv(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 0u, P_VKD3D_ROOT_VIEW_CBV, idx, va);
}
static void STDMETHODCALLTYPE cl_set_comp_srv(ID3D12GraphicsCommandList6 *This, UINT idx,
                                              D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 1u, P_VKD3D_ROOT_VIEW_SRV, idx, va);
}
static void STDMETHODCALLTYPE cl_set_gfx_srv(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 0u, P_VKD3D_ROOT_VIEW_SRV, idx, va);
}
static void STDMETHODCALLTYPE cl_set_comp_uav(ID3D12GraphicsCommandList6 *This, UINT idx,
                                              D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 1u, P_VKD3D_ROOT_VIEW_UAV, idx, va);
}
static void STDMETHODCALLTYPE cl_set_gfx_uav(ID3D12GraphicsCommandList6 *This, UINT idx,
                                             D3D12_GPU_VIRTUAL_ADDRESS va) {
    Vkd3dRpcCmdSetRootView(((d3d12_pe_cmdlist_t *)This)->handle, 0u, P_VKD3D_ROOT_VIEW_UAV, idx, va);
}
static void STDMETHODCALLTYPE cl_ia_ib(ID3D12GraphicsCommandList6 *This,
                                       const D3D12_INDEX_BUFFER_VIEW *v) {
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    if (v) {
        Vkd3dRpcCmdIaSetIb(h, 1u, v->BufferLocation, v->SizeInBytes, (uint32_t)v->Format);
    } else {
        Vkd3dRpcCmdIaSetIb(h, 0u, 0ull, 0u, 0u);
    }
}
static void STDMETHODCALLTYPE cl_ia_vbs(ID3D12GraphicsCommandList6 *This, UINT start_slot,
                                        UINT cnt, const D3D12_VERTEX_BUFFER_VIEW *vbs) {
    if (cnt == 0u) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    for (UINT i = 0u; i < cnt; i++) {
        if (vbs) {
            Vkd3dRpcCmdIaSetVb1(h, start_slot + i, vbs[i].BufferLocation, vbs[i].SizeInBytes,
                                vbs[i].StrideInBytes);
        } else {
            Vkd3dRpcCmdIaSetVb1(h, start_slot + i, 0ull, 0u, 0u);
        }
    }
}
static void STDMETHODCALLTYPE cl_so_targets(ID3D12GraphicsCommandList6 *This, UINT s, UINT c,
                                            const D3D12_STREAM_OUTPUT_BUFFER_VIEW *v) {
    (void)This; (void)s; (void)c; (void)v;
}
static void STDMETHODCALLTYPE cl_om_rts(ID3D12GraphicsCommandList6 *This, UINT cnt,
                                        const D3D12_CPU_DESCRIPTOR_HANDLE *rtvs,
                                        WINBOOL single_range,
                                        const D3D12_CPU_DESCRIPTOR_HANDLE *dsv) {
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    uint32_t has_dsv = dsv ? 1u : 0u;
    uint64_t dsv_h   = dsv ? (uint64_t)dsv->ptr : 0ull;
    if (cnt <= 1u) {
        uint32_t has_rtv = (cnt == 1u && rtvs) ? 1u : 0u;
        uint64_t rtv_h   = has_rtv ? (uint64_t)rtvs[0].ptr : 0ull;
        Vkd3dRpcCmdOmSetRt1(h, has_rtv, rtv_h, has_dsv, dsv_h);
        return;
    }
    if (cnt > D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT) {
        cnt = D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT;
    }
    uint64_t r[8];
    bs_wine_patron_zero(r, sizeof(r));
    if (rtvs) {
        if (single_range) {
            r[0] = (uint64_t)rtvs[0].ptr;
        } else {
            for (UINT i = 0u; i < cnt; i++) r[i] = (uint64_t)rtvs[i].ptr;
        }
    } else {
        cnt = 0u;
    }
    uint32_t meta = (cnt & 0xFu) | (single_range ? P_VKD3D_OM_RTS_SINGLE_RANGE_BIT : 0u) |
                    (has_dsv ? P_VKD3D_OM_RTS_HAS_DSV_BIT : 0u);
    Vkd3dRpcCmdOmSetRts8(h, meta, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], dsv_h);
}
static void STDMETHODCALLTYPE cl_clear_dsv(ID3D12GraphicsCommandList6 *This,
                                           D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                                           D3D12_CLEAR_FLAGS flags, FLOAT depth, UINT8 stencil,
                                           UINT rcnt, const D3D12_RECT *rects) {
    (void)rcnt; (void)rects;
    Vkd3dRpcCmdClearDsv(((d3d12_pe_cmdlist_t *)This)->handle, (uint64_t)dsv.ptr,
                        (uint32_t)flags, depth, (uint32_t)stencil);
}
static void STDMETHODCALLTYPE cl_clear_rtv(ID3D12GraphicsCommandList6 *This,
                                           D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                           const FLOAT c[4], UINT rcnt, const D3D12_RECT *rects) {
    if (!c) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    if (rcnt == 0u || !rects) {
        Vkd3dRpcCmdClearRtv(h, (uint64_t)rtv.ptr, c[0], c[1], c[2], c[3]);
    } else {
        (void)Vkd3dRpcCmdClearRtvRects(h, (uint64_t)rtv.ptr, c[0], c[1], c[2], c[3], rects, rcnt);
    }
}
static void STDMETHODCALLTYPE cl_clear_uav_u(ID3D12GraphicsCommandList6 *This,
    D3D12_GPU_DESCRIPTOR_HANDLE g, D3D12_CPU_DESCRIPTOR_HANDLE c, ID3D12Resource *r,
    const UINT v[4], UINT rc, const D3D12_RECT *rs) {
    (void)rc; (void)rs;
    if (!v) return;
    Vkd3dRpcCmdClearUavUint(((d3d12_pe_cmdlist_t *)This)->handle, (uint64_t)g.ptr, (uint64_t)c.ptr,
                            d3d12_pe_res_handle(r), v[0], v[1], v[2], v[3]);
}
static void STDMETHODCALLTYPE cl_clear_uav_f(ID3D12GraphicsCommandList6 *This,
    D3D12_GPU_DESCRIPTOR_HANDLE g, D3D12_CPU_DESCRIPTOR_HANDLE c, ID3D12Resource *r,
    const float v[4], UINT rc, const D3D12_RECT *rs) {
    (void)rc; (void)rs;
    if (!v) return;
    Vkd3dRpcCmdClearUavFloat(((d3d12_pe_cmdlist_t *)This)->handle, (uint64_t)g.ptr, (uint64_t)c.ptr,
                             d3d12_pe_res_handle(r), v[0], v[1], v[2], v[3]);
}
static void STDMETHODCALLTYPE cl_discard(ID3D12GraphicsCommandList6 *This, ID3D12Resource *r,
                                         const D3D12_DISCARD_REGION *reg) {
    if (!r || (reg && reg->NumRects > 0u)) return;
    uint64_t rh = d3d12_pe_res_handle(r);
    if (!rh) return;
    Vkd3dRpcCmdDiscardRes(((d3d12_pe_cmdlist_t *)This)->handle, rh, reg ? 1u : 0u,
                          reg ? reg->FirstSubresource : 0u, reg ? reg->NumSubresources : 0u);
}
static void STDMETHODCALLTYPE cl_begin_query(ID3D12GraphicsCommandList6 *This, ID3D12QueryHeap *qh,
                                             D3D12_QUERY_TYPE t, UINT i) {
    uint64_t qhh = d3d12_pe_qheap_handle(qh);
    if (qhh) Vkd3dRpcCmdBeginQuery(((d3d12_pe_cmdlist_t *)This)->handle, qhh, (uint32_t)t, i);
}
static void STDMETHODCALLTYPE cl_end_query(ID3D12GraphicsCommandList6 *This, ID3D12QueryHeap *qh,
                                           D3D12_QUERY_TYPE t, UINT i) {
    uint64_t qhh = d3d12_pe_qheap_handle(qh);
    if (qhh) Vkd3dRpcCmdEndQuery(((d3d12_pe_cmdlist_t *)This)->handle, qhh, (uint32_t)t, i);
}
static void STDMETHODCALLTYPE cl_resolve_query(ID3D12GraphicsCommandList6 *This, ID3D12QueryHeap *qh,
    D3D12_QUERY_TYPE t, UINT si, UINT qc, ID3D12Resource *dst, UINT64 off) {
    uint64_t qhh = d3d12_pe_qheap_handle(qh);
    uint64_t dh  = d3d12_pe_res_handle(dst);
    if (qhh && dh) {
        Vkd3dRpcCmdResolveQuery(((d3d12_pe_cmdlist_t *)This)->handle, qhh, (uint32_t)t,
                                si, qc, dh, off);
    }
}
static void STDMETHODCALLTYPE cl_predication(ID3D12GraphicsCommandList6 *This, ID3D12Resource *b,
                                             UINT64 off, D3D12_PREDICATION_OP op) {
    Vkd3dRpcCmdSetPredication(((d3d12_pe_cmdlist_t *)This)->handle,
                              d3d12_pe_res_handle(b), off, (uint32_t)op);
}
static void STDMETHODCALLTYPE cl_marker(ID3D12GraphicsCommandList6 *This, UINT m, const void *d, UINT sz) {
    (void)This; (void)m; (void)d; (void)sz;
}
static void STDMETHODCALLTYPE cl_end_ev(ID3D12GraphicsCommandList6 *This) { (void)This; }
static void STDMETHODCALLTYPE cl_exec_indirect(ID3D12GraphicsCommandList6 *This,
                                               ID3D12CommandSignature *csig, UINT max_cnt,
                                               ID3D12Resource *arg_buf, UINT64 arg_off,
                                               ID3D12Resource *cnt_buf, UINT64 cnt_off) {
    Vkd3dRpcCmdExecIndirect(((d3d12_pe_cmdlist_t *)This)->handle, d3d12_pe_csig_handle(csig),
                            max_cnt, d3d12_pe_res_handle(arg_buf), arg_off,
                            d3d12_pe_res_handle(cnt_buf), cnt_off);
}

/* ---- ID3D12GraphicsCommandList1..6 ---- */

static void STDMETHODCALLTYPE cl_atomic_u32(ID3D12GraphicsCommandList6 *This,
    ID3D12Resource *dst, UINT64 dst_off, ID3D12Resource *src, UINT64 src_off,
    UINT dep_cnt, ID3D12Resource *const *deps, const D3D12_SUBRESOURCE_RANGE_UINT64 *ranges) {
    (void)dep_cnt; (void)deps; (void)ranges;
    Vkd3dRpcCmdCopyBuffer(((d3d12_pe_cmdlist_t *)This)->handle,
                          d3d12_pe_res_handle(dst), dst_off,
                          d3d12_pe_res_handle(src), src_off, 4ull);
}
static void STDMETHODCALLTYPE cl_atomic_u64(ID3D12GraphicsCommandList6 *This,
    ID3D12Resource *dst, UINT64 dst_off, ID3D12Resource *src, UINT64 src_off,
    UINT dep_cnt, ID3D12Resource *const *deps, const D3D12_SUBRESOURCE_RANGE_UINT64 *ranges) {
    (void)dep_cnt; (void)deps; (void)ranges;
    Vkd3dRpcCmdCopyBuffer(((d3d12_pe_cmdlist_t *)This)->handle,
                          d3d12_pe_res_handle(dst), dst_off,
                          d3d12_pe_res_handle(src), src_off, 8ull);
}
static void STDMETHODCALLTYPE cl_om_depth_bounds(ID3D12GraphicsCommandList6 *This,
                                                 FLOAT min_d, FLOAT max_d) {
    Vkd3dRpcCmdOmSetDepthBounds(((d3d12_pe_cmdlist_t *)This)->handle, min_d, max_d);
}
static void STDMETHODCALLTYPE cl_set_sample_pos(ID3D12GraphicsCommandList6 *This,
    UINT sample_cnt, UINT pixel_cnt, D3D12_SAMPLE_POSITION *pos) {
    (void)This; (void)sample_cnt; (void)pixel_cnt; (void)pos;
}
static void STDMETHODCALLTYPE cl_resolve_sub_region(ID3D12GraphicsCommandList6 *This,
    ID3D12Resource *dst, UINT dst_sub, UINT dst_x, UINT dst_y,
    ID3D12Resource *src, UINT src_sub, D3D12_RECT *src_rect,
    DXGI_FORMAT fmt, D3D12_RESOLVE_MODE mode) {
    if (dst_x != 0u || dst_y != 0u || src_rect != NULL || mode != D3D12_RESOLVE_MODE_AVERAGE) {
        d3d12_pe_log_stub("ID3D12GraphicsCommandList1::ResolveSubresourceRegion(partial)");
    }
    Vkd3dRpcCmdResolveSubres(((d3d12_pe_cmdlist_t *)This)->handle,
                             d3d12_pe_res_handle(dst), dst_sub,
                             d3d12_pe_res_handle(src), src_sub, (uint32_t)fmt);
}
static void STDMETHODCALLTYPE cl_set_view_inst(ID3D12GraphicsCommandList6 *This, UINT mask) {
    (void)This; (void)mask;
}
static void STDMETHODCALLTYPE cl_write_buf_imm(ID3D12GraphicsCommandList6 *This, UINT count,
    const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *params,
    const D3D12_WRITEBUFFERIMMEDIATE_MODE *modes) {
    if (count == 0u || !params) return;
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    for (UINT i = 0u; i < count; i++) {
        uint32_t mode = modes ? (uint32_t)modes[i] : 0u;
        Vkd3dRpcCmdWriteBufImm1(h, params[i].Dest, params[i].Value, mode);
    }
}
static void STDMETHODCALLTYPE cl_set_prot_sess(ID3D12GraphicsCommandList6 *This,
                                               ID3D12ProtectedResourceSession *sess) {
    (void)This; (void)sess;
}
static void pe_emit_rp_resolve(uint64_t cl_h, uint32_t slot,
                               const D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_PARAMETERS *rp) {
    if (!rp) return;
    uint32_t slot_meta = (slot & 0xFu) |
                         (rp->PreserveResolveSource ? P_VKD3D_RP_RESOLVE_PRESERVE_BIT : 0u);
    Vkd3dRpcCmdBeginRpResolve(cl_h, slot_meta, d3d12_pe_res_handle(rp->pSrcResource),
                              d3d12_pe_res_handle(rp->pDstResource), (uint32_t)rp->Format,
                              (uint32_t)rp->ResolveMode, rp->SubresourceCount);
    for (UINT s = 0u; s < rp->SubresourceCount && rp->pSubresourceParameters; s++) {
        const D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS *sp =
            &rp->pSubresourceParameters[s];
        Vkd3dRpcCmdBeginRpResolveSub(cl_h, slot, sp->SrcSubresource, sp->DstSubresource,
                                     sp->DstX, sp->DstY, sp->SrcRect.left, sp->SrcRect.top,
                                     sp->SrcRect.right, sp->SrcRect.bottom);
    }
}
static void STDMETHODCALLTYPE cl_begin_rp(ID3D12GraphicsCommandList6 *This, UINT rt_cnt,
                                          const D3D12_RENDER_PASS_RENDER_TARGET_DESC *rts,
                                          const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC *ds,
                                          D3D12_RENDER_PASS_FLAGS flags) {
    uint64_t h = ((d3d12_pe_cmdlist_t *)This)->handle;
    if (rt_cnt > D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT) {
        rt_cnt = D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT;
    }
    for (UINT i = 0u; i < rt_cnt && rts; i++) {
        uint32_t beg = (uint32_t)rts[i].BeginningAccess.Type;
        uint32_t end = (uint32_t)rts[i].EndingAccess.Type;
        uint32_t sm  = (i & 0xFu) | ((beg & 0xFu) << 4u) | ((end & 0xFu) << 8u);
        uint32_t cfmt = 0u;
        float c0 = 0.0f, c1 = 0.0f, c2 = 0.0f, c3 = 0.0f;
        if (rts[i].BeginningAccess.Type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) {
            cfmt = (uint32_t)rts[i].BeginningAccess.Clear.ClearValue.Format;
            c0   = rts[i].BeginningAccess.Clear.ClearValue.Color[0];
            c1   = rts[i].BeginningAccess.Clear.ClearValue.Color[1];
            c2   = rts[i].BeginningAccess.Clear.ClearValue.Color[2];
            c3   = rts[i].BeginningAccess.Clear.ClearValue.Color[3];
        }
        Vkd3dRpcCmdBeginRpRt(h, sm, (uint64_t)rts[i].cpuDescriptor.ptr, cfmt, c0, c1, c2, c3);
        if (rts[i].EndingAccess.Type == D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE) {
            pe_emit_rp_resolve(h, i, &rts[i].EndingAccess.Resolve);
        }
    }
    if (ds) {
        uint32_t db = (uint32_t)ds->DepthBeginningAccess.Type;
        uint32_t sb = (uint32_t)ds->StencilBeginningAccess.Type;
        uint32_t de = (uint32_t)ds->DepthEndingAccess.Type;
        uint32_t se = (uint32_t)ds->StencilEndingAccess.Type;
        uint32_t tm = (db & 0xFu) | ((sb & 0xFu) << 4u) | ((de & 0xFu) << 8u) | ((se & 0xFu) << 12u);
        uint32_t cfmt = 0u;
        float depth = 1.0f;
        uint32_t stencil = 0u;
        if (ds->DepthBeginningAccess.Type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) {
            cfmt  = (uint32_t)ds->DepthBeginningAccess.Clear.ClearValue.Format;
            depth = ds->DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth;
        }
        if (ds->StencilBeginningAccess.Type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) {
            if (cfmt == 0u) cfmt = (uint32_t)ds->StencilBeginningAccess.Clear.ClearValue.Format;
            stencil = (uint32_t)ds->StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil;
        }
        Vkd3dRpcCmdBeginRpDs(h, tm, (uint64_t)ds->cpuDescriptor.ptr, cfmt, depth, stencil);
        if (ds->DepthEndingAccess.Type == D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE) {
            pe_emit_rp_resolve(h, P_VKD3D_RP_RESOLVE_SLOT_DEPTH, &ds->DepthEndingAccess.Resolve);
        }
        if (ds->StencilEndingAccess.Type == D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE) {
            pe_emit_rp_resolve(h, P_VKD3D_RP_RESOLVE_SLOT_STENCIL, &ds->StencilEndingAccess.Resolve);
        }
    }
    Vkd3dRpcCmdBeginRpCommit(h, (uint32_t)flags);
}
static void STDMETHODCALLTYPE cl_end_rp(ID3D12GraphicsCommandList6 *This) {
    Vkd3dRpcCmdEndRp(((d3d12_pe_cmdlist_t *)This)->handle);
}
static void STDMETHODCALLTYPE cl_init_meta(ID3D12GraphicsCommandList6 *This, ID3D12MetaCommand *m,
                                           const void *p, SIZE_T sz) {
    (void)This; (void)m; (void)p; (void)sz;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::InitializeMetaCommand");
}
static void STDMETHODCALLTYPE cl_exec_meta(ID3D12GraphicsCommandList6 *This, ID3D12MetaCommand *m,
                                           const void *p, SIZE_T sz) {
    (void)This; (void)m; (void)p; (void)sz;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::ExecuteMetaCommand");
}
static void STDMETHODCALLTYPE cl_build_rt_as(ID3D12GraphicsCommandList6 *This,
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC *desc, UINT n,
    const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *info) {
    (void)This; (void)desc; (void)n; (void)info;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::BuildRaytracingAccelerationStructure");
}
static void STDMETHODCALLTYPE cl_emit_rt_post(ID3D12GraphicsCommandList6 *This,
    const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *desc, UINT n,
    const D3D12_GPU_VIRTUAL_ADDRESS *src) {
    (void)This; (void)desc; (void)n; (void)src;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::EmitRaytracingAccelerationStructurePostbuildInfo");
}
static void STDMETHODCALLTYPE cl_copy_rt_as(ID3D12GraphicsCommandList6 *This,
    D3D12_GPU_VIRTUAL_ADDRESS dst, D3D12_GPU_VIRTUAL_ADDRESS src,
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE mode) {
    (void)This; (void)dst; (void)src; (void)mode;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::CopyRaytracingAccelerationStructure");
}
static void STDMETHODCALLTYPE cl_set_pso1(ID3D12GraphicsCommandList6 *This, ID3D12StateObject *so) {
    (void)This; (void)so;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::SetPipelineState1");
}
static void STDMETHODCALLTYPE cl_dispatch_rays(ID3D12GraphicsCommandList6 *This,
                                               const D3D12_DISPATCH_RAYS_DESC *desc) {
    (void)This; (void)desc;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList4::DispatchRays");
}
static void STDMETHODCALLTYPE cl_rs_shading_rate(ID3D12GraphicsCommandList6 *This,
    D3D12_SHADING_RATE base, const D3D12_SHADING_RATE_COMBINER *comb) {
    (void)This; (void)base; (void)comb;
}
static void STDMETHODCALLTYPE cl_rs_shading_img(ID3D12GraphicsCommandList6 *This, ID3D12Resource *img) {
    (void)This; (void)img;
}
static void STDMETHODCALLTYPE cl_dispatch_mesh(ID3D12GraphicsCommandList6 *This,
                                               UINT x, UINT y, UINT z) {
    (void)This; (void)x; (void)y; (void)z;
    d3d12_pe_log_stub("ID3D12GraphicsCommandList6::DispatchMesh");
}

static const ID3D12GraphicsCommandList6Vtbl kCmdListVtbl = {
    .QueryInterface                                      = cl_qi,
    .AddRef                                              = cl_addref,
    .Release                                             = cl_release,
    .GetPrivateData                                      = cl_get_priv,
    .SetPrivateData                                      = cl_set_priv,
    .SetPrivateDataInterface                             = cl_set_priv_if,
    .SetName                                             = cl_set_name,
    .GetDevice                                           = cl_get_dev,
    .GetType                                             = cl_get_type,
    .Close                                               = cl_close,
    .Reset                                               = cl_reset,
    .ClearState                                          = cl_clear_state,
    .DrawInstanced                                       = cl_draw_inst,
    .DrawIndexedInstanced                                = cl_draw_idx,
    .Dispatch                                            = cl_dispatch,
    .CopyBufferRegion                                    = cl_copy_buf,
    .CopyTextureRegion                                   = cl_copy_tex,
    .CopyResource                                        = cl_copy_res,
    .CopyTiles                                           = cl_copy_tiles,
    .ResolveSubresource                                  = cl_resolve_sub,
    .IASetPrimitiveTopology                              = cl_ia_topo,
    .RSSetViewports                                      = cl_rs_vps,
    .RSSetScissorRects                                   = cl_rs_scissors,
    .OMSetBlendFactor                                    = cl_om_blend,
    .OMSetStencilRef                                     = cl_om_stencil,
    .SetPipelineState                                    = cl_set_pso,
    .ResourceBarrier                                     = cl_barriers,
    .ExecuteBundle                                       = cl_exec_bundle,
    .SetDescriptorHeaps                                  = cl_set_desc_heaps,
    .SetComputeRootSignature                             = cl_set_comp_rs,
    .SetGraphicsRootSignature                            = cl_set_gfx_rs,
    .SetComputeRootDescriptorTable                       = cl_set_comp_tbl,
    .SetGraphicsRootDescriptorTable                      = cl_set_gfx_tbl,
    .SetComputeRoot32BitConstant                         = cl_set_comp_c1,
    .SetGraphicsRoot32BitConstant                        = cl_set_gfx_c1,
    .SetComputeRoot32BitConstants                        = cl_set_comp_cn,
    .SetGraphicsRoot32BitConstants                       = cl_set_gfx_cn,
    .SetComputeRootConstantBufferView                    = cl_set_comp_cbv,
    .SetGraphicsRootConstantBufferView                   = cl_set_gfx_cbv,
    .SetComputeRootShaderResourceView                    = cl_set_comp_srv,
    .SetGraphicsRootShaderResourceView                   = cl_set_gfx_srv,
    .SetComputeRootUnorderedAccessView                   = cl_set_comp_uav,
    .SetGraphicsRootUnorderedAccessView                  = cl_set_gfx_uav,
    .IASetIndexBuffer                                    = cl_ia_ib,
    .IASetVertexBuffers                                  = cl_ia_vbs,
    .SOSetTargets                                        = cl_so_targets,
    .OMSetRenderTargets                                  = cl_om_rts,
    .ClearDepthStencilView                               = cl_clear_dsv,
    .ClearRenderTargetView                               = cl_clear_rtv,
    .ClearUnorderedAccessViewUint                        = cl_clear_uav_u,
    .ClearUnorderedAccessViewFloat                       = cl_clear_uav_f,
    .DiscardResource                                     = cl_discard,
    .BeginQuery                                          = cl_begin_query,
    .EndQuery                                            = cl_end_query,
    .ResolveQueryData                                    = cl_resolve_query,
    .SetPredication                                      = cl_predication,
    .SetMarker                                           = cl_marker,
    .BeginEvent                                          = cl_marker,
    .EndEvent                                            = cl_end_ev,
    .ExecuteIndirect                                     = cl_exec_indirect,
    /* ID3D12GraphicsCommandList1..6 */
    .AtomicCopyBufferUINT                                = cl_atomic_u32,
    .AtomicCopyBufferUINT64                              = cl_atomic_u64,
    .OMSetDepthBounds                                    = cl_om_depth_bounds,
    .SetSamplePositions                                  = cl_set_sample_pos,
    .ResolveSubresourceRegion                            = cl_resolve_sub_region,
    .SetViewInstanceMask                                 = cl_set_view_inst,
    .WriteBufferImmediate                                = cl_write_buf_imm,
    .SetProtectedResourceSession                         = cl_set_prot_sess,
    .BeginRenderPass                                     = cl_begin_rp,
    .EndRenderPass                                       = cl_end_rp,
    .InitializeMetaCommand                               = cl_init_meta,
    .ExecuteMetaCommand                                  = cl_exec_meta,
    .BuildRaytracingAccelerationStructure                = cl_build_rt_as,
    .EmitRaytracingAccelerationStructurePostbuildInfo    = cl_emit_rt_post,
    .CopyRaytracingAccelerationStructure                 = cl_copy_rt_as,
    .SetPipelineState1                                   = cl_set_pso1,
    .DispatchRays                                        = cl_dispatch_rays,
    .RSSetShadingRate                                    = cl_rs_shading_rate,
    .RSSetShadingRateImage                               = cl_rs_shading_img,
    .DispatchMesh                                        = cl_dispatch_mesh,
};

HRESULT d3d12_pe_create_cmdlist_obj(d3d12_pe_device_t *dev, uint64_t handle,
                                    D3D12_COMMAND_LIST_TYPE type, REFIID riid, void **out_cl) {
    d3d12_pe_cmdlist_t *c = (d3d12_pe_cmdlist_t *)bs_wine_patron_calloc(1u, sizeof(*c));
    if (!c) {
        if (handle) (void)Vkd3dRpcReleaseObj(handle);
        return E_OUTOFMEMORY;
    }
    c->iface.lpVtbl = &kCmdListVtbl;
    c->refcount     = 1;
    c->magic        = D3D12_PE_MAGIC_CMDLIST;
    c->handle       = handle;
    c->dev          = dev;
    c->type         = type;
    d3d12_pe_device_addref(dev);
    HRESULT hr = cl_qi(&c->iface, riid, out_cl);
    (void)cl_release(&c->iface);
    return hr;
}

/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_device_ext.c
 * ID3D12Device1 through ID3D12Device8 extension methods for vkd3d.patron's
 * Windows ARM64EC/x64 PE d3d12.dll:
 *   - ID3D12Device2::CreatePipelineState (D3D12_PIPELINE_STATE_STREAM_DESC parser)
 *   - ID3D12Device4::CreateCommandList1 (closed command list via alloc_h == 0)
 *   - ID3D12Device4/8::CreateCommittedResource1/2, CreatePlacedResource1, CreateHeap1
 *   - ID3D12Device4/8::GetResourceAllocationInfo1/2, GetCopyableFootprints1
 *   - ID3D12Device1/3/5/6/7 residency, multi-fence wait, meta-command & BG-mode queries
 * ZERO CRT memory/heap relocations, ZERO hand-rolled wire structs.
 */
#include "d3d12_pe_internal.h"

#define PE_STREAM_ALIGN(sz) (((sz) + sizeof(void *) - 1u) & ~(sizeof(void *) - 1u))

static void res_desc1_to_desc0(const D3D12_RESOURCE_DESC1 *in, D3D12_RESOURCE_DESC *out) {
    bs_wine_patron_zero(out, sizeof(*out));
    if (!in) return;
    out->Dimension        = in->Dimension;
    out->Alignment        = in->Alignment;
    out->Width            = in->Width;
    out->Height           = in->Height;
    out->DepthOrArraySize = in->DepthOrArraySize;
    out->MipLevels        = in->MipLevels;
    out->Format           = in->Format;
    out->SampleDesc       = in->SampleDesc;
    out->Layout           = in->Layout;
    out->Flags            = in->Flags;
}

static void init_default_gfx_pso_desc(D3D12_GRAPHICS_PIPELINE_STATE_DESC *g) {
    bs_wine_patron_zero(g, sizeof(*g));
    g->SampleMask                      = 0xFFFFFFFFu;
    g->SampleDesc.Count                = 1u;
    g->RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    g->RasterizerState.CullMode        = D3D12_CULL_MODE_BACK;
    g->RasterizerState.DepthClipEnable = TRUE;
    g->DepthStencilState.DepthEnable   = TRUE;
    g->DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    g->DepthStencilState.DepthFunc     = D3D12_COMPARISON_FUNC_LESS;
    g->DepthStencilState.StencilReadMask  = 0xFFu;
    g->DepthStencilState.StencilWriteMask = 0xFFu;
    g->PrimitiveTopologyType           = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    for (uint32_t i = 0u; i < 8u; i++) {
        g->BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        g->BlendState.RenderTarget[i].SrcBlend              = D3D12_BLEND_ONE;
        g->BlendState.RenderTarget[i].DestBlend             = D3D12_BLEND_ZERO;
        g->BlendState.RenderTarget[i].BlendOp               = D3D12_BLEND_OP_ADD;
        g->BlendState.RenderTarget[i].SrcBlendAlpha         = D3D12_BLEND_ONE;
        g->BlendState.RenderTarget[i].DestBlendAlpha        = D3D12_BLEND_ZERO;
        g->BlendState.RenderTarget[i].BlendOpAlpha          = D3D12_BLEND_OP_ADD;
        g->BlendState.RenderTarget[i].LogicOp               = D3D12_LOGIC_OP_NOOP;
    }
}

/* ---- ID3D12Device1 ---- */

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_pipe_lib(
    ID3D12Device8 *This, const void *blob, SIZE_T blob_size, REFIID riid, void **lib) {
    (void)This; (void)blob; (void)blob_size; (void)riid;
    if (lib) *lib = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_ev_multi(
    ID3D12Device8 *This, ID3D12Fence *const *fences, const UINT64 *values, UINT fence_count,
    D3D12_MULTIPLE_FENCE_WAIT_FLAGS flags, HANDLE ev) {
    (void)This;
    if (fence_count == 0u) {
        if (ev) (void)SetEvent(ev);
        return S_OK;
    }
    if (!fences || !values) return E_INVALIDARG;
    if ((flags & D3D12_MULTIPLE_FENCE_WAIT_FLAG_ANY) != 0u) {
        for (UINT i = 0u; i < fence_count; i++) {
            uint64_t fh = d3d12_pe_fence_handle(fences[i]);
            uint64_t cur = 0ull;
            if (fh && SUCCEEDED((HRESULT)Vkd3dRpcFenceGetValue(fh, &cur)) && cur >= values[i]) {
                if (ev) (void)SetEvent(ev);
                return S_OK;
            }
        }
        uint64_t fh0 = d3d12_pe_fence_handle(fences[0]);
        if (!fh0) return E_INVALIDARG;
        HRESULT hr = (HRESULT)Vkd3dRpcFenceWait(fh0, values[0]);
        if (SUCCEEDED(hr) && ev) (void)SetEvent(ev);
        return hr;
    }
    if (ev) {
        int all_done = 1;
        for (UINT i = 0u; i < fence_count; i++) {
            uint64_t fh = d3d12_pe_fence_handle(fences[i]);
            if (!fh) return E_INVALIDARG;
            uint64_t cur = 0ull;
            if (FAILED((HRESULT)Vkd3dRpcFenceGetValue(fh, &cur)) || cur < values[i]) {
                all_done = 0;
                break;
            }
        }
        if (all_done) {
            (void)SetEvent(ev);
            return S_OK;
        }
        return d3d12_pe_fence_async_wait(fences, values, fence_count, ev);
    }
    for (UINT i = 0u; i < fence_count; i++) {
        uint64_t fh = d3d12_pe_fence_handle(fences[i]);
        if (!fh) return E_INVALIDARG;
        HRESULT hr = (HRESULT)Vkd3dRpcFenceWait(fh, values[i]);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_res_prio(
    ID3D12Device8 *This, UINT count, ID3D12Pageable *const *objs,
    const D3D12_RESIDENCY_PRIORITY *prios) {
    (void)This; (void)count; (void)objs; (void)prios;
    return S_OK;
}

/* ---- ID3D12Device2::CreatePipelineState (Stream Desc) ---- */

#define PE_STREAM_READ(T, dst_var)                                              \
    do {                                                                        \
        const struct {                                                          \
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;                           \
            T data;                                                             \
        } *so__ = (const void *)p;                                              \
        if ((size_t)(end - p) < sizeof(*so__)) return E_INVALIDARG;             \
        bs_wine_patron_copy(&(dst_var), &so__->data, sizeof(T));                \
        p += PE_STREAM_ALIGN(sizeof(*so__));                                    \
    } while (0)

#define PE_STREAM_SKIP(T)                                                       \
    do {                                                                        \
        const struct {                                                          \
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;                           \
            T data;                                                             \
        } *so__ = (const void *)p;                                              \
        if ((size_t)(end - p) < sizeof(*so__)) return E_INVALIDARG;             \
        p += PE_STREAM_ALIGN(sizeof(*so__));                                    \
    } while (0)

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_pipe_state(
    ID3D12Device8 *This, const D3D12_PIPELINE_STATE_STREAM_DESC *desc,
    REFIID riid, void **out_pso) {
    if (out_pso) *out_pso = NULL;
    if (!desc || !desc->pPipelineStateSubobjectStream || desc->SizeInBytes == 0u || !out_pso) {
        return E_INVALIDARG;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC g;
    init_default_gfx_pso_desc(&g);
    D3D12_SHADER_BYTECODE cs;
    bs_wine_patron_zero(&cs, sizeof(cs));
    int has_cs = 0, has_vs = 0;

    const uint8_t *p   = (const uint8_t *)desc->pPipelineStateSubobjectStream;
    const uint8_t *end = p + desc->SizeInBytes;

    while (p < end) {
        if ((size_t)(end - p) < sizeof(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE)) return E_INVALIDARG;
        D3D12_PIPELINE_STATE_SUBOBJECT_TYPE stype =
            *(const D3D12_PIPELINE_STATE_SUBOBJECT_TYPE *)(const void *)p;
        switch (stype) {
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE:
                PE_STREAM_READ(ID3D12RootSignature *, g.pRootSignature);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, g.VS);
                if (g.VS.pShaderBytecode && g.VS.BytecodeLength) has_vs = 1;
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, g.PS);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, g.DS);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, g.HS);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, g.GS);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
                PE_STREAM_READ(D3D12_SHADER_BYTECODE, cs);
                if (cs.pShaderBytecode && cs.BytecodeLength) has_cs = 1;
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT:
                PE_STREAM_READ(D3D12_STREAM_OUTPUT_DESC, g.StreamOutput);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND:
                PE_STREAM_READ(D3D12_BLEND_DESC, g.BlendState);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK:
                PE_STREAM_READ(UINT, g.SampleMask);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER:
                PE_STREAM_READ(D3D12_RASTERIZER_DESC, g.RasterizerState);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL:
                PE_STREAM_READ(D3D12_DEPTH_STENCIL_DESC, g.DepthStencilState);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1: {
                D3D12_DEPTH_STENCIL_DESC1 ds1;
                PE_STREAM_READ(D3D12_DEPTH_STENCIL_DESC1, ds1);
                bs_wine_patron_copy(&g.DepthStencilState, &ds1, sizeof(g.DepthStencilState));
                break;
            }
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT:
                PE_STREAM_READ(D3D12_INPUT_LAYOUT_DESC, g.InputLayout);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE:
                PE_STREAM_READ(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE, g.IBStripCutValue);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY:
                PE_STREAM_READ(D3D12_PRIMITIVE_TOPOLOGY_TYPE, g.PrimitiveTopologyType);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS: {
                struct D3D12_RT_FORMAT_ARRAY rta;
                PE_STREAM_READ(struct D3D12_RT_FORMAT_ARRAY, rta);
                g.NumRenderTargets = rta.NumRenderTargets;
                bs_wine_patron_copy(g.RTVFormats, rta.RTFormats, sizeof(g.RTVFormats));
                break;
            }
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT:
                PE_STREAM_READ(DXGI_FORMAT, g.DSVFormat);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC:
                PE_STREAM_READ(DXGI_SAMPLE_DESC, g.SampleDesc);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK:
                PE_STREAM_READ(UINT, g.NodeMask);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO:
                PE_STREAM_READ(D3D12_CACHED_PIPELINE_STATE, g.CachedPSO);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS:
                PE_STREAM_READ(D3D12_PIPELINE_STATE_FLAGS, g.Flags);
                break;
            case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING:
                PE_STREAM_SKIP(D3D12_VIEW_INSTANCING_DESC);
                break;
            default:
                d3d12_pe_log_stub("CreatePipelineState(unknown subobject)");
                return E_INVALIDARG;
        }
    }

    if (has_cs && !has_vs) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC c;
        bs_wine_patron_zero(&c, sizeof(c));
        c.pRootSignature = g.pRootSignature;
        c.CS             = cs;
        c.NodeMask       = g.NodeMask;
        c.CachedPSO      = g.CachedPSO;
        c.Flags          = g.Flags;
        return This->lpVtbl->CreateComputePipelineState(This, &c, riid, out_pso);
    }
    return This->lpVtbl->CreateGraphicsPipelineState(This, &g, riid, out_pso);
}

#undef PE_STREAM_READ
#undef PE_STREAM_SKIP

/* ---- ID3D12Device3 ---- */

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_open_heap_addr(
    ID3D12Device8 *This, const void *addr, REFIID riid, void **heap) {
    (void)This; (void)addr; (void)riid;
    if (heap) *heap = NULL;
    d3d12_pe_log_stub("ID3D12Device3::OpenExistingHeapFromAddress");
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_open_heap_map(
    ID3D12Device8 *This, HANDLE mapping, REFIID riid, void **heap) {
    (void)This; (void)mapping; (void)riid;
    if (heap) *heap = NULL;
    d3d12_pe_log_stub("ID3D12Device3::OpenExistingHeapFromFileMapping");
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enqueue_resident(
    ID3D12Device8 *This, D3D12_RESIDENCY_FLAGS flags, UINT num_objs,
    ID3D12Pageable *const *objs, ID3D12Fence *fence, UINT64 fence_val) {
    (void)This; (void)flags; (void)num_objs; (void)objs;
    if (fence) {
        uint64_t fh = d3d12_pe_fence_handle(fence);
        if (fh) (void)Vkd3dRpcFenceSignalCpu(fh, fence_val);
    }
    return S_OK;
}

/* ---- ID3D12Device4 ---- */

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_cl1(
    ID3D12Device8 *This, UINT node_mask, D3D12_COMMAND_LIST_TYPE type,
    D3D12_COMMAND_LIST_FLAGS flags, REFIID riid, void **out_cl) {
    (void)flags;
    if (out_cl) *out_cl = NULL;
    if (!out_cl) return E_INVALIDARG;
    d3d12_pe_device_t *d = (d3d12_pe_device_t *)This;
    uint64_t h = 0ull;
    HRESULT hr = (HRESULT)Vkd3dRpcCreateCmdList(
        d->handle, node_mask, (uint32_t)type, 0ull, 0ull, &h);
    if (FAILED(hr) || !h) return FAILED(hr) ? hr : E_FAIL;
    return d3d12_pe_create_cmdlist_obj(d, h, type, riid, out_cl);
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_prot_sess(
    ID3D12Device8 *This, const D3D12_PROTECTED_RESOURCE_SESSION_DESC *desc,
    REFIID riid, void **sess) {
    (void)This; (void)desc; (void)riid;
    if (sess) *sess = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_committed1(
    ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hflags,
    const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv,
    ID3D12ProtectedResourceSession *prot, REFIID riid, void **out_res) {
    (void)prot;
    return This->lpVtbl->CreateCommittedResource(This, hp, hflags, rd, state, cv, riid, out_res);
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_heap1(
    ID3D12Device8 *This, const D3D12_HEAP_DESC *desc, ID3D12ProtectedResourceSession *prot,
    REFIID riid, void **out_hp) {
    (void)prot;
    return This->lpVtbl->CreateHeap(This, desc, riid, out_hp);
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_reserved1(
    ID3D12Device8 *This, const D3D12_RESOURCE_DESC *rd, D3D12_RESOURCE_STATES state,
    const D3D12_CLEAR_VALUE *cv, ID3D12ProtectedResourceSession *prot,
    REFIID riid, void **out_res) {
    (void)prot;
    return This->lpVtbl->CreateReservedResource(This, rd, state, cv, riid, out_res);
}

D3D12_RESOURCE_ALLOCATION_INFO *STDMETHODCALLTYPE d3d12_pe_dev_get_alloc_info1(
    ID3D12Device8 *This, D3D12_RESOURCE_ALLOCATION_INFO *ret, UINT vis_mask,
    UINT num_descs, const D3D12_RESOURCE_DESC *descs, D3D12_RESOURCE_ALLOCATION_INFO1 *info1) {
    if (!ret) return ret;
    bs_wine_patron_zero(ret, sizeof(*ret));
    if (!descs || num_descs == 0u) return ret;

    uint64_t total_sz = 0ull, total_al = 0ull;
    (void)Vkd3dRpcGetResAllocInfo(((d3d12_pe_device_t *)This)->handle, vis_mask, descs, num_descs,
                                  &total_sz, &total_al);
    if (info1) {
        uint64_t cur_off = 0ull;
        for (UINT i = 0u; i < num_descs; i++) {
            uint64_t sz = 0ull, al = 0ull;
            (void)Vkd3dRpcGetResAllocInfo(((d3d12_pe_device_t *)This)->handle, vis_mask,
                                          &descs[i], 1u, &sz, &al);
            uint64_t eff_al = al ? al : 65536ull;
            cur_off = (cur_off + eff_al - 1ull) & ~(eff_al - 1ull);
            info1[i].Offset      = cur_off;
            info1[i].Alignment   = al;
            info1[i].SizeInBytes = sz;
            cur_off += sz;
        }
    }
    ret->SizeInBytes = total_sz;
    ret->Alignment   = total_al;
    return ret;
}

/* ---- ID3D12Device5..7 ---- */

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_lifetime(
    ID3D12Device8 *This, ID3D12LifetimeOwner *owner, REFIID riid, void **tracker) {
    (void)This; (void)owner; (void)riid;
    if (tracker) *tracker = NULL;
    d3d12_pe_log_stub("ID3D12Device5::CreateLifetimeTracker");
    return E_NOTIMPL;
}

void STDMETHODCALLTYPE d3d12_pe_dev_remove_device(ID3D12Device8 *This) { (void)This; }

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enum_meta(
    ID3D12Device8 *This, UINT *count, D3D12_META_COMMAND_DESC *descs) {
    (void)This; (void)descs;
    if (count) *count = 0u;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_enum_meta_params(
    ID3D12Device8 *This, const GUID *const cmd_id, D3D12_META_COMMAND_PARAMETER_STAGE stage,
    UINT *total_bytes, UINT *param_count, D3D12_META_COMMAND_PARAMETER_DESC *descs) {
    (void)This; (void)cmd_id; (void)stage; (void)descs;
    if (total_bytes) *total_bytes = 0u;
    if (param_count) *param_count = 0u;
    return E_INVALIDARG;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_meta(
    ID3D12Device8 *This, const GUID *const cmd_id, UINT node_mask, const void *params,
    SIZE_T params_bytes, REFIID riid, void **out_meta) {
    (void)This; (void)cmd_id; (void)node_mask; (void)params; (void)params_bytes; (void)riid;
    if (out_meta) *out_meta = NULL;
    d3d12_pe_log_stub("ID3D12Device5::CreateMetaCommand");
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_state_obj(
    ID3D12Device8 *This, const D3D12_STATE_OBJECT_DESC *desc, REFIID riid, void **out_so) {
    (void)This; (void)desc; (void)riid;
    if (out_so) *out_so = NULL;
    d3d12_pe_log_stub("ID3D12Device5::CreateStateObject");
    return E_NOTIMPL;
}

void STDMETHODCALLTYPE d3d12_pe_dev_get_rt_prebuild(
    ID3D12Device8 *This, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS *desc,
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO *info) {
    (void)This; (void)desc;
    if (info) bs_wine_patron_zero(info, sizeof(*info));
    d3d12_pe_log_stub("ID3D12Device5::GetRaytracingAccelerationStructurePrebuildInfo");
}

D3D12_DRIVER_MATCHING_IDENTIFIER_STATUS STDMETHODCALLTYPE d3d12_pe_dev_check_driver_id(
    ID3D12Device8 *This, D3D12_SERIALIZED_DATA_TYPE data_type,
    const D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER *id) {
    (void)This; (void)data_type; (void)id;
    return D3D12_DRIVER_MATCHING_IDENTIFIER_COMPATIBLE_WITH_DEVICE;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_set_bg_mode(
    ID3D12Device8 *This, D3D12_BACKGROUND_PROCESSING_MODE mode,
    D3D12_MEASUREMENTS_ACTION action, HANDLE ev, WINBOOL *further_desired) {
    (void)This; (void)mode; (void)action;
    if (further_desired) *further_desired = FALSE;
    if (ev) (void)SetEvent(ev);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_add_to_state_obj(
    ID3D12Device8 *This, const D3D12_STATE_OBJECT_DESC *addition,
    ID3D12StateObject *base, REFIID riid, void **out_so) {
    (void)This; (void)addition; (void)base; (void)riid;
    if (out_so) *out_so = NULL;
    d3d12_pe_log_stub("ID3D12Device7::AddToStateObject");
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_prot_sess1(
    ID3D12Device8 *This, const D3D12_PROTECTED_RESOURCE_SESSION_DESC1 *desc,
    REFIID riid, void **sess) {
    (void)This; (void)desc; (void)riid;
    if (sess) *sess = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}

/* ---- ID3D12Device8 ---- */

D3D12_RESOURCE_ALLOCATION_INFO *STDMETHODCALLTYPE d3d12_pe_dev_get_alloc_info2(
    ID3D12Device8 *This, D3D12_RESOURCE_ALLOCATION_INFO *ret, UINT vis_mask,
    UINT num_descs, const D3D12_RESOURCE_DESC1 *descs, D3D12_RESOURCE_ALLOCATION_INFO1 *info1) {
    if (!ret) return ret;
    bs_wine_patron_zero(ret, sizeof(*ret));
    if (!descs || num_descs == 0u || num_descs > 64u) return ret;
    D3D12_RESOURCE_DESC d0[64];
    for (UINT i = 0u; i < num_descs; i++) res_desc1_to_desc0(&descs[i], &d0[i]);
    return d3d12_pe_dev_get_alloc_info1(This, ret, vis_mask, num_descs, d0, info1);
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_committed2(
    ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hflags,
    const D3D12_RESOURCE_DESC1 *rd, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv,
    ID3D12ProtectedResourceSession *prot, REFIID riid, void **out_res) {
    (void)prot;
    if (!rd) return E_INVALIDARG;
    D3D12_RESOURCE_DESC d0;
    res_desc1_to_desc0(rd, &d0);
    return This->lpVtbl->CreateCommittedResource(This, hp, hflags, &d0, state, cv, riid, out_res);
}

HRESULT STDMETHODCALLTYPE d3d12_pe_dev_create_placed1(
    ID3D12Device8 *This, ID3D12Heap *heap, UINT64 heap_off, const D3D12_RESOURCE_DESC1 *rd,
    D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv, REFIID riid, void **out_res) {
    if (!rd) return E_INVALIDARG;
    D3D12_RESOURCE_DESC d0;
    res_desc1_to_desc0(rd, &d0);
    return This->lpVtbl->CreatePlacedResource(This, heap, heap_off, &d0, state, cv, riid, out_res);
}

void STDMETHODCALLTYPE d3d12_pe_dev_create_sf_uav(
    ID3D12Device8 *This, ID3D12Resource *target, ID3D12Resource *feedback,
    D3D12_CPU_DESCRIPTOR_HANDLE dst_desc) {
    (void)This; (void)target; (void)feedback; (void)dst_desc;
    d3d12_pe_log_stub("ID3D12Device8::CreateSamplerFeedbackUnorderedAccessView");
}

void STDMETHODCALLTYPE d3d12_pe_dev_get_footprints1(
    ID3D12Device8 *This, const D3D12_RESOURCE_DESC1 *rd, UINT first_sub, UINT num_sub,
    UINT64 base_off, D3D12_PLACED_SUBRESOURCE_FOOTPRINT *layouts, UINT *num_rows,
    UINT64 *row_sizes, UINT64 *total_bytes) {
    if (!rd) return;
    D3D12_RESOURCE_DESC d0;
    res_desc1_to_desc0(rd, &d0);
    This->lpVtbl->GetCopyableFootprints(
        This, &d0, first_sub, num_sub, base_off, layouts, num_rows, row_sizes, total_bytes);
}

/*
 * vkd3d.patron/native/bs_vkd3d_rpc_objs.c
 * Typed p_vkd3d_wine_ops_t handlers for Groups A, B, and C (Info/Device/Queries,
 * Pipelines/Heaps/Resources/Views/Fences, Queues & SwapChains).
 * Dispatched strictly by bs-patron-winegen's generated vkd3d_wine_host.c.
 */
#include "bs_vkd3d_rpc_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RPC_MAX_SUBRES      256u
#define RPC_MAX_ALLOC_DESCS 64u
#define RPC_MAX_EXEC_LISTS  256u
#define RPC_MAX_RS_PARAMS   64u
#define RPC_MAX_RS_RANGES   256u
#define RPC_MAX_RS_SAMPLERS 64u
#define RPC_MAX_CMD_ARGS    32u
#define RPC_MAX_COPY_RANGES 512u
#define RPC_HR_BUF_SMALL    ((HRESULT)0x8007007Au)

static int alloc_obj_hr(bs_vkd3d_rpc_t *r, HRESULT hr, uint32_t kind, void *obj,
                        uint64_t *out_h, int32_t *out_ret) {
    *out_h   = 0ull;
    *out_ret = (int32_t)hr;
    if (SUCCEEDED(hr) && obj) {
        uint64_t h = bs_vkd3d_rpc_handle_alloc(r, kind, obj);
        if (h == 0ull) {
            bs_vkd3d_rpc_handle_unref(obj);
            *out_ret = (int32_t)E_OUTOFMEMORY;
        } else {
            *out_h = h;
        }
    }
    return BS_FORGE_OK;
}

/* ---- Group A: Info, Device, Queries ---- */

static int op_get_info(void *vctx, void *info_buf, uint32_t info_cap, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!info_buf || info_cap < (uint32_t)sizeof(p_vkd3d_rpc_info_t)) {
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    p_vkd3d_rpc_info_t info;
    memset(&info, 0, sizeof(info));
    info.pod_version    = P_VKD3D_RPC_POD_VER;
    info.vk_api_version = bs_vkd3d_native_get_vk_api_version(bs_vkd3d_rpc_native_ctx(r));

    bs_temper_profile_t tp;
    if (bs_vkd3d_rpc_get_temper(r, &tp)) {
        info.temper_present    = 1u;
        info.temper_overridden = tp.is_overridden;
        info.gpu_family        = tp.apple_gpu_family;
        info.feature_mask      = (uint32_t)(tp.hw_features & 0xFFFFFFFFull);
        info.max_tex_2d        = tp.max_tex_dim_2d;
        info.max_buffer_bytes  = tp.max_buffer_bytes;
        info.unified_mem_bytes = tp.phys_mem_bytes;
        snprintf(info.chip_name, sizeof(info.chip_name), "%s", tp.chip_name);
        snprintf(info.device_name, sizeof(info.device_name), "Blacksmith %s (%s)",
                 tp.chip_name, tp.gpu_arch[0] ? tp.gpu_arch : "Metal 4");
    }
    memcpy(info_buf, &info, sizeof(info));
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_create_device(void *vctx, uint32_t min_fl, uint64_t *dev_h,
                            void *desc_inc, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    *dev_h = 0ull;
    void *raw_dev = NULL;
    int rc = bs_vkd3d_native_create_device_raw(
        bs_vkd3d_rpc_native_ctx(r), min_fl ? min_fl : (uint32_t)D3D_FEATURE_LEVEL_11_0, &raw_dev);
    if (rc != P_VKD3D_OK || !raw_dev) {
        *out_ret = (int32_t)E_FAIL;
        return BS_FORGE_OK;
    }
    ID3D12Device *dev = (ID3D12Device *)raw_dev;
    uint64_t h = bs_vkd3d_rpc_handle_alloc(r, BS_VKD3D_OBJ_DEVICE, dev);
    if (h == 0ull) {
        ID3D12Device_Release(dev);
        *out_ret = (int32_t)E_OUTOFMEMORY;
        return BS_FORGE_OK;
    }
    if (desc_inc) {
        uint32_t inc[4] = {
            ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV),
            ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER),
            ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV),
            ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV),
        };
        memcpy(desc_inc, inc, sizeof(inc));
    }
    *dev_h   = h;
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_release_obj(void *vctx, uint64_t handle, int32_t *out_ret) {
    int ok = bs_vkd3d_rpc_handle_release((bs_vkd3d_rpc_t *)vctx, handle);
    *out_ret = ok ? (int32_t)S_OK : (int32_t)E_INVALIDARG;
    return BS_FORGE_OK;
}

static int op_check_feature(void *vctx, uint64_t dev_h, uint32_t feature,
                            const void *feat_in, void *feat_out, uint32_t data_size,
                            int32_t *out_ret) {
    if (!feat_in || !feat_out || data_size == 0u || data_size > 4096u) {
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    if (feat_out != feat_in) memcpy(feat_out, feat_in, data_size);
    *out_ret = (int32_t)ID3D12Device_CheckFeatureSupport(dev, (D3D12_FEATURE)feature, feat_out, data_size);
    bs_vkd3d_rpc_handle_unref(dev);
    return BS_FORGE_OK;
}

static HRESULT serialize_rs_v1_0(uint32_t flags, const p_vkd3d_rpc_root_param_t *wp, uint32_t np,
                                 const D3D12_DESCRIPTOR_RANGE1 *wr, uint32_t nr,
                                 const D3D12_STATIC_SAMPLER_DESC *ws, uint32_t ns,
                                 ID3DBlob **out_blob) {
    D3D12_ROOT_PARAMETER params[RPC_MAX_RS_PARAMS];
    D3D12_DESCRIPTOR_RANGE ranges[RPC_MAX_RS_RANGES];
    memset(params, 0, sizeof(params));
    memset(ranges, 0, sizeof(ranges));
    for (uint32_t i = 0u; i < nr; i++) {
        ranges[i].RangeType                         = wr[i].RangeType;
        ranges[i].NumDescriptors                    = wr[i].NumDescriptors;
        ranges[i].BaseShaderRegister                = wr[i].BaseShaderRegister;
        ranges[i].RegisterSpace                     = wr[i].RegisterSpace;
        ranges[i].OffsetInDescriptorsFromTableStart = wr[i].OffsetInDescriptorsFromTableStart;
    }
    for (uint32_t i = 0u; i < np; i++) {
        params[i].ParameterType    = (D3D12_ROOT_PARAMETER_TYPE)wp[i].param_type;
        params[i].ShaderVisibility = (D3D12_SHADER_VISIBILITY)wp[i].shader_visibility;
        if (wp[i].param_type == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) {
            if (wp[i].a + wp[i].b > nr) return E_INVALIDARG;
            params[i].DescriptorTable.NumDescriptorRanges = wp[i].b;
            params[i].DescriptorTable.pDescriptorRanges   = wp[i].b ? &ranges[wp[i].a] : NULL;
        } else if (wp[i].param_type == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
            params[i].Constants.ShaderRegister = wp[i].a;
            params[i].Constants.RegisterSpace  = wp[i].b;
            params[i].Constants.Num32BitValues = wp[i].c;
        } else {
            params[i].Descriptor.ShaderRegister = wp[i].a;
            params[i].Descriptor.RegisterSpace  = wp[i].b;
        }
    }
    D3D12_ROOT_SIGNATURE_DESC rsd = { np, np ? params : NULL, ns, ns ? ws : NULL, (D3D12_ROOT_SIGNATURE_FLAGS)flags };
    ID3DBlob *err = NULL;
    HRESULT hr = vkd3d_serialize_root_signature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, out_blob, &err);
    if (err) ID3D10Blob_Release(err);
    return hr;
}

static HRESULT serialize_rs_v1_1(uint32_t flags, const p_vkd3d_rpc_root_param_t *wp, uint32_t np,
                                 const D3D12_DESCRIPTOR_RANGE1 *wr, uint32_t nr,
                                 const D3D12_STATIC_SAMPLER_DESC *ws, uint32_t ns,
                                 ID3DBlob **out_blob) {
    D3D12_ROOT_PARAMETER1 params[RPC_MAX_RS_PARAMS];
    memset(params, 0, sizeof(params));
    for (uint32_t i = 0u; i < np; i++) {
        params[i].ParameterType    = (D3D12_ROOT_PARAMETER_TYPE)wp[i].param_type;
        params[i].ShaderVisibility = (D3D12_SHADER_VISIBILITY)wp[i].shader_visibility;
        if (wp[i].param_type == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) {
            if (wp[i].a + wp[i].b > nr) return E_INVALIDARG;
            params[i].DescriptorTable.NumDescriptorRanges = wp[i].b;
            params[i].DescriptorTable.pDescriptorRanges   = wp[i].b ? &wr[wp[i].a] : NULL;
        } else if (wp[i].param_type == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
            params[i].Constants.ShaderRegister = wp[i].a;
            params[i].Constants.RegisterSpace  = wp[i].b;
            params[i].Constants.Num32BitValues = wp[i].c;
        } else {
            params[i].Descriptor.ShaderRegister = wp[i].a;
            params[i].Descriptor.RegisterSpace  = wp[i].b;
            params[i].Descriptor.Flags          = (D3D12_ROOT_DESCRIPTOR_FLAGS)wp[i].c;
        }
    }
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC vrs;
    memset(&vrs, 0, sizeof(vrs));
    vrs.Version                    = D3D_ROOT_SIGNATURE_VERSION_1_1;
    vrs.Desc_1_1.NumParameters     = np;
    vrs.Desc_1_1.pParameters       = np ? params : NULL;
    vrs.Desc_1_1.NumStaticSamplers = ns;
    vrs.Desc_1_1.pStaticSamplers   = ns ? ws : NULL;
    vrs.Desc_1_1.Flags             = (D3D12_ROOT_SIGNATURE_FLAGS)flags;
    ID3DBlob *err = NULL;
    HRESULT hr = vkd3d_serialize_versioned_root_signature(&vrs, out_blob, &err);
    if (err) ID3D10Blob_Release(err);
    return hr;
}

static int op_serialize_root_sig(void *vctx, uint32_t version, uint32_t flags,
                                 const void *params, uint32_t num_params,
                                 const void *ranges, uint32_t num_ranges,
                                 const void *samplers, uint32_t num_samplers,
                                 void *out_blob, uint32_t out_cap,
                                 uint32_t *out_bytes, int32_t *out_ret) {
    (void)vctx;
    *out_bytes = 0u;
    if (num_params > RPC_MAX_RS_PARAMS || num_ranges > RPC_MAX_RS_RANGES ||
        num_samplers > RPC_MAX_RS_SAMPLERS ||
        (num_params && !params) || (num_ranges && !ranges) || (num_samplers && !samplers)) {
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    ID3DBlob *blob = NULL;
    HRESULT hr = (version == (uint32_t)D3D_ROOT_SIGNATURE_VERSION_1_1)
                     ? serialize_rs_v1_1(flags, (const p_vkd3d_rpc_root_param_t *)params, num_params,
                                         (const D3D12_DESCRIPTOR_RANGE1 *)ranges, num_ranges,
                                         (const D3D12_STATIC_SAMPLER_DESC *)samplers, num_samplers, &blob)
                     : serialize_rs_v1_0(flags, (const p_vkd3d_rpc_root_param_t *)params, num_params,
                                         (const D3D12_DESCRIPTOR_RANGE1 *)ranges, num_ranges,
                                         (const D3D12_STATIC_SAMPLER_DESC *)samplers, num_samplers, &blob);
    if (SUCCEEDED(hr) && blob) {
        uint32_t sz = (uint32_t)ID3D10Blob_GetBufferSize(blob);
        *out_bytes = sz;
        if (!out_blob || out_cap < sz) {
            hr = RPC_HR_BUF_SMALL;
        } else if (sz > 0u) {
            memcpy(out_blob, ID3D10Blob_GetBufferPointer(blob), sz);
        }
        ID3D10Blob_Release(blob);
    }
    *out_ret = (int32_t)hr;
    return BS_FORGE_OK;
}

static int op_get_copyable_footprints(void *vctx, uint64_t dev_h, const void *res_desc,
                                      uint32_t first_sub, uint32_t num_sub, uint64_t base_off,
                                      void *layouts, void *num_rows, void *row_sizes,
                                      uint64_t *total_bytes, int32_t *out_ret) {
    *total_bytes = 0ull;
    if (!res_desc || num_sub == 0u || num_sub > RPC_MAX_SUBRES) {
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }

    D3D12_RESOURCE_DESC rd;
    memcpy(&rd, res_desc, sizeof(rd));
    UINT64 tot = 0ull;
    ID3D12Device_GetCopyableFootprints(dev, &rd, first_sub, num_sub, base_off,
                                       (D3D12_PLACED_SUBRESOURCE_FOOTPRINT *)layouts,
                                       (UINT *)num_rows, (UINT64 *)row_sizes, &tot);
    bs_vkd3d_rpc_handle_unref(dev);
    *total_bytes = tot;
    *out_ret     = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_get_res_alloc_info(void *vctx, uint64_t dev_h, uint32_t vis_mask,
                                 const void *descs, uint32_t num_descs,
                                 uint64_t *size_bytes, uint64_t *alignment, int32_t *out_ret) {
    *size_bytes = 0ull; *alignment = 0ull;
    if (!descs || num_descs == 0u || num_descs > RPC_MAX_ALLOC_DESCS) {
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    D3D12_RESOURCE_ALLOCATION_INFO ai =
        ID3D12Device_GetResourceAllocationInfo(dev, vis_mask, num_descs, (const D3D12_RESOURCE_DESC *)descs);
    bs_vkd3d_rpc_handle_unref(dev);
    *size_bytes = ai.SizeInBytes;
    *alignment  = ai.Alignment;
    *out_ret    = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_create_query_heap(void *vctx, uint64_t dev_h, uint32_t type, uint32_t count,
                                uint32_t node_mask, uint64_t *qh_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_QUERY_HEAP, NULL, qh_h, out_ret);
    D3D12_QUERY_HEAP_DESC qd = { (D3D12_QUERY_HEAP_TYPE)type, count, node_mask };
    ID3D12QueryHeap *qh = NULL;
    HRESULT hr = ID3D12Device_CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qh);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_QUERY_HEAP, qh, qh_h, out_ret);
}

/* ---- Group B: Queues, Allocators, CmdLists, Pipelines, Heaps, Resources, Views, Fences ---- */

static int op_create_queue(void *vctx, uint64_t dev_h, uint32_t type, int32_t priority,
                           uint32_t flags, uint32_t node_mask, uint64_t *queue_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_QUEUE, NULL, queue_h, out_ret);
    D3D12_COMMAND_QUEUE_DESC qd = {
        (D3D12_COMMAND_LIST_TYPE)type, priority, (D3D12_COMMAND_QUEUE_FLAGS)flags, node_mask,
    };
    ID3D12CommandQueue *q = NULL;
    HRESULT hr = ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_QUEUE, q, queue_h, out_ret);
}

static int op_create_allocator(void *vctx, uint64_t dev_h, uint32_t type,
                               uint64_t *alloc_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_ALLOCATOR, NULL, alloc_h, out_ret);
    ID3D12CommandAllocator *al = NULL;
    HRESULT hr = ID3D12Device_CreateCommandAllocator(
        dev, (D3D12_COMMAND_LIST_TYPE)type, &IID_ID3D12CommandAllocator, (void **)&al);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_ALLOCATOR, al, alloc_h, out_ret);
}

static int op_reset_allocator(void *vctx, uint64_t alloc_h, int32_t *out_ret) {
    ID3D12CommandAllocator *al = (ID3D12CommandAllocator *)bs_vkd3d_rpc_handle_acquire(
        (bs_vkd3d_rpc_t *)vctx, alloc_h, BS_VKD3D_OBJ_ALLOCATOR);
    if (!al) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *out_ret = (int32_t)ID3D12CommandAllocator_Reset(al);
    bs_vkd3d_rpc_handle_unref(al);
    return BS_FORGE_OK;
}

static int op_create_cmdlist(void *vctx, uint64_t dev_h, uint32_t node_mask, uint32_t type,
                             uint64_t alloc_h, uint64_t init_pso_h, uint64_t *cl_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) {
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_CMDLIST, NULL, cl_h, out_ret);
    }
    if (alloc_h == 0ull) {
        ID3D12Device4 *dev4 = NULL;
        HRESULT hr = ID3D12Device_QueryInterface(dev, &IID_ID3D12Device4, (void **)&dev4);
        ID3D12GraphicsCommandList *cl = NULL;
        if (SUCCEEDED(hr) && dev4) {
            hr = ID3D12Device4_CreateCommandList1(
                dev4, node_mask, (D3D12_COMMAND_LIST_TYPE)type, D3D12_COMMAND_LIST_FLAG_NONE,
                &IID_ID3D12GraphicsCommandList, (void **)&cl);
            ID3D12Device4_Release(dev4);
        }
        bs_vkd3d_rpc_handle_unref(dev);
        return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_CMDLIST, cl, cl_h, out_ret);
    }
    ID3D12CommandAllocator *al =
        (ID3D12CommandAllocator *)bs_vkd3d_rpc_handle_acquire(r, alloc_h, BS_VKD3D_OBJ_ALLOCATOR);
    ID3D12PipelineState *pso = init_pso_h
        ? (ID3D12PipelineState *)bs_vkd3d_rpc_handle_acquire(r, init_pso_h, BS_VKD3D_OBJ_PSO) : NULL;
    if (!al || (init_pso_h && !pso)) {
        bs_vkd3d_rpc_handle_unref(pso); bs_vkd3d_rpc_handle_unref(al); bs_vkd3d_rpc_handle_unref(dev);
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_CMDLIST, NULL, cl_h, out_ret);
    }
    ID3D12GraphicsCommandList *cl = NULL;
    HRESULT hr = ID3D12Device_CreateCommandList(
        dev, node_mask, (D3D12_COMMAND_LIST_TYPE)type, al, pso, &IID_ID3D12GraphicsCommandList, (void **)&cl);
    bs_vkd3d_rpc_handle_unref(pso); bs_vkd3d_rpc_handle_unref(al); bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_CMDLIST, cl, cl_h, out_ret);
}

static int op_create_root_sig(void *vctx, uint64_t dev_h, uint32_t node_mask,
                              const void *blob, uint32_t blob_len, uint64_t *rs_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!blob || blob_len == 0u) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_ROOT_SIG, NULL, rs_h, out_ret);
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_ROOT_SIG, NULL, rs_h, out_ret);
    ID3D12RootSignature *rs = NULL;
    HRESULT hr = ID3D12Device_CreateRootSignature(
        dev, node_mask, blob, blob_len, &IID_ID3D12RootSignature, (void **)&rs);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_ROOT_SIG, rs, rs_h, out_ret);
}

static int op_create_gfx_pso(void *vctx, uint64_t dev_h, uint64_t rs_h, const void *state,
                             const void *elems_in, uint32_t num_elems,
                             const void *vs, uint32_t vs_len, const void *ps, uint32_t ps_len,
                             const void *ds, uint32_t ds_len, const void *hs, uint32_t hs_len,
                             const void *gs, uint32_t gs_len, uint64_t *pso_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!state || num_elems > P_VKD3D_RPC_MAX_INPUT_ELEMS || (num_elems && !elems_in)) {
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_PSO, NULL, pso_h, out_ret);
    }
    p_vkd3d_rpc_gfx_pso_state_t st;
    memcpy(&st, state, sizeof(st));
    if (st.num_render_targets > P_VKD3D_RPC_MAX_RTVS) {
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_PSO, NULL, pso_h, out_ret);
    }

    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    ID3D12RootSignature *rs = rs_h
        ? (ID3D12RootSignature *)bs_vkd3d_rpc_handle_acquire(r, rs_h, BS_VKD3D_OBJ_ROOT_SIG) : NULL;
    if (!dev || (rs_h && !rs)) {
        bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_PSO, NULL, pso_h, out_ret);
    }

    p_vkd3d_rpc_input_elem_t we[P_VKD3D_RPC_MAX_INPUT_ELEMS];
    D3D12_INPUT_ELEMENT_DESC de[P_VKD3D_RPC_MAX_INPUT_ELEMS];
    for (uint32_t i = 0u; i < num_elems; i++) {
        memcpy(&we[i], (const uint8_t *)elems_in + i * sizeof(we[i]), sizeof(we[i]));
        we[i].semantic_name[P_VKD3D_RPC_SEMANTIC_MAX - 1u] = '\0';
        de[i].SemanticName         = we[i].semantic_name;
        de[i].SemanticIndex        = we[i].semantic_index;
        de[i].Format               = (DXGI_FORMAT)we[i].format;
        de[i].InputSlot            = we[i].input_slot;
        de[i].AlignedByteOffset    = we[i].aligned_byte_offset;
        de[i].InputSlotClass       = (D3D12_INPUT_CLASSIFICATION)we[i].input_slot_class;
        de[i].InstanceDataStepRate = we[i].instance_data_step_rate;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
    memset(&pd, 0, sizeof(pd));
    pd.pRootSignature = rs;
    pd.VS.pShaderBytecode = vs; pd.VS.BytecodeLength = vs_len;
    pd.PS.pShaderBytecode = ps; pd.PS.BytecodeLength = ps_len;
    pd.DS.pShaderBytecode = ds; pd.DS.BytecodeLength = ds_len;
    pd.HS.pShaderBytecode = hs; pd.HS.BytecodeLength = hs_len;
    pd.GS.pShaderBytecode = gs; pd.GS.BytecodeLength = gs_len;
    memcpy(&pd.BlendState, st.blend_raw, sizeof(pd.BlendState));
    pd.SampleMask = st.sample_mask;
    memcpy(&pd.RasterizerState, st.rast_raw, sizeof(pd.RasterizerState));
    memcpy(&pd.DepthStencilState, st.ds_raw, sizeof(pd.DepthStencilState));
    pd.InputLayout.pInputElementDescs = num_elems ? de : NULL;
    pd.InputLayout.NumElements        = num_elems;
    pd.IBStripCutValue                = (D3D12_INDEX_BUFFER_STRIP_CUT_VALUE)st.ib_strip_cut_value;
    pd.PrimitiveTopologyType          = (D3D12_PRIMITIVE_TOPOLOGY_TYPE)st.prim_topology_type;
    pd.NumRenderTargets               = st.num_render_targets;
    for (uint32_t i = 0u; i < P_VKD3D_RPC_MAX_RTVS; i++) pd.RTVFormats[i] = (DXGI_FORMAT)st.rtv_formats[i];
    pd.DSVFormat          = (DXGI_FORMAT)st.dsv_format;
    pd.SampleDesc.Count   = st.sample_count ? st.sample_count : 1u;
    pd.SampleDesc.Quality = st.sample_quality;
    pd.NodeMask           = st.node_mask;
    pd.Flags              = (D3D12_PIPELINE_STATE_FLAGS)st.flags;

    ID3D12PipelineState *pso = NULL;
    HRESULT hr = ID3D12Device_CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void **)&pso);
    bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_PSO, pso, pso_h, out_ret);
}

static int op_create_comp_pso(void *vctx, uint64_t dev_h, uint64_t rs_h, const void *cs,
                              uint32_t cs_len, uint32_t node_mask, uint32_t flags,
                              uint64_t *pso_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!cs || cs_len == 0u) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_PSO, NULL, pso_h, out_ret);
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    ID3D12RootSignature *rs = rs_h
        ? (ID3D12RootSignature *)bs_vkd3d_rpc_handle_acquire(r, rs_h, BS_VKD3D_OBJ_ROOT_SIG) : NULL;
    if (!dev || (rs_h && !rs)) {
        bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_PSO, NULL, pso_h, out_ret);
    }
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd;
    memset(&cd, 0, sizeof(cd));
    cd.pRootSignature = rs; cd.CS.pShaderBytecode = cs; cd.CS.BytecodeLength = cs_len;
    cd.NodeMask = node_mask; cd.Flags = (D3D12_PIPELINE_STATE_FLAGS)flags;
    ID3D12PipelineState *pso = NULL;
    HRESULT hr = ID3D12Device_CreateComputePipelineState(dev, &cd, &IID_ID3D12PipelineState, (void **)&pso);
    bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_PSO, pso, pso_h, out_ret);
}

static int op_create_cmd_sig(void *vctx, uint64_t dev_h, uint64_t rs_h, uint32_t byte_stride,
                             const void *args, uint32_t num_args, uint32_t node_mask,
                             uint64_t *csig_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!args || num_args == 0u || num_args > RPC_MAX_CMD_ARGS) {
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_CMD_SIG, NULL, csig_h, out_ret);
    }
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    ID3D12RootSignature *rs = rs_h
        ? (ID3D12RootSignature *)bs_vkd3d_rpc_handle_acquire(r, rs_h, BS_VKD3D_OBJ_ROOT_SIG) : NULL;
    if (!dev || (rs_h && !rs)) {
        bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
        return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_CMD_SIG, NULL, csig_h, out_ret);
    }
    D3D12_COMMAND_SIGNATURE_DESC csd = {
        byte_stride, num_args, (const D3D12_INDIRECT_ARGUMENT_DESC *)args, node_mask,
    };
    ID3D12CommandSignature *csig = NULL;
    HRESULT hr = ID3D12Device_CreateCommandSignature(dev, &csd, rs, &IID_ID3D12CommandSignature, (void **)&csig);
    bs_vkd3d_rpc_handle_unref(rs); bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_CMD_SIG, csig, csig_h, out_ret);
}

static int op_create_heap(void *vctx, uint64_t dev_h, uint64_t size_bytes, uint64_t alignment,
                          const void *props, uint32_t flags, uint64_t *heap_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!props) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_HEAP, NULL, heap_h, out_ret);
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_HEAP, NULL, heap_h, out_ret);
    D3D12_HEAP_DESC hd;
    memset(&hd, 0, sizeof(hd));
    hd.SizeInBytes = size_bytes;
    memcpy(&hd.Properties, props, sizeof(hd.Properties));
    hd.Alignment = alignment;
    hd.Flags     = (D3D12_HEAP_FLAGS)flags;
    ID3D12Heap *heap = NULL;
    HRESULT hr = ID3D12Device_CreateHeap(dev, &hd, &IID_ID3D12Heap, (void **)&heap);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_HEAP, heap, heap_h, out_ret);
}

static int finish_res(bs_vkd3d_rpc_t *r, HRESULT hr, ID3D12Resource *res,
                      uint64_t *res_h, uint64_t *gpu_va, int32_t *out_ret) {
    *res_h = 0ull; *gpu_va = 0ull; *out_ret = (int32_t)hr;
    if (SUCCEEDED(hr) && res) {
        *gpu_va = ID3D12Resource_GetGPUVirtualAddress(res);
        *res_h  = bs_vkd3d_rpc_handle_alloc(r, BS_VKD3D_OBJ_RESOURCE, res);
        if (*res_h == 0ull) {
            ID3D12Resource_Release(res);
            *gpu_va = 0ull; *out_ret = (int32_t)E_OUTOFMEMORY;
        }
    }
    return BS_FORGE_OK;
}

static int op_create_committed_res(void *vctx, uint64_t dev_h, const void *heap_props,
                                   uint32_t heap_flags, const void *res_desc, uint32_t init_state,
                                   const void *clear_val, uint64_t *res_h, uint64_t *gpu_va,
                                   int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!heap_props || !res_desc) return finish_res(r, E_INVALIDARG, NULL, res_h, gpu_va, out_ret);
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return finish_res(r, E_INVALIDARG, NULL, res_h, gpu_va, out_ret);
    D3D12_HEAP_PROPERTIES hp;
    D3D12_RESOURCE_DESC rd;
    D3D12_CLEAR_VALUE cv;
    memcpy(&hp, heap_props, sizeof(hp));
    memcpy(&rd, res_desc, sizeof(rd));
    if (clear_val) memcpy(&cv, clear_val, sizeof(cv));
    ID3D12Resource *res = NULL;
    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, (D3D12_HEAP_FLAGS)heap_flags, &rd, (D3D12_RESOURCE_STATES)init_state,
        clear_val ? &cv : NULL, &IID_ID3D12Resource, (void **)&res);
    bs_vkd3d_rpc_handle_unref(dev);
    return finish_res(r, hr, res, res_h, gpu_va, out_ret);
}

static int op_create_placed_res(void *vctx, uint64_t dev_h, uint64_t heap_h, uint64_t heap_off,
                                const void *res_desc, uint32_t init_state, const void *clear_val,
                                uint64_t *res_h, uint64_t *gpu_va, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!res_desc) return finish_res(r, E_INVALIDARG, NULL, res_h, gpu_va, out_ret);
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    ID3D12Heap *heap  = (ID3D12Heap *)bs_vkd3d_rpc_handle_acquire(r, heap_h, BS_VKD3D_OBJ_HEAP);
    if (!dev || !heap) {
        bs_vkd3d_rpc_handle_unref(heap); bs_vkd3d_rpc_handle_unref(dev);
        return finish_res(r, E_INVALIDARG, NULL, res_h, gpu_va, out_ret);
    }
    D3D12_RESOURCE_DESC rd;
    D3D12_CLEAR_VALUE cv;
    memcpy(&rd, res_desc, sizeof(rd));
    if (clear_val) memcpy(&cv, clear_val, sizeof(cv));
    ID3D12Resource *res = NULL;
    HRESULT hr = ID3D12Device_CreatePlacedResource(
        dev, heap, heap_off, &rd, (D3D12_RESOURCE_STATES)init_state,
        clear_val ? &cv : NULL, &IID_ID3D12Resource, (void **)&res);
    bs_vkd3d_rpc_handle_unref(heap); bs_vkd3d_rpc_handle_unref(dev);
    return finish_res(r, hr, res, res_h, gpu_va, out_ret);
}

static int op_res_map(void *vctx, uint64_t res_h, uint32_t subres, uint32_t has_range,
                      uint64_t begin, uint64_t end, uint64_t *host_ptr, int32_t *out_ret) {
    *host_ptr = 0ull;
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(
        (bs_vkd3d_rpc_t *)vctx, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!res) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    D3D12_RANGE rng = { (SIZE_T)begin, (SIZE_T)end };
    void *ptr = NULL;
    HRESULT hr = ID3D12Resource_Map(res, subres, has_range ? &rng : NULL, &ptr);
    bs_vkd3d_rpc_handle_unref(res);
    if (SUCCEEDED(hr)) *host_ptr = (uint64_t)(uintptr_t)ptr;
    *out_ret = (int32_t)hr;
    return BS_FORGE_OK;
}

static int op_res_unmap(void *vctx, uint64_t res_h, uint32_t subres, uint32_t has_range,
                        uint64_t begin, uint64_t end, int32_t *out_ret) {
    ID3D12Resource *res = (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(
        (bs_vkd3d_rpc_t *)vctx, res_h, BS_VKD3D_OBJ_RESOURCE);
    if (!res) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    D3D12_RANGE rng = { (SIZE_T)begin, (SIZE_T)end };
    ID3D12Resource_Unmap(res, subres, has_range ? &rng : NULL);
    bs_vkd3d_rpc_handle_unref(res);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_create_desc_heap(void *vctx, uint64_t dev_h, uint32_t type, uint32_t num_descs,
                               uint32_t flags, uint32_t node_mask, uint64_t *heap_h,
                               uint64_t *cpu_start, uint64_t *gpu_start, uint32_t *inc_size,
                               int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    *heap_h = 0ull; *cpu_start = 0ull; *gpu_start = 0ull; *inc_size = 0u;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {
        (D3D12_DESCRIPTOR_HEAP_TYPE)type, num_descs, (D3D12_DESCRIPTOR_HEAP_FLAGS)flags, node_mask,
    };
    ID3D12DescriptorHeap *dh = NULL;
    HRESULT hr = ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&dh);
    if (SUCCEEDED(hr) && dh) {
        *heap_h = bs_vkd3d_rpc_handle_alloc(r, BS_VKD3D_OBJ_DESC_HEAP, dh);
        if (*heap_h == 0ull) {
            ID3D12DescriptorHeap_Release(dh);
            hr = E_OUTOFMEMORY;
        } else {
            *inc_size  = ID3D12Device_GetDescriptorHandleIncrementSize(dev, hd.Type);
            *cpu_start = (uint64_t)ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(dh).ptr;
            if ((flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0u) {
                *gpu_start = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(dh).ptr;
            }
        }
    }
    bs_vkd3d_rpc_handle_unref(dev);
    *out_ret = (int32_t)hr;
    return BS_FORGE_OK;
}

static void view_rtv(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)c; D3D12_RENDER_TARGET_VIEW_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateRenderTargetView(d, res, desc ? &vd : NULL, h);
}
static void view_dsv(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)c; D3D12_DEPTH_STENCIL_VIEW_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateDepthStencilView(d, res, desc ? &vd : NULL, h);
}
static void view_cbv(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)res; (void)c; D3D12_CONSTANT_BUFFER_VIEW_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateConstantBufferView(d, desc ? &vd : NULL, h);
}
static void view_srv(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)c; D3D12_SHADER_RESOURCE_VIEW_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateShaderResourceView(d, res, desc ? &vd : NULL, h);
}
static void view_uav(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    D3D12_UNORDERED_ACCESS_VIEW_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateUnorderedAccessView(d, res, c, desc ? &vd : NULL, h);
}
static void view_sampler(ID3D12Device *d, ID3D12Resource *res, ID3D12Resource *c, const void *desc, uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    (void)res; (void)c; D3D12_SAMPLER_DESC vd; memset(&vd, 0, sizeof(vd));
    if (desc && n) memcpy(&vd, desc, n < sizeof(vd) ? n : sizeof(vd));
    ID3D12Device_CreateSampler(d, &vd, h);
}

typedef void (*view_fn_t)(ID3D12Device *, ID3D12Resource *, ID3D12Resource *, const void *, uint32_t, D3D12_CPU_DESCRIPTOR_HANDLE);

static int op_create_view(void *vctx, uint64_t dev_h, uint64_t res_h, uint64_t ctr_h,
                          uint64_t cpu_h, uint32_t view_kind, const void *desc, uint32_t desc_bytes,
                          int32_t *out_ret) {
    static const view_fn_t kViews[6] = { view_rtv, view_dsv, view_cbv, view_srv, view_uav, view_sampler };
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (view_kind >= 6u) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    ID3D12Resource *res = res_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, res_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    ID3D12Resource *ctr = ctr_h ? (ID3D12Resource *)bs_vkd3d_rpc_handle_acquire(r, ctr_h, BS_VKD3D_OBJ_RESOURCE) : NULL;
    if (!dev || (res_h && !res) || (ctr_h && !ctr)) {
        bs_vkd3d_rpc_handle_unref(ctr); bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(dev);
        *out_ret = (int32_t)E_INVALIDARG;
        return BS_FORGE_OK;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE ch = { (SIZE_T)cpu_h };
    kViews[view_kind](dev, res, ctr, desc, desc_bytes, ch);
    bs_vkd3d_rpc_handle_unref(ctr); bs_vkd3d_rpc_handle_unref(res); bs_vkd3d_rpc_handle_unref(dev);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_copy_descriptors(void *vctx, uint64_t dev_h, uint32_t heap_type,
                               uint32_t num_dst, const void *dst_h, const void *dst_sz,
                               uint32_t num_src, const void *src_h, const void *src_sz,
                               int32_t *out_ret) {
    if (num_dst > RPC_MAX_COPY_RANGES || num_src > RPC_MAX_COPY_RANGES) {
        *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK;
    }
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    ID3D12Device_CopyDescriptors(dev, num_dst, (const D3D12_CPU_DESCRIPTOR_HANDLE *)dst_h, (const UINT *)dst_sz,
                                 num_src, (const D3D12_CPU_DESCRIPTOR_HANDLE *)src_h, (const UINT *)src_sz,
                                 (D3D12_DESCRIPTOR_HEAP_TYPE)heap_type);
    bs_vkd3d_rpc_handle_unref(dev);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_copy_descs_simple(void *vctx, uint64_t dev_h, uint32_t count,
                                uint64_t dst_h, uint64_t src_h, uint32_t heap_type) {
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return BS_FORGE_ERR_INVALID;
    D3D12_CPU_DESCRIPTOR_HANDLE dh = { (SIZE_T)dst_h };
    D3D12_CPU_DESCRIPTOR_HANDLE sh = { (SIZE_T)src_h };
    ID3D12Device_CopyDescriptorsSimple(dev, count, dh, sh, (D3D12_DESCRIPTOR_HEAP_TYPE)heap_type);
    bs_vkd3d_rpc_handle_unref(dev);
    return BS_FORGE_OK;
}

static int op_create_cbv(void *vctx, uint64_t dev_h, uint64_t cpu_h, uint32_t has_desc,
                         uint64_t buf_va, uint32_t size_bytes) {
    ID3D12Device *dev =
        (ID3D12Device *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return BS_FORGE_ERR_INVALID;
    D3D12_CPU_DESCRIPTOR_HANDLE ch = { (SIZE_T)cpu_h };
    D3D12_CONSTANT_BUFFER_VIEW_DESC d = { buf_va, size_bytes };
    ID3D12Device_CreateConstantBufferView(dev, has_desc ? &d : NULL, ch);
    bs_vkd3d_rpc_handle_unref(dev);
    return BS_FORGE_OK;
}

static int op_create_fence(void *vctx, uint64_t dev_h, uint64_t init_val, uint32_t flags,
                           uint64_t *fence_h, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12Device *dev = (ID3D12Device *)bs_vkd3d_rpc_handle_acquire(r, dev_h, BS_VKD3D_OBJ_DEVICE);
    if (!dev) return alloc_obj_hr(r, E_INVALIDARG, BS_VKD3D_OBJ_FENCE, NULL, fence_h, out_ret);
    ID3D12Fence *f = NULL;
    HRESULT hr = ID3D12Device_CreateFence(dev, init_val, (D3D12_FENCE_FLAGS)flags, &IID_ID3D12Fence, (void **)&f);
    bs_vkd3d_rpc_handle_unref(dev);
    return alloc_obj_hr(r, hr, BS_VKD3D_OBJ_FENCE, f, fence_h, out_ret);
}

static int op_fence_get_value(void *vctx, uint64_t fence_h, uint64_t *value, int32_t *out_ret) {
    *value = 0ull;
    ID3D12Fence *f = (ID3D12Fence *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, fence_h, BS_VKD3D_OBJ_FENCE);
    if (!f) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *value   = ID3D12Fence_GetCompletedValue(f);
    *out_ret = (int32_t)S_OK;
    bs_vkd3d_rpc_handle_unref(f);
    return BS_FORGE_OK;
}

static int op_fence_signal_cpu(void *vctx, uint64_t fence_h, uint64_t value, int32_t *out_ret) {
    ID3D12Fence *f = (ID3D12Fence *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, fence_h, BS_VKD3D_OBJ_FENCE);
    if (!f) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *out_ret = (int32_t)ID3D12Fence_Signal(f, value);
    bs_vkd3d_rpc_handle_unref(f);
    return BS_FORGE_OK;
}

static int op_fence_wait(void *vctx, uint64_t fence_h, uint64_t value, int32_t *out_ret) {
    ID3D12Fence *f = (ID3D12Fence *)bs_vkd3d_rpc_handle_acquire((bs_vkd3d_rpc_t *)vctx, fence_h, BS_VKD3D_OBJ_FENCE);
    if (!f) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *out_ret = (int32_t)ID3D12Fence_SetEventOnCompletion(f, value, NULL);
    bs_vkd3d_rpc_handle_unref(f);
    return BS_FORGE_OK;
}

/* ---- Group C: Queue Submission & SwapChain ---- */

static int op_queue_execute(void *vctx, uint64_t queue_h, const void *cl_handles,
                            uint32_t count, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    if (!cl_handles || count == 0u || count > RPC_MAX_EXEC_LISTS) {
        *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK;
    }
    ID3D12CommandQueue *q = (ID3D12CommandQueue *)bs_vkd3d_rpc_handle_acquire(r, queue_h, BS_VKD3D_OBJ_QUEUE);
    if (!q) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }

    ID3D12CommandList *lists[RPC_MAX_EXEC_LISTS];
    uint32_t acq = 0u;
    const uint64_t *hs = (const uint64_t *)cl_handles;
    for (uint32_t i = 0u; i < count; i++) {
        ID3D12GraphicsCommandList *cl =
            (ID3D12GraphicsCommandList *)bs_vkd3d_rpc_handle_acquire(r, hs[i], BS_VKD3D_OBJ_CMDLIST);
        if (!cl) {
            for (uint32_t j = 0u; j < acq; j++) bs_vkd3d_rpc_handle_unref(lists[j]);
            bs_vkd3d_rpc_handle_unref(q);
            *out_ret = (int32_t)E_INVALIDARG;
            return BS_FORGE_OK;
        }
        lists[acq++] = (ID3D12CommandList *)cl;
    }
    ID3D12CommandQueue_ExecuteCommandLists(q, acq, lists);
    for (uint32_t i = 0u; i < acq; i++) bs_vkd3d_rpc_handle_unref(lists[i]);
    bs_vkd3d_rpc_handle_unref(q);
    *out_ret = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_queue_signal(void *vctx, uint64_t queue_h, uint64_t fence_h, uint64_t value, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12CommandQueue *q = (ID3D12CommandQueue *)bs_vkd3d_rpc_handle_acquire(r, queue_h, BS_VKD3D_OBJ_QUEUE);
    ID3D12Fence *f = (ID3D12Fence *)bs_vkd3d_rpc_handle_acquire(r, fence_h, BS_VKD3D_OBJ_FENCE);
    if (!q || !f) { bs_vkd3d_rpc_handle_unref(f); bs_vkd3d_rpc_handle_unref(q); *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *out_ret = (int32_t)ID3D12CommandQueue_Signal(q, f, value);
    bs_vkd3d_rpc_handle_unref(f); bs_vkd3d_rpc_handle_unref(q);
    return BS_FORGE_OK;
}

static int op_queue_wait(void *vctx, uint64_t queue_h, uint64_t fence_h, uint64_t value, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    ID3D12CommandQueue *q = (ID3D12CommandQueue *)bs_vkd3d_rpc_handle_acquire(r, queue_h, BS_VKD3D_OBJ_QUEUE);
    ID3D12Fence *f = (ID3D12Fence *)bs_vkd3d_rpc_handle_acquire(r, fence_h, BS_VKD3D_OBJ_FENCE);
    if (!q || !f) { bs_vkd3d_rpc_handle_unref(f); bs_vkd3d_rpc_handle_unref(q); *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *out_ret = (int32_t)ID3D12CommandQueue_Wait(q, f, value);
    bs_vkd3d_rpc_handle_unref(f); bs_vkd3d_rpc_handle_unref(q);
    return BS_FORGE_OK;
}

static int op_sc_create(void *vctx, uint64_t queue_h, uint32_t width, uint32_t height,
                        uint32_t buf_count, uint32_t dxgi_fmt, uint32_t flags,
                        uint64_t *sc_h, uint32_t *actual_bufs, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    *sc_h = 0ull; *actual_bufs = 0u;
    ID3D12CommandQueue *q = (ID3D12CommandQueue *)bs_vkd3d_rpc_handle_acquire(r, queue_h, BS_VKD3D_OBJ_QUEUE);
    if (!q) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }

    uint32_t bufs = (buf_count == 0u) ? 3u : (buf_count < 2u ? 2u : (buf_count > 16u ? 16u : buf_count));
    p_vkd3d_swapchain_desc_t scd = { (uint32_t)sizeof(scd), width, height, bufs, dxgi_fmt, flags, q };
    p_vkd3d_swapchain_t *sc = NULL;
    int rc = bs_vkd3d_native_create_swapchain_raw(bs_vkd3d_rpc_native_ctx(r), &scd, &sc);
    bs_vkd3d_rpc_handle_unref(q);
    if (rc != P_VKD3D_OK || !sc) { *out_ret = (int32_t)E_FAIL; return BS_FORGE_OK; }

    bs_vkd3d_rpc_sc_box_t *box = (bs_vkd3d_rpc_sc_box_t *)calloc(1u, sizeof(*box));
    if (!box) {
        bs_vkd3d_native_destroy_swapchain_raw(bs_vkd3d_rpc_native_ctx(r), sc);
        *out_ret = (int32_t)E_OUTOFMEMORY;
        return BS_FORGE_OK;
    }
    box->sc = sc; box->refs = 1u;
    *sc_h = bs_vkd3d_rpc_handle_alloc(r, BS_VKD3D_OBJ_SWAPCHAIN, box);
    if (*sc_h == 0ull) { bs_vkd3d_rpc_sc_unref(r, box); *out_ret = (int32_t)E_OUTOFMEMORY; return BS_FORGE_OK; }
    *actual_bufs = bufs;
    *out_ret     = (int32_t)S_OK;
    return BS_FORGE_OK;
}

static int op_sc_get_buffer(void *vctx, uint64_t sc_h, uint32_t index,
                            uint64_t *res_h, uint64_t *gpu_va, void *res_desc, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    *res_h = 0ull; *gpu_va = 0ull;
    bs_vkd3d_rpc_sc_box_t *box = bs_vkd3d_rpc_sc_acquire(r, sc_h);
    if (!box) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    void *raw_res = NULL;
    int rc = bs_vkd3d_native_sc_get_backbuffer_raw(bs_vkd3d_rpc_native_ctx(r), box->sc, index, &raw_res);
    bs_vkd3d_rpc_sc_unref(r, box);
    if (rc != P_VKD3D_OK || !raw_res) { *out_ret = (int32_t)DXGI_ERROR_INVALID_CALL; return BS_FORGE_OK; }

    ID3D12Resource *res = (ID3D12Resource *)raw_res;
    if (res_desc) {
        D3D12_RESOURCE_DESC rd = ID3D12Resource_GetDesc(res);
        memcpy(res_desc, &rd, sizeof(rd));
    }
    return finish_res(r, S_OK, res, res_h, gpu_va, out_ret);
}

static int op_sc_get_index(void *vctx, uint64_t sc_h, uint32_t *index, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    *index = 0u;
    bs_vkd3d_rpc_sc_box_t *box = bs_vkd3d_rpc_sc_acquire(r, sc_h);
    if (!box) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    *index   = bs_vkd3d_native_sc_get_index_raw(bs_vkd3d_rpc_native_ctx(r), box->sc);
    *out_ret = (int32_t)S_OK;
    bs_vkd3d_rpc_sc_unref(r, box);
    return BS_FORGE_OK;
}

static int op_sc_present(void *vctx, uint64_t sc_h, uint32_t sync_interval, uint32_t flags, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    bs_vkd3d_rpc_sc_box_t *box = bs_vkd3d_rpc_sc_acquire(r, sc_h);
    if (!box) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    int rc = bs_vkd3d_native_sc_present_raw(bs_vkd3d_rpc_native_ctx(r), box->sc, sync_interval, flags);
    bs_vkd3d_rpc_sc_unref(r, box);
    *out_ret = (rc == P_VKD3D_OK) ? (int32_t)S_OK : (int32_t)E_FAIL;
    return BS_FORGE_OK;
}

static int op_sc_resize(void *vctx, uint64_t sc_h, uint32_t width, uint32_t height,
                        uint32_t buf_count, uint32_t dxgi_fmt, int32_t *out_ret) {
    bs_vkd3d_rpc_t *r = (bs_vkd3d_rpc_t *)vctx;
    bs_vkd3d_rpc_sc_box_t *box = bs_vkd3d_rpc_sc_acquire(r, sc_h);
    if (!box) { *out_ret = (int32_t)E_INVALIDARG; return BS_FORGE_OK; }
    int rc = bs_vkd3d_native_sc_resize_raw(bs_vkd3d_rpc_native_ctx(r), box->sc, width, height, buf_count, dxgi_fmt);
    bs_vkd3d_rpc_sc_unref(r, box);
    *out_ret = (rc == P_VKD3D_OK) ? (int32_t)S_OK
               : (rc == P_VKD3D_ERR_STATE ? (int32_t)DXGI_ERROR_INVALID_CALL : (int32_t)E_FAIL);
    return BS_FORGE_OK;
}

void bs_vkd3d_rpc_register_obj_ops(p_vkd3d_wine_ops_t *o) {
    o->Vkd3dRpcGetInfo               = op_get_info;
    o->Vkd3dRpcCreateDevice          = op_create_device;
    o->Vkd3dRpcReleaseObj            = op_release_obj;
    o->Vkd3dRpcCheckFeature          = op_check_feature;
    o->Vkd3dRpcSerializeRootSig      = op_serialize_root_sig;
    o->Vkd3dRpcGetCopyableFootprints = op_get_copyable_footprints;
    o->Vkd3dRpcGetResAllocInfo       = op_get_res_alloc_info;
    o->Vkd3dRpcCreateQueryHeap       = op_create_query_heap;
    o->Vkd3dRpcCreateQueue           = op_create_queue;
    o->Vkd3dRpcCreateAllocator       = op_create_allocator;
    o->Vkd3dRpcResetAllocator        = op_reset_allocator;
    o->Vkd3dRpcCreateCmdList         = op_create_cmdlist;
    o->Vkd3dRpcCreateRootSig         = op_create_root_sig;
    o->Vkd3dRpcCreateGfxPso          = op_create_gfx_pso;
    o->Vkd3dRpcCreateCompPso         = op_create_comp_pso;
    o->Vkd3dRpcCreateCmdSig          = op_create_cmd_sig;
    o->Vkd3dRpcCreateHeap            = op_create_heap;
    o->Vkd3dRpcCreateCommittedRes    = op_create_committed_res;
    o->Vkd3dRpcCreatePlacedRes       = op_create_placed_res;
    o->Vkd3dRpcResMap                = op_res_map;
    o->Vkd3dRpcResUnmap              = op_res_unmap;
    o->Vkd3dRpcCreateDescHeap        = op_create_desc_heap;
    o->Vkd3dRpcCreateView            = op_create_view;
    o->Vkd3dRpcCopyDescriptors       = op_copy_descriptors;
    o->Vkd3dRpcCopyDescsSimple       = op_copy_descs_simple;
    o->Vkd3dRpcCreateCbv             = op_create_cbv;
    o->Vkd3dRpcCreateFence           = op_create_fence;
    o->Vkd3dRpcFenceGetValue         = op_fence_get_value;
    o->Vkd3dRpcFenceSignalCpu        = op_fence_signal_cpu;
    o->Vkd3dRpcFenceWait             = op_fence_wait;
    o->Vkd3dRpcQueueExecute          = op_queue_execute;
    o->Vkd3dRpcQueueSignal           = op_queue_signal;
    o->Vkd3dRpcQueueWait             = op_queue_wait;
    o->Vkd3dRpcSwapChainCreate       = op_sc_create;
    o->Vkd3dRpcSwapChainGetBuffer    = op_sc_get_buffer;
    o->Vkd3dRpcSwapChainGetIndex     = op_sc_get_index;
    o->Vkd3dRpcSwapChainPresent      = op_sc_present;
    o->Vkd3dRpcSwapChainResize       = op_sc_resize;
}

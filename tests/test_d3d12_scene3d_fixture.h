/*
 * vkd3d.patron/tests/test_d3d12_scene3d_fixture.h
 * Reusable D3D12 SM 6.0 3D scene fixture (descriptor-table RootSignature,
 * opaque D32_FLOAT depth-tested PSO, alpha-blended PSO, CBV helper, and
 * 4x4 RGBA8 quadrant texture upload helper).
 */
#ifndef TEST_D3D12_SCENE3D_FIXTURE_H
#define TEST_D3D12_SCENE3D_FIXTURE_H

#include "bs_bellows_mem_ops.h"
#include "d3d12_scene3d_ps_dxil.h"
#include "d3d12_scene3d_vs_dxil.h"

#include <stdint.h>

typedef HRESULT (*d3d12_s3d_serialize_rs_fn_t)(const D3D12_ROOT_SIGNATURE_DESC *desc,
                                               D3D_ROOT_SIGNATURE_VERSION version,
                                               ID3DBlob **blob, ID3DBlob **error_blob);

typedef struct d3d12_s3d_vertex {
    float pos[3];
    float uv[2];
    float col[4];
} d3d12_s3d_vertex_t;

typedef struct d3d12_s3d_cb {
    float mvp[16];
    float tint[4];
    float use_tex;
    float pad[3];
    uint8_t align_pad[256u - 96u];
} d3d12_s3d_cb_t;

typedef struct d3d12_s3d_pipelines {
    ID3D12RootSignature *rs;
    ID3D12PipelineState *pso_depth;
    ID3D12PipelineState *pso_blend;
} d3d12_s3d_pipelines_t;

static inline void d3d12_s3d_mat4_identity(float m[16]) {
    (void)bs_mem_zero(NULL, m, 16u * sizeof(float));
    m[0] = 1.0f; m[5] = 1.0f; m[10] = 1.0f; m[15] = 1.0f;
}

static inline void d3d12_s3d_pipelines_destroy(d3d12_s3d_pipelines_t *p) {
    if (!p) return;
    if (p->pso_blend) { ID3D12PipelineState_Release(p->pso_blend); p->pso_blend = NULL; }
    if (p->pso_depth) { ID3D12PipelineState_Release(p->pso_depth); p->pso_depth = NULL; }
    if (p->rs)        { ID3D12RootSignature_Release(p->rs);        p->rs        = NULL; }
}

static inline HRESULT d3d12_s3d_pipelines_create(ID3D12Device *dev,
                                                 d3d12_s3d_serialize_rs_fn_t ser_rs,
                                                 DXGI_FORMAT rtv_format,
                                                 DXGI_FORMAT dsv_format,
                                                 d3d12_s3d_pipelines_t *out) {
    if (!dev || !ser_rs || !out) return E_INVALIDARG;
    (void)bs_mem_zero(NULL, out, sizeof(*out));

    D3D12_DESCRIPTOR_RANGE cbv_srv_ranges[2];
    (void)bs_mem_zero(NULL, cbv_srv_ranges, sizeof(cbv_srv_ranges));
    cbv_srv_ranges[0].RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    cbv_srv_ranges[0].NumDescriptors                    = 1u;
    cbv_srv_ranges[0].BaseShaderRegister                = 0u;
    cbv_srv_ranges[0].OffsetInDescriptorsFromTableStart = 0u;
    cbv_srv_ranges[1].RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    cbv_srv_ranges[1].NumDescriptors                    = 1u;
    cbv_srv_ranges[1].BaseShaderRegister                = 0u;
    cbv_srv_ranges[1].OffsetInDescriptorsFromTableStart = 1u;

    D3D12_DESCRIPTOR_RANGE smp_range;
    (void)bs_mem_zero(NULL, &smp_range, sizeof(smp_range));
    smp_range.RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    smp_range.NumDescriptors                    = 1u;
    smp_range.BaseShaderRegister                = 0u;
    smp_range.OffsetInDescriptorsFromTableStart = 0u;

    D3D12_ROOT_PARAMETER params[2];
    (void)bs_mem_zero(NULL, params, sizeof(params));
    params[0].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 2u;
    params[0].DescriptorTable.pDescriptorRanges   = cbv_srv_ranges;
    params[0].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1u;
    params[1].DescriptorTable.pDescriptorRanges   = &smp_range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsd;
    (void)bs_mem_zero(NULL, &rsd, sizeof(rsd));
    rsd.NumParameters = 2u;
    rsd.pParameters   = params;
    rsd.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ID3DBlob *blob = NULL, *err = NULL;
    HRESULT hr = ser_rs(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err);
    if (err) ID3D10Blob_Release(err);
    if (FAILED(hr) || !blob) return FAILED(hr) ? hr : E_FAIL;

    hr = ID3D12Device_CreateRootSignature(
        dev, 0u, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
        &IID_ID3D12RootSignature, (void **)&out->rs);
    ID3D10Blob_Release(blob);
    if (FAILED(hr) || !out->rs) goto fail;

    D3D12_INPUT_ELEMENT_DESC elems[3];
    (void)bs_mem_zero(NULL, elems, sizeof(elems));
    elems[0].SemanticName      = "POSITION";
    elems[0].Format            = DXGI_FORMAT_R32G32B32_FLOAT;
    elems[0].AlignedByteOffset = 0u;
    elems[0].InputSlotClass    = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
    elems[1].SemanticName      = "TEXCOORD";
    elems[1].Format            = DXGI_FORMAT_R32G32_FLOAT;
    elems[1].AlignedByteOffset = 12u;
    elems[1].InputSlotClass    = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
    elems[2].SemanticName      = "COLOR";
    elems[2].Format            = DXGI_FORMAT_R32G32B32A32_FLOAT;
    elems[2].AlignedByteOffset = 20u;
    elems[2].InputSlotClass    = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
    (void)bs_mem_zero(NULL, &pd, sizeof(pd));
    pd.pRootSignature                        = out->rs;
    pd.VS.pShaderBytecode                    = g_d3d12_scene3d_vs_dxil;
    pd.VS.BytecodeLength                     = sizeof(g_d3d12_scene3d_vs_dxil);
    pd.PS.pShaderBytecode                    = g_d3d12_scene3d_ps_dxil;
    pd.PS.BytecodeLength                     = sizeof(g_d3d12_scene3d_ps_dxil);
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask                            = 0xFFFFFFFFu;
    pd.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK;
    pd.RasterizerState.FrontCounterClockwise = FALSE;
    pd.RasterizerState.DepthClipEnable       = TRUE;
    pd.DepthStencilState.DepthEnable         = TRUE;
    pd.DepthStencilState.DepthWriteMask      = D3D12_DEPTH_WRITE_MASK_ALL;
    pd.DepthStencilState.DepthFunc           = D3D12_COMPARISON_FUNC_LESS;
    pd.InputLayout.pInputElementDescs        = elems;
    pd.InputLayout.NumElements               = 3u;
    pd.PrimitiveTopologyType                 = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets                      = 1u;
    pd.RTVFormats[0]                         = rtv_format;
    pd.DSVFormat                             = dsv_format;
    pd.SampleDesc.Count                      = 1u;

    hr = ID3D12Device_CreateGraphicsPipelineState(
        dev, &pd, &IID_ID3D12PipelineState, (void **)&out->pso_depth);
    if (FAILED(hr) || !out->pso_depth) goto fail;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pb = pd;
    pb.DepthStencilState.DepthEnable                 = FALSE;
    pb.DepthStencilState.DepthWriteMask              = D3D12_DEPTH_WRITE_MASK_ZERO;
    pb.BlendState.RenderTarget[0].BlendEnable        = TRUE;
    pb.BlendState.RenderTarget[0].SrcBlend           = D3D12_BLEND_SRC_ALPHA;
    pb.BlendState.RenderTarget[0].DestBlend          = D3D12_BLEND_INV_SRC_ALPHA;
    pb.BlendState.RenderTarget[0].BlendOp            = D3D12_BLEND_OP_ADD;
    pb.BlendState.RenderTarget[0].SrcBlendAlpha      = D3D12_BLEND_ONE;
    pb.BlendState.RenderTarget[0].DestBlendAlpha     = D3D12_BLEND_INV_SRC_ALPHA;
    pb.BlendState.RenderTarget[0].BlendOpAlpha       = D3D12_BLEND_OP_ADD;
    pb.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    hr = ID3D12Device_CreateGraphicsPipelineState(
        dev, &pb, &IID_ID3D12PipelineState, (void **)&out->pso_blend);
    if (FAILED(hr) || !out->pso_blend) goto fail;
    return S_OK;

fail:
    d3d12_s3d_pipelines_destroy(out);
    return FAILED(hr) ? hr : E_FAIL;
}

static inline HRESULT d3d12_s3d_create_upload_buf(ID3D12Device *dev, const void *data,
                                                  UINT64 bytes, ID3D12Resource **out_res) {
    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC rd;
    (void)bs_mem_zero(NULL, &rd, sizeof(rd));
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width            = bytes;
    rd.Height           = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels        = 1u;
    rd.SampleDesc.Count = 1u;
    rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
        &IID_ID3D12Resource, (void **)out_res);
    if (FAILED(hr) || !*out_res) return FAILED(hr) ? hr : E_FAIL;
    if (data && bytes > 0ull) {
        D3D12_RANGE empty = { 0u, 0u };
        void *p = NULL;
        hr = ID3D12Resource_Map(*out_res, 0u, &empty, &p);
        if (FAILED(hr) || !p) {
            ID3D12Resource_Release(*out_res);
            *out_res = NULL;
            return FAILED(hr) ? hr : E_FAIL;
        }
        (void)bs_mem_copy(NULL, p, (size_t)bytes, data, (size_t)bytes);
        ID3D12Resource_Unmap(*out_res, 0u, NULL);
    }
    return S_OK;
}

static inline HRESULT d3d12_s3d_create_depth_tex(ID3D12Device *dev, uint32_t w, uint32_t h,
                                                 ID3D12Resource **out_dsv) {
    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td;
    (void)bs_mem_zero(NULL, &td, sizeof(td));
    td.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width            = w;
    td.Height           = h;
    td.DepthOrArraySize = 1u;
    td.MipLevels        = 1u;
    td.Format           = DXGI_FORMAT_D32_FLOAT;
    td.SampleDesc.Count = 1u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    td.Flags            = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE cv;
    (void)bs_mem_zero(NULL, &cv, sizeof(cv));
    cv.Format               = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth   = 1.0f;
    cv.DepthStencil.Stencil = 0u;

    return ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
        &IID_ID3D12Resource, (void **)out_dsv);
}

/* Uploads a 4x4 RGBA8 2x2-quadrant texture (TL=Yellow, TR=Cyan, BL=Magenta, BR=White). */
static inline HRESULT d3d12_s3d_create_quadrant_tex(ID3D12Device *dev,
                                                    ID3D12GraphicsCommandList *cl,
                                                    ID3D12Resource **out_tex,
                                                    ID3D12Resource **out_upload) {
    const uint32_t kTexW = 4u, kTexH = 4u, kRowPitch = 256u;
    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td;
    (void)bs_mem_zero(NULL, &td, sizeof(td));
    td.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width            = kTexW;
    td.Height           = kTexH;
    td.DepthOrArraySize = 1u;
    td.MipLevels        = 1u;
    td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
        &IID_ID3D12Resource, (void **)out_tex);
    if (FAILED(hr) || !*out_tex) return FAILED(hr) ? hr : E_FAIL;

    uint8_t staging[256u * 4u];
    (void)bs_mem_zero(NULL, staging, sizeof(staging));
    for (uint32_t y = 0u; y < kTexH; y++) {
        for (uint32_t x = 0u; x < kTexW; x++) {
            uint8_t *px = staging + y * kRowPitch + x * 4u;
            if (y < 2u && x < 2u)      { px[0] = 255u; px[1] = 240u; px[2] =   0u; px[3] = 255u; }
            else if (y < 2u && x >= 2u){ px[0] =   0u; px[1] = 240u; px[2] = 255u; px[3] = 255u; }
            else if (y >= 2u && x < 2u){ px[0] = 255u; px[1] =   0u; px[2] = 240u; px[3] = 255u; }
            else                       { px[0] = 245u; px[1] = 245u; px[2] = 245u; px[3] = 255u; }
        }
    }
    hr = d3d12_s3d_create_upload_buf(dev, staging, sizeof(staging), out_upload);
    if (FAILED(hr) || !*out_upload) {
        ID3D12Resource_Release(*out_tex);
        *out_tex = NULL;
        return FAILED(hr) ? hr : E_FAIL;
    }

    D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
    (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
    (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
    dst_loc.pResource                          = *out_tex;
    dst_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst_loc.SubresourceIndex                   = 0u;
    src_loc.pResource                          = *out_upload;
    src_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src_loc.PlacedFootprint.Offset             = 0ull;
    src_loc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R8G8B8A8_UNORM;
    src_loc.PlacedFootprint.Footprint.Width    = kTexW;
    src_loc.PlacedFootprint.Footprint.Height   = kTexH;
    src_loc.PlacedFootprint.Footprint.Depth    = 1u;
    src_loc.PlacedFootprint.Footprint.RowPitch = kRowPitch;
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);

    D3D12_RESOURCE_BARRIER bar;
    (void)bs_mem_zero(NULL, &bar, sizeof(bar));
    bar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bar.Transition.pResource   = *out_tex;
    bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);
    return S_OK;
}

#endif /* TEST_D3D12_SCENE3D_FIXTURE_H */

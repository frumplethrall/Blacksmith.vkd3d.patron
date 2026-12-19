/*
 * vkd3d.patron/tests/test_d3d12_tri_fixture.h
 * Shared D3D12 SM 6.0 DXIL triangle setup (RootSignature, Graphics PSO, VertexBuffer)
 * reused by both headless pixel-readback (test_p_vkd3d_d3d12_gpu) and the live
 * macOS Blacksmith window test (test_p_vkd3d_window).
 */
#ifndef TEST_D3D12_TRI_FIXTURE_H
#define TEST_D3D12_TRI_FIXTURE_H

#include "bs_bellows_mem_ops.h"
#include "d3d12_tri_ps_dxil.h"
#include "d3d12_tri_vs_dxil.h"

#include <stdint.h>

typedef HRESULT (*d3d12_tri_serialize_rs_fn_t)(const D3D12_ROOT_SIGNATURE_DESC *desc,
                                               D3D_ROOT_SIGNATURE_VERSION version,
                                               ID3DBlob **blob, ID3DBlob **error_blob);

typedef struct d3d12_tri_vertex {
    float pos[2];
    float col[4];
} d3d12_tri_vertex_t;

typedef struct d3d12_tri_pipeline {
    ID3D12RootSignature     *rs;
    ID3D12PipelineState     *pso;
    ID3D12Resource          *vb;
    D3D12_VERTEX_BUFFER_VIEW vbv;
} d3d12_tri_pipeline_t;

static inline void d3d12_tri_pipeline_destroy(d3d12_tri_pipeline_t *p) {
    if (!p) return;
    if (p->vb)  { ID3D12Resource_Release(p->vb); p->vb = NULL; }
    if (p->pso) { ID3D12PipelineState_Release(p->pso); p->pso = NULL; }
    if (p->rs)  { ID3D12RootSignature_Release(p->rs); p->rs = NULL; }
}

static inline HRESULT d3d12_tri_pipeline_create(ID3D12Device *dev,
                                                d3d12_tri_serialize_rs_fn_t ser_rs,
                                                DXGI_FORMAT rtv_format,
                                                d3d12_tri_pipeline_t *out) {
    if (!dev || !ser_rs || !out) return E_INVALIDARG;
    (void)bs_mem_zero(NULL, out, sizeof(*out));

    D3D12_ROOT_PARAMETER rp;
    (void)bs_mem_zero(NULL, &rp, sizeof(rp));
    rp.ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rp.Constants.ShaderRegister = 0u;
    rp.Constants.RegisterSpace  = 0u;
    rp.Constants.Num32BitValues = 2u;
    rp.ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;

    D3D12_ROOT_SIGNATURE_DESC rsd;
    (void)bs_mem_zero(NULL, &rsd, sizeof(rsd));
    rsd.NumParameters = 1u;
    rsd.pParameters   = &rp;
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

    D3D12_INPUT_ELEMENT_DESC elems[2];
    (void)bs_mem_zero(NULL, elems, sizeof(elems));
    elems[0].SemanticName         = "POSITION";
    elems[0].SemanticIndex        = 0u;
    elems[0].Format               = DXGI_FORMAT_R32G32_FLOAT;
    elems[0].InputSlot            = 0u;
    elems[0].AlignedByteOffset    = 0u;
    elems[0].InputSlotClass       = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
    elems[1].SemanticName         = "COLOR";
    elems[1].SemanticIndex        = 0u;
    elems[1].Format               = DXGI_FORMAT_R32G32B32A32_FLOAT;
    elems[1].InputSlot            = 0u;
    elems[1].AlignedByteOffset    = 8u;
    elems[1].InputSlotClass       = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso_desc;
    (void)bs_mem_zero(NULL, &pso_desc, sizeof(pso_desc));
    pso_desc.pRootSignature                        = out->rs;
    pso_desc.VS.pShaderBytecode                    = g_d3d12_tri_vs_dxil;
    pso_desc.VS.BytecodeLength                     = sizeof(g_d3d12_tri_vs_dxil);
    pso_desc.PS.pShaderBytecode                    = g_d3d12_tri_ps_dxil;
    pso_desc.PS.BytecodeLength                     = sizeof(g_d3d12_tri_ps_dxil);
    pso_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso_desc.SampleMask                            = 0xFFFFFFFFu;
    pso_desc.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    pso_desc.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK;
    pso_desc.RasterizerState.FrontCounterClockwise = FALSE;
    pso_desc.RasterizerState.DepthClipEnable       = TRUE;
    pso_desc.InputLayout.pInputElementDescs        = elems;
    pso_desc.InputLayout.NumElements               = 2u;
    pso_desc.PrimitiveTopologyType                 = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso_desc.NumRenderTargets                      = 1u;
    pso_desc.RTVFormats[0]                         = rtv_format;
    pso_desc.SampleDesc.Count                      = 1u;

    hr = ID3D12Device_CreateGraphicsPipelineState(
        dev, &pso_desc, &IID_ID3D12PipelineState, (void **)&out->pso);
    if (FAILED(hr) || !out->pso) goto fail;

    static const d3d12_tri_vertex_t kVerts[3] = {
        { {  0.00f,  0.65f }, { 1.00f, 0.15f, 0.15f, 1.00f } }, /* top: red */
        { {  0.65f, -0.55f }, { 0.15f, 1.00f, 0.25f, 1.00f } }, /* bottom-right: green */
        { { -0.65f, -0.55f }, { 0.20f, 0.45f, 1.00f, 1.00f } }, /* bottom-left: blue */
    };

    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC rd;
    (void)bs_mem_zero(NULL, &rd, sizeof(rd));
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width            = (UINT64)sizeof(kVerts);
    rd.Height           = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels        = 1u;
    rd.Format           = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
        &IID_ID3D12Resource, (void **)&out->vb);
    if (FAILED(hr) || !out->vb) goto fail;

    D3D12_RANGE empty = { 0u, 0u };
    void *mapped = NULL;
    hr = ID3D12Resource_Map(out->vb, 0u, &empty, &mapped);
    if (FAILED(hr) || !mapped) goto fail;
    (void)bs_mem_copy(NULL, mapped, sizeof(kVerts), kVerts, sizeof(kVerts));
    ID3D12Resource_Unmap(out->vb, 0u, NULL);

    out->vbv.BufferLocation = ID3D12Resource_GetGPUVirtualAddress(out->vb);
    out->vbv.StrideInBytes  = (UINT)sizeof(d3d12_tri_vertex_t);
    out->vbv.SizeInBytes    = (UINT)sizeof(kVerts);
    return S_OK;

fail:
    d3d12_tri_pipeline_destroy(out);
    return FAILED(hr) ? hr : E_FAIL;
}

static inline void d3d12_tri_record_draw(ID3D12GraphicsCommandList *cl,
                                         const d3d12_tri_pipeline_t *tri,
                                         D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                         uint32_t width, uint32_t height,
                                         const float clear_rgba[4],
                                         float angle_rad, float aspect) {
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f };
    D3D12_RECT sc = { 0, 0, (LONG)width, (LONG)height };
    float consts[2] = { angle_rad, aspect };

    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtv, FALSE, NULL);
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, clear_rgba, 0u, NULL);
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, tri->rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, tri->pso);
    ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(cl, 0u, 2u, consts, 0u);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &tri->vbv);
    ID3D12GraphicsCommandList_DrawInstanced(cl, 3u, 1u, 0u, 0u);
}

#endif /* TEST_D3D12_TRI_FIXTURE_H */

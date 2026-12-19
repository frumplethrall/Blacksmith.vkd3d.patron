/*
 * vkd3d.patron/tests/test_d3d12_compute_indirect.h
 * Headless D3D12 GPU tests D14 (SM 6.0 Compute Shader + root SRV/UAV + UAV barrier)
 * and D15 (ID3D12CommandSignature + ExecuteIndirect + 4x MSAA ResolveSubresource).
 */
#ifndef TEST_D3D12_COMPUTE_INDIRECT_H
#define TEST_D3D12_COMPUTE_INDIRECT_H

#include "d3d12_compute_cs_dxil.h"
#include "test_d3d12_scene3d_fixture.h"
#include "test_d3d12_tri_fixture.h"

#include <stdint.h>

static void run_d3d12_compute_test(bs_core_t *core, ID3D12Device *dev, pfn_serialize_rs_t ser_rs,
                                   ID3D12CommandQueue *queue, ID3D12CommandAllocator *alloc,
                                   ID3D12GraphicsCommandList *cl, ID3D12Fence *fence,
                                   uint64_t *fence_val) {
    const uint32_t kElems = 256u;
    const UINT64 kBytes   = (UINT64)kElems * sizeof(uint32_t);
    const uint32_t kScale = 7u, kBias = 0x1000u;

    ID3D12RootSignature *cs_rs  = NULL;
    ID3D12PipelineState *cs_pso = NULL;
    ID3D12Resource *in_buf = NULL, *out_buf = NULL, *rb_buf = NULL;

    D3D12_ROOT_PARAMETER params[3];
    (void)bs_mem_zero(NULL, params, sizeof(params));
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0u;
    params[0].Constants.Num32BitValues = 2u;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[1].Descriptor.ShaderRegister = 0u;
    params[1].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;
    params[2].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[2].Descriptor.ShaderRegister = 0u;
    params[2].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsd;
    (void)bs_mem_zero(NULL, &rsd, sizeof(rsd));
    rsd.NumParameters = 3u;
    rsd.pParameters   = params;

    ID3DBlob *blob = NULL, *err = NULL;
    HRESULT hr = ser_rs(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err);
    if (err) ID3D10Blob_Release(err);
    if (SUCCEEDED(hr) && blob) {
        hr = ID3D12Device_CreateRootSignature(
            dev, 0u, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
            &IID_ID3D12RootSignature, (void **)&cs_rs);
        ID3D10Blob_Release(blob);
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC cpd;
    (void)bs_mem_zero(NULL, &cpd, sizeof(cpd));
    cpd.pRootSignature    = cs_rs;
    cpd.CS.pShaderBytecode = g_d3d12_compute_cs_dxil;
    cpd.CS.BytecodeLength  = sizeof(g_d3d12_compute_cs_dxil);
    if (cs_rs) {
        hr = ID3D12Device_CreateComputePipelineState(
            dev, &cpd, &IID_ID3D12PipelineState, (void **)&cs_pso);
    }
    CHECK(SUCCEEDED(hr) && cs_rs && cs_pso,
          "D14a CreateComputePipelineState (SM 6.0 cs_6_0 + root SRV/UAV) hr=0x%x", (unsigned)hr);
    if (!cs_pso) goto cleanup;

    uint32_t init_data[256];
    for (uint32_t i = 0u; i < kElems; i++) init_data[i] = i + 1u;
    HRESULT h_in = d3d12_s3d_create_upload_buf(dev, init_data, kBytes, &in_buf);

    D3D12_HEAP_PROPERTIES hp_def;
    (void)bs_mem_zero(NULL, &hp_def, sizeof(hp_def));
    hp_def.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC bd;
    (void)bs_mem_zero(NULL, &bd, sizeof(bd));
    bd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width            = kBytes;
    bd.Height           = 1u;
    bd.DepthOrArraySize = 1u;
    bd.MipLevels        = 1u;
    bd.SampleDesc.Count = 1u;
    bd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    bd.Flags            = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    HRESULT h_out = ID3D12Device_CreateCommittedResource(
        dev, &hp_def, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, NULL,
        &IID_ID3D12Resource, (void **)&out_buf);
    HRESULT h_rb = create_buffer_res(dev, D3D12_HEAP_TYPE_READBACK, kBytes,
                                     D3D12_RESOURCE_STATE_COPY_DEST, &rb_buf);
    if (FAILED(h_in) || FAILED(h_out) || FAILED(h_rb) || !in_buf || !out_buf || !rb_buf) {
        CHECK(0, "D14b compute buffer creation failed (0x%x, 0x%x, 0x%x)",
              (unsigned)h_in, (unsigned)h_out, (unsigned)h_rb);
        goto cleanup;
    }

    (void)ID3D12CommandAllocator_Reset(alloc);
    (void)ID3D12GraphicsCommandList_Reset(cl, alloc, cs_pso);
    uint32_t consts[2] = { kScale, kBias };
    ID3D12GraphicsCommandList_SetComputeRootSignature(cl, cs_rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, cs_pso);
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, 0u, 2u, consts, 0u);
    ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(
        cl, 1u, ID3D12Resource_GetGPUVirtualAddress(in_buf));
    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(
        cl, 2u, ID3D12Resource_GetGPUVirtualAddress(out_buf));
    ID3D12GraphicsCommandList_Dispatch(cl, kElems / 64u, 1u, 1u);

    D3D12_RESOURCE_BARRIER bars[2];
    (void)bs_mem_zero(NULL, bars, sizeof(bars));
    bars[0].Type                   = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    bars[0].UAV.pResource          = out_buf;
    bars[1].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bars[1].Transition.pResource   = out_buf;
    bars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    bars[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 2u, bars);
    ID3D12GraphicsCommandList_CopyBufferRegion(cl, rb_buf, 0ull, out_buf, 0ull, kBytes);
    (void)ID3D12GraphicsCommandList_Close(cl);

    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
    (*fence_val)++;
    (void)ID3D12CommandQueue_Signal(queue, fence, *fence_val);
    (void)ID3D12Fence_SetEventOnCompletion(fence, *fence_val, NULL);

    D3D12_RANGE rr = { 0u, (SIZE_T)kBytes }, empty = { 0u, 0u };
    uint32_t *out_u32 = NULL, match = 0u;
    if (SUCCEEDED(ID3D12Resource_Map(rb_buf, 0u, &rr, (void **)&out_u32)) && out_u32) {
        for (uint32_t i = 0u; i < kElems; i++) {
            if (out_u32[i] == (i + 1u) * kScale + kBias) match++;
        }
        ID3D12Resource_Unmap(rb_buf, 0u, &empty);
    }

    bs_core_stats_t cs;
    (void)bs_mem_zero(NULL, &cs, sizeof(cs));
    uint64_t non_lag = 0ull, real_faults = 0ull;
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &cs);
        real_faults = core_faults_from_stats(&cs, &non_lag);
    }
    CHECK(match == kElems && real_faults == 0ull && non_lag == 0ull,
          "D14b Compute Dispatch(4,1,1) + UAV barrier readback exact (%u/%u elems, faults=%llu)",
          match, kElems, (unsigned long long)non_lag);

cleanup:
    if (rb_buf)  ID3D12Resource_Release(rb_buf);
    if (out_buf) ID3D12Resource_Release(out_buf);
    if (in_buf)  ID3D12Resource_Release(in_buf);
    if (cs_pso)  ID3D12PipelineState_Release(cs_pso);
    if (cs_rs)   ID3D12RootSignature_Release(cs_rs);
}

static void run_d3d12_indirect_msaa_test(bs_core_t *core, ID3D12Device *dev,
                                         pfn_serialize_rs_t ser_rs, ID3D12CommandQueue *queue,
                                         ID3D12CommandAllocator *alloc,
                                         ID3D12GraphicsCommandList *cl, ID3D12Fence *fence,
                                         uint64_t *fence_val) {
    const uint32_t kW = 128u, kH = 128u, kPitch = kW * 4u;

    D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS mq;
    (void)bs_mem_zero(NULL, &mq, sizeof(mq));
    mq.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;
    mq.SampleCount = 4u;
    HRESULT h_mq = ID3D12Device_CheckFeatureSupport(
        dev, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &mq, sizeof(mq));
    CHECK(SUCCEEDED(h_mq) && mq.NumQualityLevels >= 1u,
          "D15a CheckFeatureSupport(4x MSAA BGRA8) hr=0x%x levels=%u",
          (unsigned)h_mq, mq.NumQualityLevels);
    if (FAILED(h_mq) || mq.NumQualityLevels == 0u) return;

    d3d12_tri_pipeline_t tri;
    ID3D12PipelineState *pso_msaa   = NULL;
    ID3D12CommandSignature *cmd_sig = NULL;
    ID3D12Resource *msaa_rt = NULL, *resolve_rt = NULL, *rb = NULL, *ind_buf = NULL;
    ID3D12DescriptorHeap *rtv_heap = NULL;

    HRESULT hr = d3d12_tri_pipeline_create(dev, ser_rs, DXGI_FORMAT_B8G8R8A8_UNORM, &tri);
    if (FAILED(hr)) { CHECK(0, "D15b tri fixture failed"); return; }

    D3D12_INPUT_ELEMENT_DESC elems[2];
    (void)bs_mem_zero(NULL, elems, sizeof(elems));
    elems[0].SemanticName = "POSITION"; elems[0].Format = DXGI_FORMAT_R32G32_FLOAT;
    elems[0].AlignedByteOffset = 0u;    elems[0].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
    elems[1].SemanticName = "COLOR";    elems[1].Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    elems[1].AlignedByteOffset = 8u;    elems[1].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
    (void)bs_mem_zero(NULL, &pd, sizeof(pd));
    pd.pRootSignature                        = tri.rs;
    pd.VS.pShaderBytecode                    = g_d3d12_tri_vs_dxil;
    pd.VS.BytecodeLength                     = sizeof(g_d3d12_tri_vs_dxil);
    pd.PS.pShaderBytecode                    = g_d3d12_tri_ps_dxil;
    pd.PS.BytecodeLength                     = sizeof(g_d3d12_tri_ps_dxil);
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask                            = 0xFFFFFFFFu;
    pd.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK;
    pd.RasterizerState.FrontCounterClockwise = FALSE;
    pd.RasterizerState.DepthClipEnable       = TRUE;
    pd.InputLayout.pInputElementDescs        = elems;
    pd.InputLayout.NumElements               = 2u;
    pd.PrimitiveTopologyType                 = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets                      = 1u;
    pd.RTVFormats[0]                         = DXGI_FORMAT_B8G8R8A8_UNORM;
    pd.SampleDesc.Count                      = 4u;
    HRESULT h_pso = ID3D12Device_CreateGraphicsPipelineState(
        dev, &pd, &IID_ID3D12PipelineState, (void **)&pso_msaa);

    D3D12_INDIRECT_ARGUMENT_DESC arg;
    (void)bs_mem_zero(NULL, &arg, sizeof(arg));
    arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    D3D12_COMMAND_SIGNATURE_DESC csd;
    (void)bs_mem_zero(NULL, &csd, sizeof(csd));
    csd.ByteStride       = (UINT)sizeof(D3D12_DRAW_ARGUMENTS);
    csd.NumArgumentDescs = 1u;
    csd.pArgumentDescs   = &arg;
    HRESULT h_sig = ID3D12Device_CreateCommandSignature(
        dev, &csd, NULL, &IID_ID3D12CommandSignature, (void **)&cmd_sig);

    D3D12_DRAW_ARGUMENTS draw_args = { 3u, 1u, 0u, 0u };
    HRESULT h_ind = d3d12_s3d_create_upload_buf(dev, &draw_args, sizeof(draw_args), &ind_buf);

    D3D12_HEAP_PROPERTIES hp_def;
    (void)bs_mem_zero(NULL, &hp_def, sizeof(hp_def));
    hp_def.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td;
    (void)bs_mem_zero(NULL, &td, sizeof(td));
    td.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width            = kW;
    td.Height           = kH;
    td.DepthOrArraySize = 1u;
    td.MipLevels        = 1u;
    td.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 4u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    td.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    HRESULT h_ms = ID3D12Device_CreateCommittedResource(
        dev, &hp_def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_RENDER_TARGET, NULL,
        &IID_ID3D12Resource, (void **)&msaa_rt);

    td.SampleDesc.Count = 1u;
    td.Flags            = D3D12_RESOURCE_FLAG_NONE;
    HRESULT h_rs = ID3D12Device_CreateCommittedResource(
        dev, &hp_def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_RESOLVE_DEST, NULL,
        &IID_ID3D12Resource, (void **)&resolve_rt);
    HRESULT h_rb = create_buffer_res(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)kPitch * (UINT64)kH,
                                     D3D12_RESOURCE_STATE_COPY_DEST, &rb);

    D3D12_DESCRIPTOR_HEAP_DESC hd;
    (void)bs_mem_zero(NULL, &hd, sizeof(hd));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1u;
    HRESULT h_hp = ID3D12Device_CreateDescriptorHeap(
        dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);

    if (FAILED(h_pso) || FAILED(h_sig) || FAILED(h_ind) || FAILED(h_ms) ||
        FAILED(h_rs) || FAILED(h_rb) || FAILED(h_hp)) {
        CHECK(0, "D15b MSAA/ExecuteIndirect setup failed (0x%x, 0x%x, 0x%x, 0x%x, 0x%x)",
              (unsigned)h_pso, (unsigned)h_sig, (unsigned)h_ind, (unsigned)h_ms, (unsigned)h_rs);
        goto cleanup;
    }

    D3D12_RENDER_TARGET_VIEW_DESC rtvd;
    (void)bs_mem_zero(NULL, &rtvd, sizeof(rtvd));
    rtvd.Format        = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    ID3D12Device_CreateRenderTargetView(dev, msaa_rt, &rtvd, rtv);

    const float clear_rgba[4] = { 0.05f, 0.08f, 0.16f, 1.00f };
    const float consts[2]     = { 0.0f, 1.0f };
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, (float)kW, (float)kH, 0.0f, 1.0f };
    D3D12_RECT sc     = { 0, 0, (LONG)kW, (LONG)kH };

    (void)ID3D12CommandAllocator_Reset(alloc);
    (void)ID3D12GraphicsCommandList_Reset(cl, alloc, pso_msaa);
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtv, FALSE, NULL);
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, clear_rgba, 0u, NULL);
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, tri.rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, pso_msaa);
    ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(cl, 0u, 2u, consts, 0u);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &tri.vbv);
    ID3D12GraphicsCommandList_ExecuteIndirect(cl, cmd_sig, 1u, ind_buf, 0ull, NULL, 0ull);

    D3D12_RESOURCE_BARRIER b;
    (void)bs_mem_zero(NULL, &b, sizeof(b));
    b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource   = msaa_rt;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);

    ID3D12GraphicsCommandList_ResolveSubresource(
        cl, resolve_rt, 0u, msaa_rt, 0u, DXGI_FORMAT_B8G8R8A8_UNORM);

    b.Transition.pResource   = resolve_rt;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RESOLVE_DEST;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);

    D3D12_TEXTURE_COPY_LOCATION src_loc, dst_loc;
    (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
    (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
    src_loc.pResource                          = resolve_rt;
    src_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst_loc.pResource                          = rb;
    dst_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst_loc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_B8G8R8A8_UNORM;
    dst_loc.PlacedFootprint.Footprint.Width    = kW;
    dst_loc.PlacedFootprint.Footprint.Height   = kH;
    dst_loc.PlacedFootprint.Footprint.Depth    = 1u;
    dst_loc.PlacedFootprint.Footprint.RowPitch = kPitch;
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
    (void)ID3D12GraphicsCommandList_Close(cl);

    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
    (*fence_val)++;
    (void)ID3D12CommandQueue_Signal(queue, fence, *fence_val);
    (void)ID3D12Fence_SetEventOnCompletion(fence, *fence_val, NULL);

    D3D12_RANGE rr = { 0u, (SIZE_T)(kPitch * kH) }, empty = { 0u, 0u };
    uint8_t *px = NULL;
    uint8_t bg[4] = {0}, ctr[4] = {0}, top[4] = {0};
    if (SUCCEEDED(ID3D12Resource_Map(rb, 0u, &rr, (void **)&px)) && px) {
        s3d_sample_bgra(px, kPitch,  2u,  2u, bg);
        s3d_sample_bgra(px, kPitch, 64u, 64u, ctr);
        s3d_sample_bgra(px, kPitch, 64u, 30u, top);
        ID3D12Resource_Unmap(rb, 0u, &empty);
    }

    bs_core_stats_t cs;
    (void)bs_mem_zero(NULL, &cs, sizeof(cs));
    uint64_t non_lag = 0ull, real_faults = 0ull;
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &cs);
        real_faults = core_faults_from_stats(&cs, &non_lag);
    }
    int ok =
        (bg[0]  <= 20u  && bg[1]  >= 14u && bg[1] <= 28u && bg[2] >= 34u && bg[2] <= 48u && bg[3] == 255u) &&
        (ctr[0] >= 115u && ctr[1] >= 95u && ctr[2] >= 85u && ctr[3] == 255u) &&
        (top[0] >= 195u && top[1] <= 100u && top[2] <= 100u && top[3] == 255u) &&
        real_faults == 0ull && non_lag == 0ull;
    CHECK(ok,
          "D15b ExecuteIndirect + 4x MSAA ResolveSubresource exact (bg=%u,%u,%u ctr=%u,%u,%u top=%u,%u,%u faults=%llu)",
          bg[0], bg[1], bg[2], ctr[0], ctr[1], ctr[2], top[0], top[1], top[2],
          (unsigned long long)non_lag);

cleanup:
    if (rtv_heap)   ID3D12DescriptorHeap_Release(rtv_heap);
    if (rb)         ID3D12Resource_Release(rb);
    if (resolve_rt) ID3D12Resource_Release(resolve_rt);
    if (msaa_rt)    ID3D12Resource_Release(msaa_rt);
    if (ind_buf)    ID3D12Resource_Release(ind_buf);
    if (cmd_sig)    ID3D12CommandSignature_Release(cmd_sig);
    if (pso_msaa)   ID3D12PipelineState_Release(pso_msaa);
    d3d12_tri_pipeline_destroy(&tri);
}

#endif /* TEST_D3D12_COMPUTE_INDIRECT_H */

/*
 * vkd3d.patron/tests/test_p_vkd3d_d3d12_gpu.c
 * Real-boundary headless D3D12 GPU test for vkd3d.patron + libvkd3d_native.dylib
 * running over vk.patron's borrowed Khronos Vulkan 1.4 bridge on Blacksmith Metal 4.
 *
 * Exercises real upstream vkd3d-proton 3.2.0 COM interfaces:
 *   ID3D12Device -> ID3D12CommandQueue -> ID3D12CommandAllocator ->
 *   ID3D12GraphicsCommandList -> ID3D12Resource (UPLOAD -> DEFAULT -> READBACK) ->
 *   ID3D12Fence (Signal + SetEventOnCompletion) -> ID3D12RootSignature.
 */
#define INITGUID
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#include "vkd3d_windows.h"
#include "vkd3d_d3d12.h"

#include "bs_bellows_mem_ops.h"
#include "bs_core.h"
#include "bs_shopkeep_host.h"
#include "p_vkd3d_contract.h"
#include "test_d3d12_scene3d_fixture.h"
#include "test_d3d12_tri_fixture.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_fails = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            printf("[PASS] ");                                                 \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        } else {                                                               \
            fprintf(stderr, "[FAIL] ");                                        \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            g_fails++;                                                         \
        }                                                                      \
    } while (0)

typedef HRESULT (*pfn_serialize_rs_t)(const D3D12_ROOT_SIGNATURE_DESC *desc,
                                      D3D_ROOT_SIGNATURE_VERSION version,
                                      ID3DBlob **blob, ID3DBlob **error_blob);

static HRESULT create_buffer_res(ID3D12Device *dev, D3D12_HEAP_TYPE heap_type,
                                 UINT64 byte_size, D3D12_RESOURCE_STATES init_state,
                                 ID3D12Resource **out_res) {
    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = heap_type;

    D3D12_RESOURCE_DESC rd;
    (void)bs_mem_zero(NULL, &rd, sizeof(rd));
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Alignment        = 0u;
    rd.Width            = byte_size;
    rd.Height           = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels        = 1u;
    rd.Format           = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags            = D3D12_RESOURCE_FLAG_NONE;

    return ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, init_state, NULL,
        &IID_ID3D12Resource, (void **)out_res);
}

static uint64_t core_faults_from_stats(const bs_core_stats_t *s, uint64_t *out_non_lag) {
    const uint64_t real_faults =
        s->contract_stale_res + s->contract_oob_bind + s->contract_argbuf_bad +
        s->contract_drops + s->contract_manifest_mismatch +
        s->contract_unbound_slots + s->contract_leaks;
    const uint64_t non_lag =
        (s->contract_violations >= s->contract_station_lag)
            ? (s->contract_violations - s->contract_station_lag)
            : s->contract_violations;
    if (out_non_lag) *out_non_lag = non_lag;
    return real_faults;
}

static int acquire_rtvs(p_vkd3d_service_v1_t *vkd3d, p_vkd3d_swapchain_t *sc,
                        ID3D12Device *dev, ID3D12DescriptorHeap *rtv_heap,
                        uint32_t count, ID3D12Resource **out_bbs,
                        D3D12_CPU_DESCRIPTOR_HANDLE *out_rtvs) {
    UINT inc = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE base =
        ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    for (uint32_t i = 0u; i < count; i++) {
        out_bbs[i] = NULL;
        int rc = vkd3d->swapchain_get_backbuffer(
            vkd3d->ctx, sc, i, &IID_ID3D12Resource, (void **)&out_bbs[i]);
        if (rc != P_VKD3D_OK || !out_bbs[i]) return -1;
        out_rtvs[i].ptr = base.ptr + (SIZE_T)i * (SIZE_T)inc;
        ID3D12Device_CreateRenderTargetView(dev, out_bbs[i], NULL, out_rtvs[i]);
    }
    return 0;
}

static int clear_and_present_frame(p_vkd3d_service_v1_t *vkd3d, p_vkd3d_swapchain_t *sc,
                                   ID3D12CommandQueue *queue, ID3D12CommandAllocator *alloc,
                                   ID3D12GraphicsCommandList *cl, ID3D12Fence *fence,
                                   uint64_t *fence_val, ID3D12Resource *bb,
                                   D3D12_CPU_DESCRIPTOR_HANDLE rtv, const float rgba[4]) {
    if (FAILED(ID3D12CommandAllocator_Reset(alloc))) return -1;
    if (FAILED(ID3D12GraphicsCommandList_Reset(cl, alloc, NULL))) return -1;

    D3D12_RESOURCE_BARRIER b;
    (void)bs_mem_zero(NULL, &b, sizeof(b));
    b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource   = bb;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);

    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, rgba, 0u, NULL);

    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);
    if (FAILED(ID3D12GraphicsCommandList_Close(cl))) return -1;

    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
    if (vkd3d->swapchain_present(vkd3d->ctx, sc, 1u, 0u) != P_VKD3D_OK) return -1;

    (*fence_val)++;
    if (FAILED(ID3D12CommandQueue_Signal(queue, fence, *fence_val))) return -1;
    if (FAILED(ID3D12Fence_SetEventOnCompletion(fence, *fence_val, NULL))) return -1;
    return 0;
}

static void run_d3d12_swapchain_test(p_vkd3d_service_v1_t *vkd3d, bs_core_t *core,
                                     ID3D12Device *dev, ID3D12CommandQueue *queue,
                                     ID3D12CommandAllocator *alloc, ID3D12GraphicsCommandList *cl,
                                     ID3D12Fence *fence, uint64_t *fence_val) {
    const uint32_t kBufs = 3u;
    p_vkd3d_swapchain_desc_t scd;
    (void)bs_mem_zero(NULL, &scd, sizeof(scd));
    scd.size          = (uint32_t)sizeof(scd);
    scd.width         = 128u;
    scd.height        = 128u;
    scd.buffer_count  = kBufs;
    scd.dxgi_format   = (uint32_t)DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.command_queue = queue;

    p_vkd3d_swapchain_t *sc = NULL;
    int scrc = vkd3d->create_swapchain(vkd3d->ctx, &scd, &sc);

    D3D12_DESCRIPTOR_HEAP_DESC hd;
    (void)bs_mem_zero(NULL, &hd, sizeof(hd));
    hd.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = kBufs;
    ID3D12DescriptorHeap *rtv_heap = NULL;
    HRESULT hhr = ID3D12Device_CreateDescriptorHeap(
        dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);

    ID3D12Resource *bbs[3] = { NULL, NULL, NULL };
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[3];
    (void)bs_mem_zero(NULL, rtvs, sizeof(rtvs));
    int acq_ok = (scrc == P_VKD3D_OK && sc && SUCCEEDED(hhr) && rtv_heap)
                     ? acquire_rtvs(vkd3d, sc, dev, rtv_heap, kBufs, bbs, rtvs)
                     : -1;
    CHECK(scrc == P_VKD3D_OK && sc != NULL && SUCCEEDED(hhr) && acq_ok == 0,
          "D8 create_swapchain(128x128, 3 bufs) + RTV heap + GetBackBuffer ok (rc=%d)", scrc);
    if (acq_ok != 0) {
        for (uint32_t i = 0u; i < kBufs; i++) if (bbs[i]) ID3D12Resource_Release(bbs[i]);
        if (rtv_heap) ID3D12DescriptorHeap_Release(rtv_heap);
        if (sc) vkd3d->destroy_swapchain(vkd3d->ctx, sc);
        return;
    }

    bs_core_stats_t cs0, cs1;
    (void)bs_mem_zero(NULL, &cs0, sizeof(cs0));
    (void)bs_mem_zero(NULL, &cs1, sizeof(cs1));
    if (core) bs_core_get_stats(core, &cs0);

    int pres_ok = 1;
    uint32_t seen_idx[3] = { 99u, 99u, 99u };
    for (uint32_t f = 0u; f < kBufs; f++) {
        uint32_t idx = vkd3d->swapchain_get_current_index(vkd3d->ctx, sc);
        seen_idx[f] = idx;
        const float rgba[4] = { 0.1f * (float)(f + 1u), 0.3f, 0.6f, 1.0f };
        if (idx >= kBufs ||
            clear_and_present_frame(vkd3d, sc, queue, alloc, cl, fence, fence_val,
                                    bbs[idx], rtvs[idx], rgba) != 0) {
            pres_ok = 0;
            break;
        }
    }
    uint32_t wrapped = vkd3d->swapchain_get_current_index(vkd3d->ctx, sc);
    uint64_t non_lag = 0ull, real_faults = 0ull;
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &cs1);
        real_faults = core_faults_from_stats(&cs1, &non_lag);
    }
    CHECK(pres_ok && seen_idx[0] == 0u && seen_idx[1] == 1u && seen_idx[2] == 2u &&
          wrapped == 0u && cs1.frames_committed > cs0.frames_committed &&
          real_faults == 0ull && non_lag == 0ull,
          "D9 D3D12 swapchain clear + Present x3 ok (idx=%u,%u,%u->%u commits %llu->%llu faults=%llu)",
          seen_idx[0], seen_idx[1], seen_idx[2], wrapped,
          (unsigned long long)cs0.frames_committed, (unsigned long long)cs1.frames_committed,
          (unsigned long long)non_lag);

    for (uint32_t i = 0u; i < kBufs; i++) {
        ID3D12Resource_Release(bbs[i]);
        bbs[i] = NULL;
    }

    int rrc = vkd3d->swapchain_resize(vkd3d->ctx, sc, 256u, 192u, 0u, 0u);
    int acq2 = (rrc == P_VKD3D_OK) ? acquire_rtvs(vkd3d, sc, dev, rtv_heap, kBufs, bbs, rtvs) : -1;
    D3D12_RESOURCE_DESC rdesc;
    (void)bs_mem_zero(NULL, &rdesc, sizeof(rdesc));
    if (acq2 == 0 && bbs[0]) rdesc = ID3D12Resource_GetDesc(bbs[0]);

    int pres2_ok = (rrc == P_VKD3D_OK && acq2 == 0);
    for (uint32_t f = 0u; pres2_ok && f < 2u; f++) {
        uint32_t idx = vkd3d->swapchain_get_current_index(vkd3d->ctx, sc);
        const float rgba[4] = { 0.2f, 0.5f, 0.25f * (float)(f + 1u), 1.0f };
        if (idx >= kBufs ||
            clear_and_present_frame(vkd3d, sc, queue, alloc, cl, fence, fence_val,
                                    bbs[idx], rtvs[idx], rgba) != 0) {
            pres2_ok = 0;
        }
    }
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &cs1);
        real_faults = core_faults_from_stats(&cs1, &non_lag);
    }
    CHECK(pres2_ok && rdesc.Width == 256ull && rdesc.Height == 192u &&
          real_faults == 0ull && non_lag == 0ull,
          "D10 D3D12 swapchain_resize(256x192) + Present x2 ok (rc=%d desc=%llux%u faults=%llu)",
          rrc, (unsigned long long)rdesc.Width, rdesc.Height, (unsigned long long)non_lag);

    for (uint32_t i = 0u; i < kBufs; i++) if (bbs[i]) ID3D12Resource_Release(bbs[i]);
    ID3D12DescriptorHeap_Release(rtv_heap);
    vkd3d->destroy_swapchain(vkd3d->ctx, sc);
}

static void run_d3d12_dxil_triangle_readback(bs_core_t *core, ID3D12Device *dev,
                                             pfn_serialize_rs_t ser_rs,
                                             ID3D12CommandQueue *queue,
                                             ID3D12CommandAllocator *alloc,
                                             ID3D12GraphicsCommandList *cl,
                                             ID3D12Fence *fence, uint64_t *fence_val) {
    const uint32_t kW = 128u, kH = 128u, kPitch = kW * 4u;
    d3d12_tri_pipeline_t tri;
    HRESULT hr = d3d12_tri_pipeline_create(dev, ser_rs, DXGI_FORMAT_B8G8R8A8_UNORM, &tri);
    CHECK(SUCCEEDED(hr) && tri.pso != NULL,
          "D11a CreateGraphicsPipelineState (SM 6.0 DXIL vs_6_0 + ps_6_0) hr=0x%x", (unsigned)hr);
    if (FAILED(hr)) return;

    D3D12_HEAP_PROPERTIES hp;
    (void)bs_mem_zero(NULL, &hp, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td;
    (void)bs_mem_zero(NULL, &td, sizeof(td));
    td.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width            = kW;
    td.Height           = kH;
    td.DepthOrArraySize = 1u;
    td.MipLevels        = 1u;
    td.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    td.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    ID3D12Resource *rt = NULL, *rb = NULL;
    hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_RENDER_TARGET, NULL,
        &IID_ID3D12Resource, (void **)&rt);
    HRESULT hr_rb = create_buffer_res(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)kPitch * (UINT64)kH,
                                      D3D12_RESOURCE_STATE_COPY_DEST, &rb);

    D3D12_DESCRIPTOR_HEAP_DESC hd;
    (void)bs_mem_zero(NULL, &hd, sizeof(hd));
    hd.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 1u;
    ID3D12DescriptorHeap *rtv_heap = NULL;
    HRESULT hr_h = ID3D12Device_CreateDescriptorHeap(
        dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);

    if (SUCCEEDED(hr) && SUCCEEDED(hr_rb) && SUCCEEDED(hr_h) && rt && rb && rtv_heap) {
        D3D12_CPU_DESCRIPTOR_HANDLE rtv =
            ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
        ID3D12Device_CreateRenderTargetView(dev, rt, NULL, rtv);

        const float clear_rgba[4] = { 0.05f, 0.08f, 0.16f, 1.00f };
        (void)ID3D12CommandAllocator_Reset(alloc);
        (void)ID3D12GraphicsCommandList_Reset(cl, alloc, tri.pso);
        d3d12_tri_record_draw(cl, &tri, rtv, kW, kH, clear_rgba, 0.0f, 1.0f);

        D3D12_RESOURCE_BARRIER b;
        (void)bs_mem_zero(NULL, &b, sizeof(b));
        b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = rt;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);

        D3D12_TEXTURE_COPY_LOCATION src_loc, dst_loc;
        (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
        (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
        src_loc.pResource                         = rt;
        src_loc.Type                              = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src_loc.SubresourceIndex                  = 0u;
        dst_loc.pResource                         = rb;
        dst_loc.Type                              = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst_loc.PlacedFootprint.Offset            = 0ull;
        dst_loc.PlacedFootprint.Footprint.Format  = DXGI_FORMAT_B8G8R8A8_UNORM;
        dst_loc.PlacedFootprint.Footprint.Width   = kW;
        dst_loc.PlacedFootprint.Footprint.Height  = kH;
        dst_loc.PlacedFootprint.Footprint.Depth   = 1u;
        dst_loc.PlacedFootprint.Footprint.RowPitch = kPitch;
        ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
        (void)ID3D12GraphicsCommandList_Close(cl);

        ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
        (*fence_val)++;
        (void)ID3D12CommandQueue_Signal(queue, fence, *fence_val);
        (void)ID3D12Fence_SetEventOnCompletion(fence, *fence_val, NULL);

        D3D12_RANGE rr = { 0u, (SIZE_T)(kPitch * kH) };
        D3D12_RANGE empty = { 0u, 0u };
        uint8_t *px = NULL;
        hr = ID3D12Resource_Map(rb, 0u, &rr, (void **)&px);

        uint8_t bg[4] = {0}, ctr[4] = {0}, top[4] = {0};
        if (SUCCEEDED(hr) && px) {
            /* BGRA8 bytes: [0]=B, [1]=G, [2]=R, [3]=A */
            const uint8_t *p_bg  = px + 2u * kPitch + 2u * 4u;
            const uint8_t *p_ctr = px + 64u * kPitch + 64u * 4u;
            const uint8_t *p_top = px + 30u * kPitch + 64u * 4u;
            for (int k = 0; k < 4; k++) { bg[k] = p_bg[k]; ctr[k] = p_ctr[k]; top[k] = p_top[k]; }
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

        int bg_ok  = (bg[2] <= 20u && bg[1] >= 14u && bg[1] <= 28u && bg[0] >= 34u && bg[0] <= 48u && bg[3] == 255u);
        int ctr_ok = (ctr[2] >= 115u && ctr[1] >= 95u && ctr[0] >= 85u && ctr[3] == 255u);
        int top_ok = (top[2] >= 195u && top[1] <= 100u && top[0] <= 100u && top[3] == 255u);
        CHECK(bg_ok && ctr_ok && top_ok && real_faults == 0ull && non_lag == 0ull,
              "D11b DXIL triangle readback exact (bg=%u,%u,%u ctr=%u,%u,%u top=%u,%u,%u faults=%llu)",
              bg[2], bg[1], bg[0], ctr[2], ctr[1], ctr[0], top[2], top[1], top[0],
              (unsigned long long)non_lag);
    } else {
        CHECK(0, "D11b offscreen RT/RB creation failed (0x%x, 0x%x, 0x%x)",
              (unsigned)hr, (unsigned)hr_rb, (unsigned)hr_h);
    }

    if (rtv_heap) ID3D12DescriptorHeap_Release(rtv_heap);
    if (rb)       ID3D12Resource_Release(rb);
    if (rt)       ID3D12Resource_Release(rt);
    d3d12_tri_pipeline_destroy(&tri);
}

static void s3d_copy_rt_and_wait(ID3D12CommandQueue *queue, ID3D12GraphicsCommandList *cl,
                                 ID3D12Fence *fence, uint64_t *fence_val,
                                 ID3D12Resource *rt, ID3D12Resource *rb,
                                 uint32_t w, uint32_t h, uint32_t pitch) {
    D3D12_RESOURCE_BARRIER b;
    (void)bs_mem_zero(NULL, &b, sizeof(b));
    b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource   = rt;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);

    D3D12_TEXTURE_COPY_LOCATION src_loc, dst_loc;
    (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
    (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
    src_loc.pResource                          = rt;
    src_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst_loc.pResource                          = rb;
    dst_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst_loc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_B8G8R8A8_UNORM;
    dst_loc.PlacedFootprint.Footprint.Width    = w;
    dst_loc.PlacedFootprint.Footprint.Height   = h;
    dst_loc.PlacedFootprint.Footprint.Depth    = 1u;
    dst_loc.PlacedFootprint.Footprint.RowPitch = pitch;
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);

    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &b);
    (void)ID3D12GraphicsCommandList_Close(cl);

    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
    (*fence_val)++;
    (void)ID3D12CommandQueue_Signal(queue, fence, *fence_val);
    (void)ID3D12Fence_SetEventOnCompletion(fence, *fence_val, NULL);
}

static void s3d_sample_bgra(const uint8_t *px, uint32_t pitch, uint32_t x, uint32_t y, uint8_t out_rgba[4]) {
    const uint8_t *p = px + y * pitch + x * 4u;
    out_rgba[0] = p[2]; /* R */
    out_rgba[1] = p[1]; /* G */
    out_rgba[2] = p[0]; /* B */
    out_rgba[3] = p[3]; /* A */
}

static void run_d3d12_scene3d_tests(bs_core_t *core, ID3D12Device *dev, pfn_serialize_rs_t ser_rs,
                                    ID3D12CommandQueue *queue, ID3D12CommandAllocator *alloc,
                                    ID3D12GraphicsCommandList *cl, ID3D12Fence *fence,
                                    uint64_t *fence_val) {
    const uint32_t kW = 128u, kH = 128u, kPitch = kW * 4u;
    d3d12_s3d_pipelines_t pipes;
    HRESULT hr = d3d12_s3d_pipelines_create(
        dev, ser_rs, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_D32_FLOAT, &pipes);
    CHECK(SUCCEEDED(hr) && pipes.pso_depth && pipes.pso_blend,
          "D12a CreateGraphicsPipelineState (3D depth + descriptor-table + alpha-blend) hr=0x%x",
          (unsigned)hr);
    if (FAILED(hr)) return;

    /* Create offscreen RT, D32_FLOAT depth buffer, and READBACK buffer. */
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
    td.SampleDesc.Count = 1u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    td.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    ID3D12Resource *rt = NULL, *dsv_tex = NULL, *rb = NULL;
    ID3D12Resource *tex = NULL, *tex_up = NULL, *cb_buf = NULL, *vb = NULL, *ib = NULL;
    ID3D12DescriptorHeap *rtv_heap = NULL, *dsv_heap = NULL, *srv_heap = NULL, *smp_heap = NULL;

    HRESULT h_rt  = ID3D12Device_CreateCommittedResource(
        dev, &hp_def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_RENDER_TARGET, NULL,
        &IID_ID3D12Resource, (void **)&rt);
    HRESULT h_dsv = d3d12_s3d_create_depth_tex(dev, kW, kH, &dsv_tex);
    HRESULT h_rb  = create_buffer_res(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)kPitch * (UINT64)kH,
                                      D3D12_RESOURCE_STATE_COPY_DEST, &rb);

    D3D12_DESCRIPTOR_HEAP_DESC hd;
    (void)bs_mem_zero(NULL, &hd, sizeof(hd));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1u;
    HRESULT h_h1 = ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors = 1u;
    HRESULT h_h2 = ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&dsv_heap);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 6u;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    HRESULT h_h3 = ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&srv_heap);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; hd.NumDescriptors = 1u;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    HRESULT h_h4 = ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&smp_heap);

    /* 3 immutable CB slices: [0]=opaque untextured (D12), [1]=opaque textured (D13a), [2]=50% blue blend (D13b). */
    d3d12_s3d_cb_t cbs[3];
    (void)bs_mem_zero(NULL, cbs, sizeof(cbs));
    for (int i = 0; i < 3; i++) d3d12_s3d_mat4_identity(cbs[i].mvp);
    cbs[0].tint[0] = 1.0f; cbs[0].tint[1] = 1.0f; cbs[0].tint[2] = 1.0f; cbs[0].tint[3] = 1.0f; cbs[0].use_tex = 0.0f;
    cbs[1].tint[0] = 1.0f; cbs[1].tint[1] = 1.0f; cbs[1].tint[2] = 1.0f; cbs[1].tint[3] = 1.0f; cbs[1].use_tex = 1.0f;
    cbs[2].tint[0] = 0.0f; cbs[2].tint[1] = 0.0f; cbs[2].tint[2] = 1.0f; cbs[2].tint[3] = 0.5f; cbs[2].use_tex = 0.0f;
    HRESULT h_cb = d3d12_s3d_create_upload_buf(dev, cbs, sizeof(cbs), &cb_buf);

    /* 4 quads (16 verts, 24 uint16 indices):
     *   Quad 0 (verts 0..3):  D12 near green  z=0.25, x=[-0.8,+0.2], y=[-0.6,+0.6]
     *   Quad 1 (verts 4..7):  D12 far  red    z=0.75, x=[-0.2,+0.8], y=[-0.6,+0.6]
     *   Quad 2 (verts 8..11): D13 textured    z=0.50, x=[-0.8,+0.8], y=[-0.8,+0.8]
     *   Quad 3 (verts 12..15):D13 blend BR    z=0.50, x=[ 0.0,+0.8], y=[-0.8, 0.0] */
    static const d3d12_s3d_vertex_t kVerts[16] = {
        /* Quad 0: near green */
        { { -0.8f,  0.6f, 0.25f }, { 0.0f, 0.0f }, { 0.10f, 0.90f, 0.20f, 1.0f } },
        { {  0.2f,  0.6f, 0.25f }, { 1.0f, 0.0f }, { 0.10f, 0.90f, 0.20f, 1.0f } },
        { {  0.2f, -0.6f, 0.25f }, { 1.0f, 1.0f }, { 0.10f, 0.90f, 0.20f, 1.0f } },
        { { -0.8f, -0.6f, 0.25f }, { 0.0f, 1.0f }, { 0.10f, 0.90f, 0.20f, 1.0f } },
        /* Quad 1: far red */
        { { -0.2f,  0.6f, 0.75f }, { 0.0f, 0.0f }, { 0.95f, 0.15f, 0.15f, 1.0f } },
        { {  0.8f,  0.6f, 0.75f }, { 1.0f, 0.0f }, { 0.95f, 0.15f, 0.15f, 1.0f } },
        { {  0.8f, -0.6f, 0.75f }, { 1.0f, 1.0f }, { 0.95f, 0.15f, 0.15f, 1.0f } },
        { { -0.2f, -0.6f, 0.75f }, { 0.0f, 1.0f }, { 0.95f, 0.15f, 0.15f, 1.0f } },
        /* Quad 2: textured 4-quadrant */
        { { -0.8f,  0.8f, 0.50f }, { 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { {  0.8f,  0.8f, 0.50f }, { 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { {  0.8f, -0.8f, 0.50f }, { 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { { -0.8f, -0.8f, 0.50f }, { 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        /* Quad 3: BR alpha-blend overlay */
        { {  0.0f,  0.0f, 0.50f }, { 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { {  0.8f,  0.0f, 0.50f }, { 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { {  0.8f, -0.8f, 0.50f }, { 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
        { {  0.0f, -0.8f, 0.50f }, { 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } },
    };
    static const uint16_t kIdx[24] = {
         0u,  1u,  2u,  0u,  2u,  3u,
         4u,  5u,  6u,  4u,  6u,  7u,
         8u,  9u, 10u,  8u, 10u, 11u,
        12u, 13u, 14u, 12u, 14u, 15u,
    };
    HRESULT h_vb = d3d12_s3d_create_upload_buf(dev, kVerts, sizeof(kVerts), &vb);
    HRESULT h_ib = d3d12_s3d_create_upload_buf(dev, kIdx, sizeof(kIdx), &ib);

    if (FAILED(h_rt) || FAILED(h_dsv) || FAILED(h_rb) || FAILED(h_h1) || FAILED(h_h2) ||
        FAILED(h_h3) || FAILED(h_h4) || FAILED(h_cb) || FAILED(h_vb) || FAILED(h_ib)) {
        CHECK(0, "D12/D13 setup failed");
        goto cleanup;
    }

    (void)ID3D12CommandAllocator_Reset(alloc);
    (void)ID3D12GraphicsCommandList_Reset(cl, alloc, pipes.pso_depth);
    HRESULT h_tx = d3d12_s3d_create_quadrant_tex(dev, cl, &tex, &tex_up);
    if (FAILED(h_tx) || !tex) {
        CHECK(0, "D12/D13 quadrant Texture2D upload failed hr=0x%x", (unsigned)h_tx);
        (void)ID3D12GraphicsCommandList_Close(cl);
        goto cleanup;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(dsv_heap);
    ID3D12Device_CreateRenderTargetView(dev, rt, NULL, rtv);
    ID3D12Device_CreateDepthStencilView(dev, dsv_tex, NULL, dsv);

    UINT srv_inc = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu0 = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(srv_heap);
    D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu0 = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(srv_heap);
    D3D12_GPU_VIRTUAL_ADDRESS cb_gpu = ID3D12Resource_GetGPUVirtualAddress(cb_buf);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvd;
    (void)bs_mem_zero(NULL, &srvd, sizeof(srvd));
    srvd.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvd.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvd.Texture2D.MipLevels     = 1u;

    for (uint32_t p = 0u; p < 3u; p++) {
        D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd;
        cbvd.BufferLocation = cb_gpu + (UINT64)p * (UINT64)sizeof(d3d12_s3d_cb_t);
        cbvd.SizeInBytes    = (UINT)sizeof(d3d12_s3d_cb_t);
        D3D12_CPU_DESCRIPTOR_HANDLE c_cb = { srv_cpu0.ptr + (SIZE_T)(p * 2u) * (SIZE_T)srv_inc };
        D3D12_CPU_DESCRIPTOR_HANDLE c_tx = { srv_cpu0.ptr + (SIZE_T)(p * 2u + 1u) * (SIZE_T)srv_inc };
        ID3D12Device_CreateConstantBufferView(dev, &cbvd, c_cb);
        ID3D12Device_CreateShaderResourceView(dev, tex, &srvd, c_tx);
    }

    D3D12_SAMPLER_DESC smpd;
    (void)bs_mem_zero(NULL, &smpd, sizeof(smpd));
    smpd.Filter         = D3D12_FILTER_MIN_MAG_MIP_POINT;
    smpd.AddressU       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    smpd.AddressV       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    smpd.AddressW       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    smpd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    smpd.MaxLOD         = 3.402823466e+38f;
    ID3D12Device_CreateSampler(
        dev, &smpd, ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(smp_heap));
    D3D12_GPU_DESCRIPTOR_HANDLE smp_gpu0 = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(smp_heap);

    D3D12_VERTEX_BUFFER_VIEW vbv = {
        ID3D12Resource_GetGPUVirtualAddress(vb), (UINT)sizeof(kVerts), (UINT)sizeof(d3d12_s3d_vertex_t)
    };
    D3D12_INDEX_BUFFER_VIEW ibv = {
        ID3D12Resource_GetGPUVirtualAddress(ib), (UINT)sizeof(kIdx), DXGI_FORMAT_R16_UINT
    };
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, (float)kW, (float)kH, 0.0f, 1.0f };
    D3D12_RECT sc = { 0, 0, (LONG)kW, (LONG)kH };
    const float clear_rgba[4] = { 0.05f, 0.08f, 0.16f, 1.00f };
    ID3D12DescriptorHeap *heaps[2] = { srv_heap, smp_heap };

    /* ---- D12: Indexed 3D + D32_FLOAT Depth Occlusion (near green drawn before far red) ---- */
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtv, FALSE, &dsv);
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, clear_rgba, 0u, NULL);
    ID3D12GraphicsCommandList_ClearDepthStencilView(cl, dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, NULL);
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 2u, heaps);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, pipes.rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, pipes.pso_depth);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 0u, srv_gpu0);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 1u, smp_gpu0);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &vbv);
    ID3D12GraphicsCommandList_IASetIndexBuffer(cl, &ibv);
    ID3D12GraphicsCommandList_DrawIndexedInstanced(cl, 6u, 1u, 0u, 0, 0u); /* near green */
    ID3D12GraphicsCommandList_DrawIndexedInstanced(cl, 6u, 1u, 6u, 0, 0u); /* far red */
    s3d_copy_rt_and_wait(queue, cl, fence, fence_val, rt, rb, kW, kH, kPitch);

    D3D12_RANGE rr = { 0u, (SIZE_T)(kPitch * kH) };
    D3D12_RANGE empty = { 0u, 0u };
    uint8_t *px = NULL;
    uint8_t p_bg[4] = {0}, p_l[4] = {0}, p_c[4] = {0}, p_r[4] = {0};
    if (SUCCEEDED(ID3D12Resource_Map(rb, 0u, &rr, (void **)&px)) && px) {
        s3d_sample_bgra(px, kPitch,  2u,  2u, p_bg);
        s3d_sample_bgra(px, kPitch, 32u, 64u, p_l);
        s3d_sample_bgra(px, kPitch, 64u, 64u, p_c);
        s3d_sample_bgra(px, kPitch, 96u, 64u, p_r);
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
    int d12_ok =
        (p_bg[0] <= 20u && p_bg[1] >= 14u && p_bg[2] >= 34u) &&
        (p_l[0] <= 40u && p_l[1] >= 210u && p_l[2] <= 70u) &&
        (p_c[0] <= 40u && p_c[1] >= 210u && p_c[2] <= 70u) && /* overlap occluded! */
        (p_r[0] >= 220u && p_r[1] <= 55u && p_r[2] <= 55u) &&
        real_faults == 0ull && non_lag == 0ull;
    CHECK(d12_ok,
          "D12b Indexed 3D + D32_FLOAT depth occlusion exact (L=%u,%u,%u C=%u,%u,%u R=%u,%u,%u faults=%llu)",
          p_l[0], p_l[1], p_l[2], p_c[0], p_c[1], p_c[2], p_r[0], p_r[1], p_r[2],
          (unsigned long long)non_lag);

    /* ---- D13: SHADER_VISIBLE CBV/SRV/SAMPLER Heaps + Texture2D Sample + Alpha Blend ---- */
    (void)ID3D12CommandAllocator_Reset(alloc);
    (void)ID3D12GraphicsCommandList_Reset(cl, alloc, pipes.pso_depth);
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtv, FALSE, &dsv);
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv, clear_rgba, 0u, NULL);
    ID3D12GraphicsCommandList_ClearDepthStencilView(cl, dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, NULL);
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 2u, heaps);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, pipes.rs);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 1u, smp_gpu0);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &vbv);
    ID3D12GraphicsCommandList_IASetIndexBuffer(cl, &ibv);

    D3D12_GPU_DESCRIPTOR_HANDLE tbl_tex   = { srv_gpu0.ptr + (UINT64)(2u * srv_inc) };
    D3D12_GPU_DESCRIPTOR_HANDLE tbl_blend = { srv_gpu0.ptr + (UINT64)(4u * srv_inc) };

    ID3D12GraphicsCommandList_SetPipelineState(cl, pipes.pso_depth);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 0u, tbl_tex);
    ID3D12GraphicsCommandList_DrawIndexedInstanced(cl, 6u, 1u, 12u, 0, 0u); /* textured quad */

    ID3D12GraphicsCommandList_SetPipelineState(cl, pipes.pso_blend);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 0u, tbl_blend);
    ID3D12GraphicsCommandList_DrawIndexedInstanced(cl, 6u, 1u, 18u, 0, 0u); /* 50% blue over BR */
    s3d_copy_rt_and_wait(queue, cl, fence, fence_val, rt, rb, kW, kH, kPitch);

    uint8_t tl[4] = {0}, tr[4] = {0}, bl[4] = {0}, br[4] = {0};
    if (SUCCEEDED(ID3D12Resource_Map(rb, 0u, &rr, (void **)&px)) && px) {
        s3d_sample_bgra(px, kPitch, 38u, 38u, tl);
        s3d_sample_bgra(px, kPitch, 90u, 38u, tr);
        s3d_sample_bgra(px, kPitch, 38u, 90u, bl);
        s3d_sample_bgra(px, kPitch, 90u, 90u, br);
        ID3D12Resource_Unmap(rb, 0u, &empty);
    }
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &cs);
        real_faults = core_faults_from_stats(&cs, &non_lag);
    }
    int d13_ok =
        (tl[0] >= 235u && tl[1] >= 220u && tl[2] <= 20u) && /* Yellow */
        (tr[0] <= 20u  && tr[1] >= 220u && tr[2] >= 235u) && /* Cyan */
        (bl[0] >= 235u && bl[1] <= 20u  && bl[2] >= 220u) && /* Magenta */
        (br[0] >= 105u && br[0] <= 140u && br[1] >= 105u && br[1] <= 140u && br[2] >= 235u) && /* 50% blue on white */
        real_faults == 0ull && non_lag == 0ull;
    CHECK(d13_ok,
          "D13 Descriptor heaps + Texture2D Sample + AlphaBlend exact (TL=%u,%u,%u TR=%u,%u,%u BL=%u,%u,%u BR=%u,%u,%u faults=%llu)",
          tl[0], tl[1], tl[2], tr[0], tr[1], tr[2], bl[0], bl[1], bl[2], br[0], br[1], br[2],
          (unsigned long long)non_lag);

cleanup:
    if (ib)       ID3D12Resource_Release(ib);
    if (vb)       ID3D12Resource_Release(vb);
    if (cb_buf)   ID3D12Resource_Release(cb_buf);
    if (tex_up)   ID3D12Resource_Release(tex_up);
    if (tex)      ID3D12Resource_Release(tex);
    if (smp_heap) ID3D12DescriptorHeap_Release(smp_heap);
    if (srv_heap) ID3D12DescriptorHeap_Release(srv_heap);
    if (dsv_heap) ID3D12DescriptorHeap_Release(dsv_heap);
    if (rtv_heap) ID3D12DescriptorHeap_Release(rtv_heap);
    if (rb)       ID3D12Resource_Release(rb);
    if (dsv_tex)  ID3D12Resource_Release(dsv_tex);
    if (rt)       ID3D12Resource_Release(rt);
    d3d12_s3d_pipelines_destroy(&pipes);
}

#include "test_d3d12_compute_indirect.h"

int main(int argc, char **argv) {
    if (argc < 3 || !argv[1] || !argv[2]) {
        fprintf(stderr, "Usage: %s <vkd3d.patron> <vk.patron> [native_runtime_dir]\n", argv[0]);
        return 2;
    }
    const char *native_dir = (argc >= 4 && argv[3] && argv[3][0]) ? argv[3] : NULL;

    bs_host_create_info_t hci;
    (void)bs_mem_zero(NULL, &hci, sizeof(hci));
    hci.size          = (uint32_t)sizeof(hci);
    hci.abi_version   = BS_HOST_ABI_VERSION;
    hci.width         = 128u;
    hci.height        = 128u;
    hci.window_mode   = BS_HOST_WINDOW_HEADLESS;
    hci.async_workers = 2u;
    bs_host_t *host = bs_host_create(&hci);
    CHECK(host != NULL, "D0 bs_host_create headless");
    if (!host) return 1;

    int rc_vk = bs_host_load_plugin(host, argv[2], NULL);
    int rc_v3 = bs_host_load_plugin(host, argv[1], NULL);
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
    CHECK(rc_vk == BS_FORGE_OK && rc_v3 == BS_FORGE_OK && vkd3d != NULL,
          "D0b loaded vk.patron + vkd3d.patron");
    if (!vkd3d) { bs_host_destroy(host); return 1; }

    if (native_dir) {
        int drc = vkd3d->set_runtime_dir(vkd3d->ctx, native_dir);
        CHECK(drc == P_VKD3D_OK, "D0c set_runtime_dir(%s) rc=%d", native_dir, drc);
    } else {
        CHECK(1, "D0c using zero-config bundled vkd3d.patron/Contents/Frameworks/libvkd3d_native.dylib");
    }

    p_vkd3d_d3d12_desc_t ddesc;
    (void)bs_mem_zero(NULL, &ddesc, sizeof(ddesc));
    ddesc.size              = (uint32_t)sizeof(ddesc);
    ddesc.min_feature_level = (uint32_t)D3D_FEATURE_LEVEL_11_0;

    ID3D12Device *dev = NULL;
    int crc = vkd3d->create_d3d12_device(vkd3d->ctx, &ddesc, &IID_ID3D12Device, (void **)&dev);
    p_vkd3d_status_t st;
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    CHECK(crc == P_VKD3D_OK && dev != NULL && st.backend_loaded == 1u && st.active_devices == 1u,
          "D1 create_d3d12_device via native vkd3d-proton rc=%d dev=%p active=%u",
          crc, (void *)dev, st.active_devices);
    if (!dev) {
        bs_host_destroy(host);
        printf("P_VKD3D_D3D12_GPU: fails=%d\n", g_fails);
        return 1;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
    (void)bs_mem_zero(NULL, &opts, sizeof(opts));
    HRESULT hr = ID3D12Device_CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, sizeof(opts));
    CHECK(SUCCEEDED(hr), "D1b CheckFeatureSupport(OPTIONS) hr=0x%x rb_tier=%d heap_tier=%d",
          (unsigned)hr, (int)opts.ResourceBindingTier, (int)opts.ResourceHeapTier);

    ID3D12CommandQueue *queue = NULL;
    D3D12_COMMAND_QUEUE_DESC qd;
    (void)bs_mem_zero(NULL, &qd, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue);
    CHECK(SUCCEEDED(hr) && queue != NULL, "D2a CreateCommandQueue(DIRECT) hr=0x%x", (unsigned)hr);

    ID3D12CommandAllocator *alloc = NULL;
    hr = ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                             &IID_ID3D12CommandAllocator, (void **)&alloc);
    CHECK(SUCCEEDED(hr) && alloc != NULL, "D2b CreateCommandAllocator hr=0x%x", (unsigned)hr);

    ID3D12GraphicsCommandList *cl = NULL;
    if (alloc) {
        hr = ID3D12Device_CreateCommandList(dev, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL,
                                            &IID_ID3D12GraphicsCommandList, (void **)&cl);
    }
    CHECK(SUCCEEDED(hr) && cl != NULL, "D2c CreateCommandList hr=0x%x", (unsigned)hr);

    const uint32_t kWords = 64u;
    const UINT64 kBytes = (UINT64)(kWords * sizeof(uint32_t));
    ID3D12Resource *up_buf = NULL, *gpu_buf = NULL, *rb_buf = NULL;
    HRESULT hr_u = create_buffer_res(dev, D3D12_HEAP_TYPE_UPLOAD, kBytes,
                                     D3D12_RESOURCE_STATE_GENERIC_READ, &up_buf);
    HRESULT hr_g = create_buffer_res(dev, D3D12_HEAP_TYPE_DEFAULT, kBytes,
                                     D3D12_RESOURCE_STATE_COPY_DEST, &gpu_buf);
    HRESULT hr_r = create_buffer_res(dev, D3D12_HEAP_TYPE_READBACK, kBytes,
                                     D3D12_RESOURCE_STATE_COPY_DEST, &rb_buf);
    CHECK(SUCCEEDED(hr_u) && SUCCEEDED(hr_g) && SUCCEEDED(hr_r) && up_buf && gpu_buf && rb_buf,
          "D3 CreateCommittedResource UPLOAD/DEFAULT/READBACK (0x%x, 0x%x, 0x%x)",
          (unsigned)hr_u, (unsigned)hr_g, (unsigned)hr_r);

    ID3D12Fence *fence = NULL;
    hr = ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
    CHECK(SUCCEEDED(hr) && fence != NULL, "D3b CreateFence hr=0x%x", (unsigned)hr);

    bs_core_t *core = bs_host_get_core(host);
    bs_core_stats_t s0, s1;
    (void)bs_mem_zero(NULL, &s0, sizeof(s0));
    (void)bs_mem_zero(NULL, &s1, sizeof(s1));
    if (core) bs_core_get_stats(core, &s0);

    if (queue && alloc && cl && up_buf && gpu_buf && rb_buf && fence) {
        D3D12_RANGE empty_range = { 0u, 0u };
        uint32_t *mapped_up = NULL;
        hr = ID3D12Resource_Map(up_buf, 0u, &empty_range, (void **)&mapped_up);
        CHECK(SUCCEEDED(hr) && mapped_up != NULL, "D4a Map UPLOAD buffer hr=0x%x", (unsigned)hr);
        if (mapped_up) {
            for (uint32_t i = 0u; i < kWords; i++) mapped_up[i] = 0xD3D12000u + i;
            ID3D12Resource_Unmap(up_buf, 0u, NULL);
        }

        ID3D12GraphicsCommandList_CopyBufferRegion(cl, gpu_buf, 0ull, up_buf, 0ull, kBytes);

        D3D12_RESOURCE_BARRIER bar;
        (void)bs_mem_zero(NULL, &bar, sizeof(bar));
        bar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        bar.Transition.pResource   = gpu_buf;
        bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
        ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);

        ID3D12GraphicsCommandList_CopyBufferRegion(cl, rb_buf, 0ull, gpu_buf, 0ull, kBytes);
        hr = ID3D12GraphicsCommandList_Close(cl);
        CHECK(SUCCEEDED(hr), "D4b CommandList Close hr=0x%x", (unsigned)hr);

        ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
        hr = ID3D12CommandQueue_Signal(queue, fence, 1ull);
        CHECK(SUCCEEDED(hr), "D5a Queue Signal(fence, 1) hr=0x%x", (unsigned)hr);

        hr = ID3D12Fence_SetEventOnCompletion(fence, 1ull, NULL);
        UINT64 completed = ID3D12Fence_GetCompletedValue(fence);
        CHECK(SUCCEEDED(hr) && completed >= 1ull,
              "D5b Fence SetEventOnCompletion(NULL) hr=0x%x completed=%llu",
              (unsigned)hr, (unsigned long long)completed);

        if (core) {
            bs_core_flush_contracts(core);
            bs_core_get_stats(core, &s1);
        }

        D3D12_RANGE read_range = { 0u, (SIZE_T)kBytes };
        uint32_t *mapped_rb = NULL;
        hr = ID3D12Resource_Map(rb_buf, 0u, &read_range, (void **)&mapped_rb);
        uint32_t match = 0u;
        if (SUCCEEDED(hr) && mapped_rb) {
            for (uint32_t i = 0u; i < kWords; i++) {
                if (mapped_rb[i] == (0xD3D12000u + i)) match++;
            }
            ID3D12Resource_Unmap(rb_buf, 0u, &empty_range);
        }
        const uint64_t real_faults =
            s1.contract_stale_res + s1.contract_oob_bind + s1.contract_argbuf_bad +
            s1.contract_drops + s1.contract_manifest_mismatch +
            s1.contract_unbound_slots + s1.contract_leaks;
        const uint64_t non_lag =
            (s1.contract_violations >= s1.contract_station_lag)
                ? (s1.contract_violations - s1.contract_station_lag)
                : s1.contract_violations;
        CHECK(match == kWords && s1.frames_committed > s0.frames_committed &&
              real_faults == 0ull && non_lag == 0ull,
              "D6 D3D12 GPU copy exact (%u/%u words, commits %llu -> %llu, faults=%llu)",
              match, kWords, (unsigned long long)s0.frames_committed,
              (unsigned long long)s1.frames_committed, (unsigned long long)non_lag);
    }

    pfn_serialize_rs_t ser_rs =
        (pfn_serialize_rs_t)vkd3d->get_proc_addr(vkd3d->ctx, "D3D12SerializeRootSignature");
    ID3D12RootSignature *rs = NULL;
    if (ser_rs) {
        D3D12_ROOT_SIGNATURE_DESC rsd;
        (void)bs_mem_zero(NULL, &rsd, sizeof(rsd));
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ID3DBlob *blob = NULL, *err = NULL;
        hr = ser_rs(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &err);
        if (SUCCEEDED(hr) && blob) {
            hr = ID3D12Device_CreateRootSignature(
                dev, 0u, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                &IID_ID3D12RootSignature, (void **)&rs);
            ID3D10Blob_Release(blob);
        }
        if (err) ID3D10Blob_Release(err);
    }
    CHECK(rs != NULL, "D7 D3D12SerializeRootSignature + CreateRootSignature ok");

    if (queue && alloc && cl && fence) {
        uint64_t fence_val = 1ull;
        run_d3d12_swapchain_test(vkd3d, core, dev, queue, alloc, cl, fence, &fence_val);
        if (ser_rs) {
            run_d3d12_dxil_triangle_readback(core, dev, ser_rs, queue, alloc, cl, fence, &fence_val);
            run_d3d12_scene3d_tests(core, dev, ser_rs, queue, alloc, cl, fence, &fence_val);
            run_d3d12_compute_test(core, dev, ser_rs, queue, alloc, cl, fence, &fence_val);
            run_d3d12_indirect_msaa_test(core, dev, ser_rs, queue, alloc, cl, fence, &fence_val);
        }
    }

    if (rs)    ID3D12RootSignature_Release(rs);
    if (fence) ID3D12Fence_Release(fence);
    if (rb_buf) ID3D12Resource_Release(rb_buf);
    if (gpu_buf) ID3D12Resource_Release(gpu_buf);
    if (up_buf) ID3D12Resource_Release(up_buf);
    if (cl)    ID3D12GraphicsCommandList_Release(cl);
    if (alloc) ID3D12CommandAllocator_Release(alloc);
    if (queue) ID3D12CommandQueue_Release(queue);
    ID3D12Device_Release(dev);

    bs_host_destroy(host);
    printf("P_VKD3D_D3D12_GPU: fails=%d\n", g_fails);
    return (g_fails == 0) ? 0 : 1;
}

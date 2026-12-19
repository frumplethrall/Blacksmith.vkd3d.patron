/*
 * vkd3d.patron/tests/test_p_vkd3d_window.c
 * Live windowed macOS Blacksmith host test for vkd3d.patron ("driver.d3d12").
 *
 * ZERO <vulkan/vulkan.h> includes, ZERO manual set_runtime_dir():
 * auto-discovers bundled vkd3d.patron/Contents/Frameworks/libvkd3d_native.dylib
 * and drives a real depth-tested, textured rotating 3D D3D12 cube through
 * SM 6.0 DXIL shaders, SHADER_VISIBLE CBV/SRV/SAMPLER descriptor heaps,
 * D32_FLOAT depth buffer, and vkd3d.v1 swapchain presentation + live resize
 * under BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1.
 */
#define INITGUID
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#include "vkd3d_windows.h"
#include "vkd3d_d3d12.h"

#include "bs_abi_window_types.h"
#include "bs_bellows_lock.h"
#include "bs_bellows_mem_ops.h"
#include "bs_core.h"
#include "bs_shopkeep_host.h"
#include "p_vkd3d_contract.h"
#include "test_d3d12_scene3d_fixture.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN_KEY_ESCAPE 53u
#define WIN_SWAP_BUFS  3u

typedef struct win_d3d12_state {
    p_vkd3d_service_v1_t       *vkd3d;
    ID3D12Device               *dev;
    ID3D12CommandQueue         *queue;
    ID3D12CommandAllocator     *allocs[WIN_SWAP_BUFS];
    ID3D12GraphicsCommandList  *cl;
    ID3D12Fence                *fence;
    uint64_t                    fence_val;
    uint64_t                    frame_fence_vals[WIN_SWAP_BUFS];
    p_vkd3d_swapchain_t        *swapchain;
    ID3D12DescriptorHeap       *rtv_heap;
    ID3D12DescriptorHeap       *dsv_heap;
    ID3D12DescriptorHeap       *srv_heap;
    ID3D12DescriptorHeap       *smp_heap;
    ID3D12Resource             *backbuffers[WIN_SWAP_BUFS];
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[WIN_SWAP_BUFS];
    ID3D12Resource             *dsv_tex;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv;
    ID3D12Resource             *cube_vb;
    ID3D12Resource             *cube_ib;
    ID3D12Resource             *tex;
    ID3D12Resource             *tex_upload;
    ID3D12Resource             *cb_buf;
    d3d12_s3d_cb_t             *cb_mapped;
    D3D12_VERTEX_BUFFER_VIEW    vbv;
    D3D12_INDEX_BUFFER_VIEW     ibv;
    UINT                        srv_inc;
    d3d12_s3d_pipelines_t       pipes;
    uint32_t                    swap_w;
    uint32_t                    swap_h;
} win_d3d12_state_t;

typedef struct win_app {
    bs_host_t        *host;
    bs_lock_t         lock;
    uint32_t          pending_w;
    uint32_t          pending_h;
    uint32_t          resize_pending;
    uint64_t          frames_presented;
    win_d3d12_state_t d12;
} win_app_t;

/* ---- Row-Vector Left-Handed 3D Matrix Math (D3D12 [0, 1] Clip Z) ---- */

static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    float r[16];
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += a[row * 4 + k] * b[k * 4 + col];
            r[row * 4 + col] = sum;
        }
    }
    (void)bs_mem_copy(NULL, out, sizeof(r), r, sizeof(r));
}

static void mat4_build_cube_mvp(float out[16], float ax, float ay, float aspect) {
    float sx = sinf(ax), cx = cosf(ax);
    float sy = sinf(ay), cy = cosf(ay);
    float rx[16], ry[16], tr[16], pr[16], m0[16], m1[16];

    d3d12_s3d_mat4_identity(rx);
    rx[5] = cx; rx[6] = sx; rx[9] = -sx; rx[10] = cx;

    d3d12_s3d_mat4_identity(ry);
    ry[0] = cy; ry[2] = -sy; ry[8] = sy; ry[10] = cy;

    d3d12_s3d_mat4_identity(tr);
    tr[14] = 3.25f;

    const float fov_y = 0.78539816f; /* 45 deg */
    const float zn = 0.1f, zf = 50.0f;
    const float ys = 1.0f / tanf(fov_y * 0.5f);
    const float xs = ys / ((aspect > 0.05f) ? aspect : 1.0f);
    const float q  = zf / (zf - zn);
    (void)bs_mem_zero(NULL, pr, sizeof(pr));
    pr[0] = xs; pr[5] = ys; pr[10] = q; pr[11] = 1.0f; pr[14] = -zn * q;

    mat4_mul(m0, rx, ry);
    mat4_mul(m1, m0, tr);
    mat4_mul(out, m1, pr);
}

static HRESULT create_checker_texture(ID3D12Device *dev, ID3D12GraphicsCommandList *cl,
                                      ID3D12Resource **out_tex, ID3D12Resource **out_upload) {
    const uint32_t kW = 64u, kH = 64u, kPitch = 256u;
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
    td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
        &IID_ID3D12Resource, (void **)out_tex);
    if (FAILED(hr) || !*out_tex) return FAILED(hr) ? hr : E_FAIL;

    uint8_t *pixels = (uint8_t *)bs_mem_host_calloc(NULL, (size_t)kPitch * (size_t)kH, 1u);
    if (!pixels) {
        ID3D12Resource_Release(*out_tex);
        *out_tex = NULL;
        return E_OUTOFMEMORY;
    }
    for (uint32_t y = 0u; y < kH; y++) {
        for (uint32_t x = 0u; x < kW; x++) {
            uint8_t *p = pixels + y * kPitch + x * 4u;
            int border = (x < 3u || x >= kW - 3u || y < 3u || y >= kH - 3u);
            int chk    = (((x >> 3) ^ (y >> 3)) & 1u) != 0u;
            uint8_t v  = border ? 255u : (chk ? 245u : 170u);
            p[0] = v; p[1] = v; p[2] = v; p[3] = 255u;
        }
    }
    hr = d3d12_s3d_create_upload_buf(dev, pixels, (UINT64)kPitch * (UINT64)kH, out_upload);
    bs_mem_host_free(NULL, pixels);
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
    src_loc.pResource                          = *out_upload;
    src_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src_loc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R8G8B8A8_UNORM;
    src_loc.PlacedFootprint.Footprint.Width    = kW;
    src_loc.PlacedFootprint.Footprint.Height   = kH;
    src_loc.PlacedFootprint.Footprint.Depth    = 1u;
    src_loc.PlacedFootprint.Footprint.RowPitch = kPitch;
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

static HRESULT create_cube_geometry(ID3D12Device *dev, ID3D12Resource **out_vb,
                                    ID3D12Resource **out_ib, D3D12_VERTEX_BUFFER_VIEW *out_vbv,
                                    D3D12_INDEX_BUFFER_VIEW *out_ibv) {
    const float h = 0.85f;
    const d3d12_s3d_vertex_t kVerts[24] = {
        /* Front (-Z): Coral Red */
        { { -h,  h, -h }, { 0.0f, 0.0f }, { 0.96f, 0.30f, 0.28f, 1.0f } },
        { {  h,  h, -h }, { 1.0f, 0.0f }, { 0.96f, 0.30f, 0.28f, 1.0f } },
        { {  h, -h, -h }, { 1.0f, 1.0f }, { 0.96f, 0.30f, 0.28f, 1.0f } },
        { { -h, -h, -h }, { 0.0f, 1.0f }, { 0.96f, 0.30f, 0.28f, 1.0f } },
        /* Back (+Z): Turquoise Cyan */
        { {  h,  h,  h }, { 0.0f, 0.0f }, { 0.16f, 0.86f, 0.90f, 1.0f } },
        { { -h,  h,  h }, { 1.0f, 0.0f }, { 0.16f, 0.86f, 0.90f, 1.0f } },
        { { -h, -h,  h }, { 1.0f, 1.0f }, { 0.16f, 0.86f, 0.90f, 1.0f } },
        { {  h, -h,  h }, { 0.0f, 1.0f }, { 0.16f, 0.86f, 0.90f, 1.0f } },
        /* Right (+X): Emerald Green */
        { {  h,  h, -h }, { 0.0f, 0.0f }, { 0.22f, 0.88f, 0.38f, 1.0f } },
        { {  h,  h,  h }, { 1.0f, 0.0f }, { 0.22f, 0.88f, 0.38f, 1.0f } },
        { {  h, -h,  h }, { 1.0f, 1.0f }, { 0.22f, 0.88f, 0.38f, 1.0f } },
        { {  h, -h, -h }, { 0.0f, 1.0f }, { 0.22f, 0.88f, 0.38f, 1.0f } },
        /* Left (-X): Orchid Magenta */
        { { -h,  h,  h }, { 0.0f, 0.0f }, { 0.88f, 0.26f, 0.84f, 1.0f } },
        { { -h,  h, -h }, { 1.0f, 0.0f }, { 0.88f, 0.26f, 0.84f, 1.0f } },
        { { -h, -h, -h }, { 1.0f, 1.0f }, { 0.88f, 0.26f, 0.84f, 1.0f } },
        { { -h, -h,  h }, { 0.0f, 1.0f }, { 0.88f, 0.26f, 0.84f, 1.0f } },
        /* Top (+Y): Golden Amber */
        { { -h,  h,  h }, { 0.0f, 0.0f }, { 0.98f, 0.78f, 0.18f, 1.0f } },
        { {  h,  h,  h }, { 1.0f, 0.0f }, { 0.98f, 0.78f, 0.18f, 1.0f } },
        { {  h,  h, -h }, { 1.0f, 1.0f }, { 0.98f, 0.78f, 0.18f, 1.0f } },
        { { -h,  h, -h }, { 0.0f, 1.0f }, { 0.98f, 0.78f, 0.18f, 1.0f } },
        /* Bottom (-Y): Azure Blue */
        { { -h, -h, -h }, { 0.0f, 0.0f }, { 0.26f, 0.52f, 0.98f, 1.0f } },
        { {  h, -h, -h }, { 1.0f, 0.0f }, { 0.26f, 0.52f, 0.98f, 1.0f } },
        { {  h, -h,  h }, { 1.0f, 1.0f }, { 0.26f, 0.52f, 0.98f, 1.0f } },
        { { -h, -h,  h }, { 0.0f, 1.0f }, { 0.26f, 0.52f, 0.98f, 1.0f } },
    };
    uint16_t idx[36];
    for (uint16_t f = 0u; f < 6u; f++) {
        uint16_t b = (uint16_t)(f * 4u);
        idx[f * 6u + 0u] = (uint16_t)(b + 0u);
        idx[f * 6u + 1u] = (uint16_t)(b + 1u);
        idx[f * 6u + 2u] = (uint16_t)(b + 2u);
        idx[f * 6u + 3u] = (uint16_t)(b + 0u);
        idx[f * 6u + 4u] = (uint16_t)(b + 2u);
        idx[f * 6u + 5u] = (uint16_t)(b + 3u);
    }

    HRESULT hr = d3d12_s3d_create_upload_buf(dev, kVerts, sizeof(kVerts), out_vb);
    if (FAILED(hr)) return hr;
    hr = d3d12_s3d_create_upload_buf(dev, idx, sizeof(idx), out_ib);
    if (FAILED(hr)) {
        ID3D12Resource_Release(*out_vb);
        *out_vb = NULL;
        return hr;
    }
    out_vbv->BufferLocation = ID3D12Resource_GetGPUVirtualAddress(*out_vb);
    out_vbv->SizeInBytes    = (UINT)sizeof(kVerts);
    out_vbv->StrideInBytes  = (UINT)sizeof(d3d12_s3d_vertex_t);
    out_ibv->BufferLocation = ID3D12Resource_GetGPUVirtualAddress(*out_ib);
    out_ibv->SizeInBytes    = (UINT)sizeof(idx);
    out_ibv->Format         = DXGI_FORMAT_R16_UINT;
    return S_OK;
}

static void win_d3d12_wait_idle(win_d3d12_state_t *d) {
    if (!d || !d->queue || !d->fence) return;
    d->fence_val++;
    if (SUCCEEDED(ID3D12CommandQueue_Signal(d->queue, d->fence, d->fence_val))) {
        (void)ID3D12Fence_SetEventOnCompletion(d->fence, d->fence_val, NULL);
    }
}

static void win_d3d12_release_backbuffers(win_d3d12_state_t *d) {
    for (uint32_t i = 0u; i < WIN_SWAP_BUFS; i++) {
        if (d->backbuffers[i]) {
            ID3D12Resource_Release(d->backbuffers[i]);
            d->backbuffers[i] = NULL;
        }
    }
}

static int win_d3d12_acquire_targets(win_d3d12_state_t *d, uint32_t w, uint32_t h) {
    UINT inc = ID3D12Device_GetDescriptorHandleIncrementSize(d->dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE base =
        ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(d->rtv_heap);
    for (uint32_t i = 0u; i < WIN_SWAP_BUFS; i++) {
        int rc = d->vkd3d->swapchain_get_backbuffer(
            d->vkd3d->ctx, d->swapchain, i, &IID_ID3D12Resource, (void **)&d->backbuffers[i]);
        if (rc != P_VKD3D_OK || !d->backbuffers[i]) {
            fprintf(stderr, "[FAIL] swapchain_get_backbuffer(%u) rc=%d\n", i, rc);
            win_d3d12_release_backbuffers(d);
            return -1;
        }
        d->rtvs[i].ptr = base.ptr + (SIZE_T)i * (SIZE_T)inc;
        ID3D12Device_CreateRenderTargetView(d->dev, d->backbuffers[i], NULL, d->rtvs[i]);
    }
    if (FAILED(d3d12_s3d_create_depth_tex(d->dev, w, h, &d->dsv_tex)) || !d->dsv_tex) {
        fprintf(stderr, "[FAIL] d3d12_s3d_create_depth_tex(%ux%u) failed\n", w, h);
        win_d3d12_release_backbuffers(d);
        return -1;
    }
    d->dsv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(d->dsv_heap);
    ID3D12Device_CreateDepthStencilView(d->dev, d->dsv_tex, NULL, d->dsv);
    return 0;
}

static int win_d3d12_resize(win_d3d12_state_t *d, uint32_t new_w, uint32_t new_h) {
    if (!d || !d->swapchain || new_w == 0u || new_h == 0u) return -1;
    win_d3d12_wait_idle(d);
    if (d->dsv_tex) { ID3D12Resource_Release(d->dsv_tex); d->dsv_tex = NULL; }
    win_d3d12_release_backbuffers(d);

    int rc = d->vkd3d->swapchain_resize(d->vkd3d->ctx, d->swapchain, new_w, new_h, 0u, 0u);
    if (rc != P_VKD3D_OK) {
        fprintf(stderr, "[FAIL] swapchain_resize(%ux%u) rc=%d\n", new_w, new_h, rc);
        return -1;
    }
    if (win_d3d12_acquire_targets(d, new_w, new_h) != 0) return -1;
    d->swap_w = new_w;
    d->swap_h = new_h;
    return 0;
}

static void win_d3d12_destroy(win_d3d12_state_t *d) {
    if (!d) return;
    win_d3d12_wait_idle(d);
    if (d->cb_buf && d->cb_mapped) {
        ID3D12Resource_Unmap(d->cb_buf, 0u, NULL);
        d->cb_mapped = NULL;
    }
    if (d->cb_buf)     ID3D12Resource_Release(d->cb_buf);
    if (d->tex_upload) ID3D12Resource_Release(d->tex_upload);
    if (d->tex)        ID3D12Resource_Release(d->tex);
    if (d->cube_ib)    ID3D12Resource_Release(d->cube_ib);
    if (d->cube_vb)    ID3D12Resource_Release(d->cube_vb);
    if (d->dsv_tex)    ID3D12Resource_Release(d->dsv_tex);
    d3d12_s3d_pipelines_destroy(&d->pipes);
    win_d3d12_release_backbuffers(d);
    if (d->swapchain && d->vkd3d) {
        d->vkd3d->destroy_swapchain(d->vkd3d->ctx, d->swapchain);
        d->swapchain = NULL;
    }
    if (d->smp_heap) ID3D12DescriptorHeap_Release(d->smp_heap);
    if (d->srv_heap) ID3D12DescriptorHeap_Release(d->srv_heap);
    if (d->dsv_heap) ID3D12DescriptorHeap_Release(d->dsv_heap);
    if (d->rtv_heap) ID3D12DescriptorHeap_Release(d->rtv_heap);
    if (d->fence)    ID3D12Fence_Release(d->fence);
    if (d->cl)       ID3D12GraphicsCommandList_Release(d->cl);
    for (uint32_t i = 0u; i < WIN_SWAP_BUFS; i++) {
        if (d->allocs[i]) ID3D12CommandAllocator_Release(d->allocs[i]);
    }
    if (d->queue)    ID3D12CommandQueue_Release(d->queue);
    if (d->dev)      ID3D12Device_Release(d->dev);
    (void)bs_mem_zero(NULL, d, sizeof(*d));
}

static int win_d3d12_init(win_d3d12_state_t *d, p_vkd3d_service_v1_t *vkd3d,
                          uint32_t init_w, uint32_t init_h) {
    (void)bs_mem_zero(NULL, d, sizeof(*d));
    d->vkd3d = vkd3d;

    p_vkd3d_d3d12_desc_t ddesc;
    (void)bs_mem_zero(NULL, &ddesc, sizeof(ddesc));
    ddesc.size              = (uint32_t)sizeof(ddesc);
    ddesc.min_feature_level = (uint32_t)D3D_FEATURE_LEVEL_11_0;
    int rc = vkd3d->create_d3d12_device(vkd3d->ctx, &ddesc, &IID_ID3D12Device, (void **)&d->dev);
    if (rc != P_VKD3D_OK || !d->dev) {
        fprintf(stderr, "[FAIL] create_d3d12_device rc=%d\n", rc);
        goto fail;
    }

    D3D12_COMMAND_QUEUE_DESC qd;
    (void)bs_mem_zero(NULL, &qd, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(ID3D12Device_CreateCommandQueue(
            d->dev, &qd, &IID_ID3D12CommandQueue, (void **)&d->queue))) goto fail;

    for (uint32_t i = 0u; i < WIN_SWAP_BUFS; i++) {
        if (FAILED(ID3D12Device_CreateCommandAllocator(
                d->dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                &IID_ID3D12CommandAllocator, (void **)&d->allocs[i]))) goto fail;
    }
    if (FAILED(ID3D12Device_CreateCommandList(
            d->dev, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, d->allocs[0], NULL,
            &IID_ID3D12GraphicsCommandList, (void **)&d->cl))) goto fail;
    if (FAILED(ID3D12Device_CreateFence(
            d->dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&d->fence))) goto fail;

    d3d12_s3d_serialize_rs_fn_t ser_rs = (d3d12_s3d_serialize_rs_fn_t)
        vkd3d->get_proc_addr(vkd3d->ctx, "D3D12SerializeRootSignature");
    if (!ser_rs || FAILED(d3d12_s3d_pipelines_create(
                       d->dev, ser_rs, DXGI_FORMAT_B8G8R8A8_UNORM,
                       DXGI_FORMAT_D32_FLOAT, &d->pipes))) goto fail;

    if (FAILED(create_cube_geometry(d->dev, &d->cube_vb, &d->cube_ib, &d->vbv, &d->ibv))) goto fail;
    if (FAILED(create_checker_texture(d->dev, d->cl, &d->tex, &d->tex_upload))) goto fail;
    if (FAILED(ID3D12GraphicsCommandList_Close(d->cl))) goto fail;

    ID3D12CommandList *init_lists[1] = { (ID3D12CommandList *)d->cl };
    ID3D12CommandQueue_ExecuteCommandLists(d->queue, 1u, init_lists);
    win_d3d12_wait_idle(d);

    D3D12_DESCRIPTOR_HEAP_DESC hd;
    (void)bs_mem_zero(NULL, &hd, sizeof(hd));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = WIN_SWAP_BUFS;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(d->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&d->rtv_heap))) goto fail;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors = 1u;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(d->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&d->dsv_heap))) goto fail;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = WIN_SWAP_BUFS * 2u;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(d->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&d->srv_heap))) goto fail;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; hd.NumDescriptors = 1u;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(d->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&d->smp_heap))) goto fail;

    if (FAILED(d3d12_s3d_create_upload_buf(
            d->dev, NULL, (UINT64)WIN_SWAP_BUFS * (UINT64)sizeof(d3d12_s3d_cb_t), &d->cb_buf))) goto fail;
    D3D12_RANGE empty = { 0u, 0u };
    if (FAILED(ID3D12Resource_Map(d->cb_buf, 0u, &empty, (void **)&d->cb_mapped)) || !d->cb_mapped) goto fail;

    d->srv_inc = ID3D12Device_GetDescriptorHandleIncrementSize(d->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu0 = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(d->srv_heap);
    D3D12_GPU_VIRTUAL_ADDRESS cb_gpu = ID3D12Resource_GetGPUVirtualAddress(d->cb_buf);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvd;
    (void)bs_mem_zero(NULL, &srvd, sizeof(srvd));
    srvd.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvd.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvd.Texture2D.MipLevels     = 1u;

    for (uint32_t i = 0u; i < WIN_SWAP_BUFS; i++) {
        D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd;
        cbvd.BufferLocation = cb_gpu + (UINT64)i * (UINT64)sizeof(d3d12_s3d_cb_t);
        cbvd.SizeInBytes    = (UINT)sizeof(d3d12_s3d_cb_t);
        D3D12_CPU_DESCRIPTOR_HANDLE c_cb = { srv_cpu0.ptr + (SIZE_T)(i * 2u) * (SIZE_T)d->srv_inc };
        D3D12_CPU_DESCRIPTOR_HANDLE c_tx = { srv_cpu0.ptr + (SIZE_T)(i * 2u + 1u) * (SIZE_T)d->srv_inc };
        ID3D12Device_CreateConstantBufferView(d->dev, &cbvd, c_cb);
        ID3D12Device_CreateShaderResourceView(d->dev, d->tex, &srvd, c_tx);
    }

    D3D12_SAMPLER_DESC smpd;
    (void)bs_mem_zero(NULL, &smpd, sizeof(smpd));
    smpd.Filter         = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    smpd.AddressU       = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    smpd.AddressV       = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    smpd.AddressW       = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    smpd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    smpd.MaxLOD         = 3.402823466e+38f;
    ID3D12Device_CreateSampler(
        d->dev, &smpd, ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(d->smp_heap));

    p_vkd3d_swapchain_desc_t scd;
    (void)bs_mem_zero(NULL, &scd, sizeof(scd));
    scd.size          = (uint32_t)sizeof(scd);
    scd.width         = init_w;
    scd.height        = init_h;
    scd.buffer_count  = WIN_SWAP_BUFS;
    scd.dxgi_format   = (uint32_t)DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.command_queue = d->queue;
    rc = vkd3d->create_swapchain(vkd3d->ctx, &scd, &d->swapchain);
    if (rc != P_VKD3D_OK || !d->swapchain) {
        fprintf(stderr, "[FAIL] create_swapchain(%ux%u) rc=%d\n", init_w, init_h, rc);
        goto fail;
    }
    if (win_d3d12_acquire_targets(d, init_w, init_h) != 0) goto fail;
    d->swap_w = init_w;
    d->swap_h = init_h;
    return 0;

fail:
    fprintf(stderr, "[FAIL] D3D12 3D window resource initialization failed\n");
    win_d3d12_destroy(d);
    return -1;
}

static void on_host_post_event(void *user_ctx, uint32_t event_kind,
                               const void *body, uint32_t len, int dispatch_rc) {
    (void)dispatch_rc;
    win_app_t *app = (win_app_t *)user_ctx;
    if (!app || !body) return;
    if (event_kind == BS_FORGE_EVENT_WINDOW && len >= (uint32_t)sizeof(bs_window_event_t)) {
        const bs_window_event_t *we = (const bs_window_event_t *)body;
        if (we->event_type == BS_WINDOW_EVENT_RESIZE && we->w > 0u && we->h > 0u) {
            bs_lock_lock(&app->lock);
            app->pending_w      = we->w;
            app->pending_h      = we->h;
            app->resize_pending = 1u;
            bs_lock_unlock(&app->lock);
        }
    } else if (event_kind == BS_FORGE_EVENT_INPUT && len >= (uint32_t)sizeof(bs_input_event_t)) {
        const bs_input_event_t *ie = (const bs_input_event_t *)body;
        if (ie->event_type == BS_INPUT_EVENT_KEYDOWN && ie->code == WIN_KEY_ESCAPE && app->host) {
            bs_host_request_quit(app->host);
        }
    }
}

static int win_tick(bs_host_t *host, void *user_ctx, uint64_t frame_idx, double dt_sec) {
    (void)host;
    (void)dt_sec;
    win_app_t *app = (win_app_t *)user_ctx;
    win_d3d12_state_t *d = &app->d12;

    uint32_t want_w = 0u, want_h = 0u, do_resize = 0u;
    bs_lock_lock(&app->lock);
    if (app->resize_pending) {
        want_w              = app->pending_w;
        want_h              = app->pending_h;
        app->resize_pending = 0u;
        do_resize           = 1u;
    }
    bs_lock_unlock(&app->lock);
    if (do_resize && (want_w != d->swap_w || want_h != d->swap_h)) {
        if (win_d3d12_resize(d, want_w, want_h) != 0) return -1;
    }

    uint32_t idx = d->vkd3d->swapchain_get_current_index(d->vkd3d->ctx, d->swapchain);
    if (idx >= WIN_SWAP_BUFS) return -1;

    uint64_t need_val = d->frame_fence_vals[idx];
    if (need_val > 0ull && ID3D12Fence_GetCompletedValue(d->fence) < need_val) {
        if (FAILED(ID3D12Fence_SetEventOnCompletion(d->fence, need_val, NULL))) return -1;
    }

    float t      = (float)frame_idx * 0.02f;
    float aspect = (d->swap_h > 0u) ? ((float)d->swap_w / (float)d->swap_h) : 1.0f;
    d3d12_s3d_cb_t *cb = &d->cb_mapped[idx];
    mat4_build_cube_mvp(cb->mvp, t * 0.7f, t * 1.15f, aspect);
    cb->tint[0] = 1.0f; cb->tint[1] = 1.0f; cb->tint[2] = 1.0f; cb->tint[3] = 1.0f;
    cb->use_tex = 1.0f;

    if (FAILED(ID3D12CommandAllocator_Reset(d->allocs[idx]))) return -1;
    if (FAILED(ID3D12GraphicsCommandList_Reset(d->cl, d->allocs[idx], d->pipes.pso_depth))) return -1;

    D3D12_RESOURCE_BARRIER bar;
    (void)bs_mem_zero(NULL, &bar, sizeof(bar));
    bar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bar.Transition.pResource   = d->backbuffers[idx];
    bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12GraphicsCommandList_ResourceBarrier(d->cl, 1u, &bar);

    const float clear_rgba[4] = {
        0.05f + 0.02f * sinf(t),
        0.08f + 0.03f * sinf(t + 2.094f),
        0.15f + 0.05f * sinf(t + 4.188f),
        1.00f,
    };
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, (float)d->swap_w, (float)d->swap_h, 0.0f, 1.0f };
    D3D12_RECT sc     = { 0, 0, (LONG)d->swap_w, (LONG)d->swap_h };
    ID3D12DescriptorHeap *heaps[2] = { d->srv_heap, d->smp_heap };
    D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu =
        ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(d->srv_heap);
    srv_gpu.ptr += (UINT64)(idx * 2u) * (UINT64)d->srv_inc;
    D3D12_GPU_DESCRIPTOR_HANDLE smp_gpu =
        ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(d->smp_heap);

    ID3D12GraphicsCommandList_OMSetRenderTargets(d->cl, 1u, &d->rtvs[idx], FALSE, &d->dsv);
    ID3D12GraphicsCommandList_ClearRenderTargetView(d->cl, d->rtvs[idx], clear_rgba, 0u, NULL);
    ID3D12GraphicsCommandList_ClearDepthStencilView(d->cl, d->dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, NULL);
    ID3D12GraphicsCommandList_RSSetViewports(d->cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(d->cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(d->cl, 2u, heaps);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(d->cl, d->pipes.rs);
    ID3D12GraphicsCommandList_SetPipelineState(d->cl, d->pipes.pso_depth);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(d->cl, 0u, srv_gpu);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(d->cl, 1u, smp_gpu);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(d->cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_IASetVertexBuffers(d->cl, 0u, 1u, &d->vbv);
    ID3D12GraphicsCommandList_IASetIndexBuffer(d->cl, &d->ibv);
    ID3D12GraphicsCommandList_DrawIndexedInstanced(d->cl, 36u, 1u, 0u, 0, 0u);

    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    ID3D12GraphicsCommandList_ResourceBarrier(d->cl, 1u, &bar);
    if (FAILED(ID3D12GraphicsCommandList_Close(d->cl))) return -1;

    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)d->cl };
    ID3D12CommandQueue_ExecuteCommandLists(d->queue, 1u, lists);

    int prc = d->vkd3d->swapchain_present(d->vkd3d->ctx, d->swapchain, 1u, 0u);
    if (prc != P_VKD3D_OK) {
        fprintf(stderr, "[FAIL] swapchain_present rc=%d\n", prc);
        return -1;
    }

    d->fence_val++;
    if (FAILED(ID3D12CommandQueue_Signal(d->queue, d->fence, d->fence_val))) return -1;
    d->frame_fence_vals[idx] = d->fence_val;
    app->frames_presented++;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3 || !argv[1] || !argv[2]) {
        fprintf(stderr,
                "Usage: %s <vkd3d.patron> <vk.patron> [--runtime-dir DIR] "
                "[--frames N] [--width W] [--height H]\n",
                argv[0]);
        return 2;
    }
    const char *vkd3d_path = argv[1];
    const char *vk_path    = argv[2];
    const char *native_dir = NULL;
    uint64_t max_frames    = 0ull;
    uint32_t width         = 1280u;
    uint32_t height        = 720u;

    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--runtime-dir") == 0 && i + 1 < argc) {
            native_dir = argv[++i];
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            max_frames = strtoull(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            width = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            height = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
    }

    win_app_t app;
    (void)bs_mem_zero(NULL, &app, sizeof(app));
    app.lock = (bs_lock_t)BS_LOCK_INIT;

    bs_host_create_info_t hci;
    (void)bs_mem_zero(NULL, &hci, sizeof(hci));
    hci.size           = (uint32_t)sizeof(hci);
    hci.abi_version    = BS_HOST_ABI_VERSION;
    hci.width          = width;
    hci.height         = height;
    hci.window_mode    = BS_HOST_WINDOW_FULL;
    hci.window_title   = "Blacksmith D3D12 Patron — 3D Textured Cube (VKD3D-Proton 3.2)";
    hci.renderer_tag   = "D3D12->VKD3D->VK->MTL4";
    hci.async_workers  = 2u;
    hci.on_post_event  = on_host_post_event;
    hci.event_user_ctx = &app;

    app.host = bs_host_create(&hci);
    if (!app.host) {
        fprintf(stderr, "[FAIL] bs_host_create(BS_HOST_WINDOW_FULL) failed\n");
        return 1;
    }

    int rc = 1;
    if (bs_host_load_plugin(app.host, vk_path, NULL) != BS_FORGE_OK) {
        fprintf(stderr, "[FAIL] bs_host_load_plugin(%s) failed\n", vk_path);
        goto cleanup;
    }
    if (bs_host_load_plugin(app.host, vkd3d_path, NULL) != BS_FORGE_OK) {
        fprintf(stderr, "[FAIL] bs_host_load_plugin(%s) failed\n", vkd3d_path);
        goto cleanup;
    }

    bs_cap_info_v1_t cap;
    (void)bs_mem_zero(NULL, &cap, sizeof(cap));
    if (bs_host_resolve_capability(app.host, BS_CAP_DOMAIN_DRIVER, P_VKD3D_CAP_D3D12, &cap) != BS_FORGE_OK) {
        fprintf(stderr, "[FAIL] driver.d3d12 capability not resolved\n");
        goto cleanup;
    }
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(app.host, P_VKD3D_SERVICE_NAME);
    if (!vkd3d || cap.service_ptr != vkd3d) {
        fprintf(stderr, "[FAIL] vkd3d.v1 service mismatch\n");
        goto cleanup;
    }
    if (native_dir && vkd3d->set_runtime_dir(vkd3d->ctx, native_dir) != P_VKD3D_OK) {
        fprintf(stderr, "[FAIL] set_runtime_dir(%s) failed\n", native_dir);
        goto cleanup;
    }

    if (win_d3d12_init(&app.d12, vkd3d, width, height) != 0) goto cleanup;

    p_vkd3d_status_t st;
    (void)vkd3d->get_status(vkd3d->ctx, &st);

    bs_core_t *core = bs_host_get_core(app.host);
    bs_core_stats_t cs0, cs1;
    (void)bs_mem_zero(NULL, &cs0, sizeof(cs0));
    (void)bs_mem_zero(NULL, &cs1, sizeof(cs1));
    bs_core_get_stats(core, &cs0);

    printf("[INFO] Blacksmith D3D12 3D Cube window open (%ux%u, provider=%s, vk=0x%x, dev=%s)\n",
           app.d12.swap_w, app.d12.swap_h, cap.provider_name, st.vk_api_version, st.vk_device_name);
    if (max_frames == 0ull) {
        printf("[INFO] Interactive mode: close window or press Esc to exit (Ctrl+Cmd+H toggles HUD)\n");
    }
    fflush(stdout);

    bs_host_run_desc_t rdesc = { win_tick, &app, max_frames };
    int run_rc = bs_host_run(app.host, &rdesc);
    win_d3d12_wait_idle(&app.d12);

    bs_core_flush_contracts(core);
    bs_core_get_stats(core, &cs1);
    const uint64_t real_faults =
        cs1.contract_stale_res + cs1.contract_oob_bind + cs1.contract_argbuf_bad +
        cs1.contract_drops + cs1.contract_manifest_mismatch +
        cs1.contract_unbound_slots + cs1.contract_leaks;
    const uint64_t non_lag =
        (cs1.contract_violations >= cs1.contract_station_lag)
            ? (cs1.contract_violations - cs1.contract_station_lag)
            : cs1.contract_violations;
    const uint64_t commits = cs1.frames_committed - cs0.frames_committed;

    if (run_rc == BS_FORGE_OK &&
        (max_frames == 0ull ? (app.frames_presented >= 1ull) : (app.frames_presented >= max_frames)) &&
        commits >= app.frames_presented && real_faults == 0ull && non_lag == 0ull) {
        printf("[PASS] P_VKD3D_WINDOW: D3D12 3D Cube presented=%llu commits=%llu faults=0 swap=%ux%u\n",
               (unsigned long long)app.frames_presented, (unsigned long long)commits,
               app.d12.swap_w, app.d12.swap_h);
        rc = 0;
    } else {
        fprintf(stderr, "[FAIL] P_VKD3D_WINDOW: run_rc=%d presented=%llu commits=%llu faults=%llu/%llu\n",
                run_rc, (unsigned long long)app.frames_presented, (unsigned long long)commits,
                (unsigned long long)real_faults, (unsigned long long)non_lag);
    }

cleanup:
    win_d3d12_destroy(&app.d12);
    bs_host_destroy(app.host);
    return rc;
}

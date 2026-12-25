/*
 * vkd3d.patron/tests/win32/test_d3d12_headless.c
 * Real x64 Windows PE DX12 console executable exercising vkd3d.patron's
 * bundled ARM64EC/x64 d3d12.dll through Wine + bs_forge_ingress -> vkd3d.patron
 * -> vk.patron -> Blacksmith Metal 4.
 */
#define INITGUID
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define CONST_VTABLE
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <initguid.h>
#include <d3d12.h>

#include "p_vkd3d_rpc_pod.h"

#include "d3d12_compute_cs_dxil.h"
#include "d3d12_tri_ps_dxil.h"
#include "d3d12_tri_vs_dxil.h"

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
            fflush(stdout);                                                    \
        } else {                                                               \
            fprintf(stderr, "[FAIL] ");                                        \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            fflush(stderr);                                                    \
            g_fails++;                                                         \
        }                                                                      \
    } while (0)

typedef int32_t (*pfn_vkd3d_get_info_t)(void *info, uint32_t info_cap);

static ID3D12Resource *make_buf(ID3D12Device *dev, D3D12_HEAP_TYPE ht, UINT64 bytes,
                                D3D12_RESOURCE_STATES st, D3D12_RESOURCE_FLAGS flags) {
    D3D12_HEAP_PROPERTIES hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = ht;
    D3D12_RESOURCE_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width            = bytes;
    rd.Height           = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels        = 1u;
    rd.Format           = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags            = flags;
    ID3D12Resource *res = NULL;
    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, st, NULL, &IID_ID3D12Resource, (void **)&res);
    return SUCCEEDED(hr) ? res : NULL;
}

static int exec_and_wait(ID3D12CommandQueue *q, ID3D12GraphicsCommandList *cl,
                         ID3D12Fence *fence, HANDLE ev, UINT64 *fval) {
    ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
    ID3D12CommandQueue_ExecuteCommandLists(q, 1u, lists);
    (*fval)++;
    if (FAILED(ID3D12CommandQueue_Signal(q, fence, *fval))) return -1;
    if (ID3D12Fence_GetCompletedValue(fence) < *fval) {
        if (FAILED(ID3D12Fence_SetEventOnCompletion(fence, *fval, ev))) return -1;
        if (WaitForSingleObject(ev, 10000u) != WAIT_OBJECT_0) return -1;
    }
    return 0;
}

typedef struct w6c_spin_ctx {
    volatile LONG *ready;
    volatile LONG *stop;
} w6c_spin_ctx_t;

static DWORD WINAPI w6c_spin_worker(LPVOID arg) {
    w6c_spin_ctx_t *c = (w6c_spin_ctx_t *)arg;
    InterlockedIncrement(c->ready);
    volatile uint64_t x = 1ull;
    while (!InterlockedCompareExchange(c->stop, 0, 0)) {
        x = x * 6364136223846793005ull + 1ull;
    }
    return (DWORD)x;
}

static int run_w6c_warm_pool_rounds(ID3D12Device *dev, UINT n_blk, UINT n_fst, UINT rounds) {
    for (UINT r = 0u; r < rounds; r++) {
        Sleep(20u);
        ID3D12Fence *af_blk = NULL, *af_fst = NULL;
        (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&af_blk);
        (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&af_fst);
        HANDLE ev_blk[16], ev_fst[4], spinners[16];
        volatile LONG ready = 0, stop = 0;
        w6c_spin_ctx_t sctx = { &ready, &stop };
        int ok = (af_blk && af_fst);
        for (UINT i = 0u; i < n_blk; i++) { ev_blk[i] = CreateEventA(NULL, TRUE, FALSE, NULL); if (!ev_blk[i]) ok = 0; }
        for (UINT i = 0u; i < n_fst; i++) { ev_fst[i] = CreateEventA(NULL, TRUE, FALSE, NULL); if (!ev_fst[i]) ok = 0; }
        for (UINT i = 0u; i < 16u; i++) spinners[i] = ok ? CreateThread(NULL, 0u, w6c_spin_worker, &sctx, 0u, NULL) : NULL;
        for (UINT i = 0u; i < 16u; i++) if (!spinners[i]) ok = 0;
        if (ok) {
            for (DWORD s = 0u; InterlockedCompareExchange(&ready, 0, 0) < 16 && s < 50000u; s++) SwitchToThread();
            (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
            for (UINT i = 0u; i < n_blk; i++) if (FAILED(ID3D12Fence_SetEventOnCompletion(af_blk, 1ull, ev_blk[i]))) ok = 0;
            for (UINT i = 0u; i < n_fst; i++) if (FAILED(ID3D12Fence_SetEventOnCompletion(af_fst, 1ull, ev_fst[i]))) ok = 0;
            (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        }
        InterlockedExchange(&stop, 1);
        for (UINT i = 0u; i < 16u; i++) { if (spinners[i]) { (void)WaitForSingleObject(spinners[i], 5000u); CloseHandle(spinners[i]); } }
        if (ok) {
            (void)ID3D12Fence_Signal(af_fst, 1ull);
            if (WaitForMultipleObjects(n_fst, ev_fst, TRUE, 1000u) != WAIT_OBJECT_0) ok = 0;
        }
        if (af_blk) (void)ID3D12Fence_Signal(af_blk, 1ull);
        if (af_fst) (void)ID3D12Fence_Signal(af_fst, 1ull);
        if (ok && WaitForMultipleObjects(n_blk, ev_blk, TRUE, 5000u) != WAIT_OBJECT_0) ok = 0;
        for (UINT i = 0u; i < n_blk; i++) if (ev_blk[i]) CloseHandle(ev_blk[i]);
        for (UINT i = 0u; i < n_fst; i++) if (ev_fst[i]) CloseHandle(ev_fst[i]);
        if (af_fst) ID3D12Fence_Release(af_fst);
        if (af_blk) ID3D12Fence_Release(af_blk);
        if (!ok) return 0;
    }
    return 1;
}

static void run_w6d_barrier_flush_test(ID3D12Device *dev, ID3D12CommandQueue *q,
                                       ID3D12CommandAllocator *al, ID3D12Fence *fence,
                                       HANDLE ev, UINT64 *fval,
                                       ID3D12Resource *wbi_buf, ID3D12Resource *wbi_rb) {
    uint32_t got[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
    D3D12_RANGE r0 = { 0u, 0u }, wrr = { 0u, 256u };
    D3D12_GPU_VIRTUAL_ADDRESS va = wbi_buf ? ID3D12Resource_GetGPUVirtualAddress(wbi_buf) : 0ull;
    for (UINT sub = 0u; wbi_buf && wbi_rb && sub < 2u; sub++) {
        (void)ID3D12CommandAllocator_Reset(al);
        ID3D12GraphicsCommandList6 *cl_b = NULL;
        (void)ID3D12Device_CreateCommandList(dev, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, al, NULL,
                                             &IID_ID3D12GraphicsCommandList6, (void **)&cl_b);
        uint32_t *zp = NULL;
        if (SUCCEEDED(ID3D12Resource_Map(wbi_rb, 0u, &wrr, (void **)&zp)) && zp) {
            memset(zp, 0, 256u);
            ID3D12Resource_Unmap(wbi_rb, 0u, &wrr);
        }
        if (cl_b) {
            D3D12_RESOURCE_BARRIER bp;
            memset(&bp, 0, sizeof(bp));
            bp.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            bp.Transition.pResource   = wbi_buf;
            bp.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            bp.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            bp.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
            ID3D12GraphicsCommandList6_ResourceBarrier(cl_b, 1u, &bp);
            D3D12_WRITEBUFFERIMMEDIATE_PARAMETER p1 = { va, sub ? 0xCAFE2222u : 0xCAFE1111u };
            ID3D12GraphicsCommandList6_WriteBufferImmediate(cl_b, 1u, &p1, NULL);
            bp.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            bp.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
            ID3D12GraphicsCommandList6_ResourceBarrier(cl_b, 1u, &bp);
            ID3D12GraphicsCommandList6_CopyBufferRegion(cl_b, wbi_rb, 0ull, wbi_buf, 0ull, 256ull);
            D3D12_RESOURCE_BARRIER bt[2];
            memset(bt, 0, sizeof(bt));
            bt[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            bt[0].Flags = sub ? (D3D12_RESOURCE_BARRIER_FLAGS)0x80000000u : D3D12_RESOURCE_BARRIER_FLAG_NONE;
            bt[0].Transition.pResource   = wbi_buf;
            bt[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            bt[0].Transition.StateBefore = (D3D12_RESOURCE_STATES)0x00800000u;
            bt[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
            bt[1].Type = (D3D12_RESOURCE_BARRIER_TYPE)99;
            ID3D12GraphicsCommandList6_ResourceBarrier(cl_b, sub ? 1u : 2u, bt);
            (void)ID3D12GraphicsCommandList6_Reset(cl_b, al, NULL);
            /* Flush Batch 1 (containing failing Reset on open CL) before Batch 2 runs Close. */
            (void)ID3D12Fence_GetCompletedValue(fence);
            (void)ID3D12GraphicsCommandList6_Close(cl_b);
            (void)exec_and_wait(q, (ID3D12GraphicsCommandList *)cl_b, fence, ev, fval);
            ID3D12GraphicsCommandList6_Release(cl_b);
        }
        const uint32_t *rp = NULL;
        if (SUCCEEDED(ID3D12Resource_Map(wbi_rb, 0u, &wrr, (void **)&rp)) && rp) {
            got[sub] = rp[0];
            ID3D12Resource_Unmap(wbi_rb, 0u, &r0);
        }
    }
    CHECK(got[0] == 0u && got[1] == 0u,
          "W6d cl_barriers flushes immediately on trailing unknown Type & guest bit-31 (rb1=0x%x rb2=0x%x)",
          got[0], got[1]);
}

int main(void) {
    HMODULE h_d3d12 = LoadLibraryA("d3d12.dll");
    CHECK(h_d3d12 != NULL, "W0a LoadLibraryA(d3d12.dll) ok");
    if (!h_d3d12) return 1;

    PFN_D3D12_CREATE_DEVICE p_create_dev =
        (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(h_d3d12, "D3D12CreateDevice");
    PFN_D3D12_GET_DEBUG_INTERFACE p_get_dbg =
        (PFN_D3D12_GET_DEBUG_INTERFACE)(void *)GetProcAddress(h_d3d12, "D3D12GetDebugInterface");
    FARPROC p_ord101 = GetProcAddress(h_d3d12, (LPCSTR)(uintptr_t)101u);
    FARPROC p_ord102 = GetProcAddress(h_d3d12, (LPCSTR)(uintptr_t)102u);
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE p_ser_rs =
        (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)(void *)GetProcAddress(h_d3d12, "D3D12SerializeRootSignature");
    PFN_D3D12_SERIALIZE_VERSIONED_ROOT_SIGNATURE p_ser_vrs =
        (PFN_D3D12_SERIALIZE_VERSIONED_ROOT_SIGNATURE)(void *)GetProcAddress(
            h_d3d12, "D3D12SerializeVersionedRootSignature");
    pfn_vkd3d_get_info_t p_get_info =
        (pfn_vkd3d_get_info_t)(void *)GetProcAddress(h_d3d12, "Vkd3dRpcGetInfo");

    p_vkd3d_rpc_info_t info;
    memset(&info, 0, sizeof(info));
    int32_t ihr = p_get_info ? p_get_info(&info, (uint32_t)sizeof(info)) : -1;
    CHECK(p_create_dev != NULL && p_get_dbg != NULL &&
          (void *)p_ord101 == (void *)p_create_dev && (void *)p_ord102 == (void *)p_get_dbg &&
          p_ser_rs != NULL && p_ser_vrs != NULL &&
          p_get_info != NULL && ihr >= 0 && info.temper_present == 1u && info.gpu_family >= 7u,
          "W0b vkd3d.patron ARM64EC/x64 d3d12.dll live + ordinals @101/@102 exact (Temper '%s' Apple%u ram=%lluGB vk=0x%x)",
          info.chip_name, info.gpu_family, (unsigned long long)(info.unified_mem_bytes >> 30),
          info.vk_api_version);
    if (!p_create_dev) return 1;

    /* W1: D3D12CreateDevice + Feature/Footprint/AllocInfo queries */
    HRESULT probe_hr = p_create_dev(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, NULL);
    ID3D12Device *dev = NULL;
    HRESULT dev_hr = p_create_dev(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);

    D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS mq = {
        DXGI_FORMAT_B8G8R8A8_UNORM, 4u, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0u
    };
    HRESULT mq_hr = dev ? ID3D12Device_CheckFeatureSupport(
                              dev, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &mq, sizeof(mq))
                        : E_FAIL;
    UINT rtv_inc = dev ? ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV) : 0u;

    D3D12_RESOURCE_DESC td;
    memset(&td, 0, sizeof(td));
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = 128u; td.Height = 128u; td.DepthOrArraySize = 1u; td.MipLevels = 1u;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1u;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
    memset(&fp, 0, sizeof(fp));
    UINT num_rows = 0u;
    UINT64 row_sz = 0ull, tot_bytes = 0ull;
    D3D12_RESOURCE_ALLOCATION_INFO ai = { 0ull, 0ull };
    if (dev) {
        ID3D12Device_GetCopyableFootprints(dev, &td, 0u, 1u, 0ull, &fp, &num_rows, &row_sz, &tot_bytes);
        ai = ID3D12Device_GetResourceAllocationInfo(dev, 0u, 1u, &td);
    }
    CHECK(probe_hr == S_FALSE && SUCCEEDED(dev_hr) && dev != NULL &&
          SUCCEEDED(mq_hr) && mq.NumQualityLevels >= 1u && rtv_inc > 0u &&
          fp.Footprint.RowPitch >= 512u && num_rows == 128u && ai.SizeInBytes >= 65536ull,
          "W1 D3D12CreateDevice + CheckFeature(4xMSAA=%u) + Footprints(pitch=%u) + AllocInfo(%lluB) ok",
          mq.NumQualityLevels, fp.Footprint.RowPitch, (unsigned long long)ai.SizeInBytes);
    if (!dev) return 1;

    D3D12_COMMAND_QUEUE_DESC qd = { D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0u };
    ID3D12CommandQueue *q = NULL;
    ID3D12CommandAllocator *al = NULL;
    ID3D12GraphicsCommandList *cl = NULL;
    ID3D12Fence *fence = NULL;
    (void)ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q);
    (void)ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&al);
    (void)ID3D12Device_CreateCommandList(dev, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, al, NULL, &IID_ID3D12GraphicsCommandList, (void **)&cl);
    (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    UINT64 fval = 0ull;

    /* W2: Buffer Copy (UPLOAD -> DEFAULT -> READBACK) */
    const UINT kWords = 64u;
    const UINT64 kBytes = (UINT64)kWords * sizeof(uint32_t);
    ID3D12Resource *up = make_buf(dev, D3D12_HEAP_TYPE_UPLOAD,   kBytes, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE);
    ID3D12Resource *df = make_buf(dev, D3D12_HEAP_TYPE_DEFAULT,  kBytes, D3D12_RESOURCE_STATE_COPY_DEST,    D3D12_RESOURCE_FLAG_NONE);
    ID3D12Resource *rb = make_buf(dev, D3D12_HEAP_TYPE_READBACK, kBytes, D3D12_RESOURCE_STATE_COPY_DEST,    D3D12_RESOURCE_FLAG_NONE);

    D3D12_RANGE r0 = { 0u, 0u };
    uint32_t *up_p = NULL;
    if (up && SUCCEEDED(ID3D12Resource_Map(up, 0u, &r0, (void **)&up_p)) && up_p) {
        for (UINT i = 0u; i < kWords; i++) up_p[i] = 0xD3120000u + i * 31u;
        ID3D12Resource_Unmap(up, 0u, NULL);
    }
    ID3D12GraphicsCommandList_CopyBufferRegion(cl, df, 0ull, up, 0ull, kBytes);
    D3D12_RESOURCE_BARRIER bar;
    memset(&bar, 0, sizeof(bar));
    bar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bar.Transition.pResource   = df;
    bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);
    ID3D12GraphicsCommandList_CopyBufferRegion(cl, rb, 0ull, df, 0ull, kBytes);
    (void)ID3D12GraphicsCommandList_Close(cl);

    int w2rc = exec_and_wait(q, cl, fence, ev, &fval);
    D3D12_RANGE rr = { 0u, (SIZE_T)kBytes };
    const uint32_t *rb_p = NULL;
    UINT w2_ok = 0u;
    if (rb && SUCCEEDED(ID3D12Resource_Map(rb, 0u, &rr, (void **)&rb_p)) && rb_p) {
        for (UINT i = 0u; i < kWords; i++) {
            if (rb_p[i] == 0xD3120000u + i * 31u) w2_ok++;
        }
        ID3D12Resource_Unmap(rb, 0u, &r0);
    }
    CHECK(w2rc == 0 && w2_ok == kWords && ID3D12Fence_GetCompletedValue(fence) == fval,
          "W2 Win32 PE UPLOAD->DEFAULT->READBACK copy exact (%u/%u words, fence=%llu)",
          w2_ok, kWords, (unsigned long long)fval);
    if (rb) ID3D12Resource_Release(rb);
    if (df) ID3D12Resource_Release(df);
    if (up) ID3D12Resource_Release(up);

    /* W3: SM 6.0 DXIL Graphics Triangle */
    D3D12_ROOT_PARAMETER trp;
    memset(&trp, 0, sizeof(trp));
    trp.ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    trp.Constants.ShaderRegister = 0u;
    trp.Constants.RegisterSpace  = 0u;
    trp.Constants.Num32BitValues = 2u;
    trp.ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC trsd = { 1u, &trp, 0u, NULL, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
    ID3DBlob *rs_blob = NULL;
    ID3D12RootSignature *tri_rs = NULL;
    if (SUCCEEDED(p_ser_rs(&trsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &rs_blob, NULL)) && rs_blob) {
        (void)ID3D12Device_CreateRootSignature(
            dev, 0u, ID3D10Blob_GetBufferPointer(rs_blob), ID3D10Blob_GetBufferSize(rs_blob),
            &IID_ID3D12RootSignature, (void **)&tri_rs);
        ID3D10Blob_Release(rs_blob);
    }

    static const D3D12_INPUT_ELEMENT_DESC kElems[2] = {
        { "POSITION", 0u, DXGI_FORMAT_R32G32_FLOAT,       0u, 0u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u },
        { "COLOR",    0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u, 8u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u },
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC gpso;
    memset(&gpso, 0, sizeof(gpso));
    gpso.pRootSignature                = tri_rs;
    gpso.VS.pShaderBytecode            = g_d3d12_tri_vs_dxil;
    gpso.VS.BytecodeLength             = sizeof(g_d3d12_tri_vs_dxil);
    gpso.PS.pShaderBytecode            = g_d3d12_tri_ps_dxil;
    gpso.PS.BytecodeLength             = sizeof(g_d3d12_tri_ps_dxil);
    gpso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    gpso.SampleMask                    = 0xFFFFFFFFu;
    gpso.RasterizerState.FillMode      = D3D12_FILL_MODE_SOLID;
    gpso.RasterizerState.CullMode      = D3D12_CULL_MODE_BACK;
    gpso.RasterizerState.DepthClipEnable = TRUE;
    gpso.InputLayout.pInputElementDescs = kElems;
    gpso.InputLayout.NumElements       = 2u;
    gpso.PrimitiveTopologyType         = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    gpso.NumRenderTargets              = 1u;
    gpso.RTVFormats[0]                 = DXGI_FORMAT_B8G8R8A8_UNORM;
    gpso.SampleDesc.Count              = 1u;
    ID3D12PipelineState *tri_pso = NULL;
    (void)ID3D12Device_CreateGraphicsPipelineState(dev, &gpso, &IID_ID3D12PipelineState, (void **)&tri_pso);

    const UINT kW = 128u, kH = 128u, kPitch = kW * 4u;
    D3D12_HEAP_PROPERTIES hp_def;
    memset(&hp_def, 0, sizeof(hp_def));
    hp_def.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rtd = td;
    rtd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Resource *rt = NULL;
    (void)ID3D12Device_CreateCommittedResource(
        dev, &hp_def, D3D12_HEAP_FLAG_NONE, &rtd, D3D12_RESOURCE_STATE_RENDER_TARGET,
        NULL, &IID_ID3D12Resource, (void **)&rt);

    D3D12_DESCRIPTOR_HEAP_DESC dhd = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0u };
    ID3D12DescriptorHeap *rtv_heap = NULL;
    (void)ID3D12Device_CreateDescriptorHeap(dev, &dhd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_h = { 0u };
    if (rtv_heap) rtv_h = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    ID3D12Device_CreateRenderTargetView(dev, rt, NULL, rtv_h);

    static const float kVerts[18] = {
         0.00f,  0.65f, 1.00f, 0.15f, 0.15f, 1.00f,
         0.65f, -0.55f, 0.15f, 1.00f, 0.25f, 1.00f,
        -0.65f, -0.55f, 0.20f, 0.45f, 1.00f, 1.00f,
    };
    ID3D12Resource *vb = make_buf(dev, D3D12_HEAP_TYPE_UPLOAD, sizeof(kVerts), D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE);
    void *vb_p = NULL;
    if (vb && SUCCEEDED(ID3D12Resource_Map(vb, 0u, &r0, &vb_p)) && vb_p) {
        memcpy(vb_p, kVerts, sizeof(kVerts));
        ID3D12Resource_Unmap(vb, 0u, NULL);
    }
    ID3D12Resource *img_rb = make_buf(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)kPitch * kH, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);

    (void)ID3D12CommandAllocator_Reset(al);
    (void)ID3D12GraphicsCommandList_Reset(cl, al, tri_pso);
    ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtv_h, FALSE, NULL);
    const FLOAT clear_c[4] = { 0.05f, 0.08f, 0.16f, 1.0f };
    ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtv_h, clear_c, 0u, NULL);
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, (FLOAT)kW, (FLOAT)kH, 0.0f, 1.0f };
    D3D12_RECT sc = { 0, 0, (LONG)kW, (LONG)kH };
    ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, tri_rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, tri_pso);
    const FLOAT rconsts[2] = { 0.0f, 1.0f };
    ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(cl, 0u, 2u, rconsts, 0u);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VERTEX_BUFFER_VIEW vbv = { ID3D12Resource_GetGPUVirtualAddress(vb), sizeof(kVerts), 24u };
    ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &vbv);
    ID3D12GraphicsCommandList_DrawInstanced(cl, 3u, 1u, 0u, 0u);

    bar.Transition.pResource   = rt;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);

    D3D12_TEXTURE_COPY_LOCATION dloc, sloc;
    memset(&dloc, 0, sizeof(dloc));
    memset(&sloc, 0, sizeof(sloc));
    dloc.pResource                  = img_rb;
    dloc.Type                       = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dloc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_B8G8R8A8_UNORM;
    dloc.PlacedFootprint.Footprint.Width    = kW;
    dloc.PlacedFootprint.Footprint.Height   = kH;
    dloc.PlacedFootprint.Footprint.Depth    = 1u;
    dloc.PlacedFootprint.Footprint.RowPitch = kPitch;
    sloc.pResource = rt;
    sloc.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dloc, 0u, 0u, 0u, &sloc, NULL);
    (void)ID3D12GraphicsCommandList_Close(cl);

    int w3rc = exec_and_wait(q, cl, fence, ev, &fval);
    D3D12_RANGE irr = { 0u, (SIZE_T)kPitch * kH };
    const uint8_t *px = NULL;
    uint8_t bg[3] = { 0, 0, 0 }, ctr[3] = { 0, 0, 0 }, top[3] = { 0, 0, 0 };
    if (img_rb && SUCCEEDED(ID3D12Resource_Map(img_rb, 0u, &irr, (void **)&px)) && px) {
        const uint8_t *p0 = px + 4u * kPitch + 4u * 4u;
        const uint8_t *pc = px + 64u * kPitch + 64u * 4u;
        const uint8_t *pt = px + 26u * kPitch + 64u * 4u;
        bg[0] = p0[2]; bg[1] = p0[1]; bg[2] = p0[0];
        ctr[0] = pc[2]; ctr[1] = pc[1]; ctr[2] = pc[0];
        top[0] = pt[2]; top[1] = pt[1]; top[2] = pt[0];
        ID3D12Resource_Unmap(img_rb, 0u, &r0);
    }
    CHECK(tri_pso != NULL && w3rc == 0 && px != NULL &&
          bg[0] < 25u && bg[2] > 30u && ctr[0] > 100u && top[0] > 200u,
          "W3 Win32 PE DXIL triangle exact (bg=%u,%u,%u ctr=%u,%u,%u top=%u,%u,%u)",
          bg[0], bg[1], bg[2], ctr[0], ctr[1], ctr[2], top[0], top[1], top[2]);
    if (img_rb) ID3D12Resource_Release(img_rb);
    if (vb) ID3D12Resource_Release(vb);
    if (rtv_heap) ID3D12DescriptorHeap_Release(rtv_heap);
    if (rt) ID3D12Resource_Release(rt);
    if (tri_pso) ID3D12PipelineState_Release(tri_pso);
    if (tri_rs) ID3D12RootSignature_Release(tri_rs);

    /* W4: SM 6.0 DXIL Compute (Versioned Root Signature 1.1) */
    D3D12_ROOT_PARAMETER1 crp[3];
    memset(crp, 0, sizeof(crp));
    crp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    crp[0].Constants.Num32BitValues = 2u;
    crp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    crp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC vrs;
    memset(&vrs, 0, sizeof(vrs));
    vrs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    vrs.Desc_1_1.NumParameters = 3u;
    vrs.Desc_1_1.pParameters   = crp;
    ID3DBlob *crs_blob = NULL;
    ID3D12RootSignature *comp_rs = NULL;
    if (SUCCEEDED(p_ser_vrs(&vrs, &crs_blob, NULL)) && crs_blob) {
        (void)ID3D12Device_CreateRootSignature(
            dev, 0u, ID3D10Blob_GetBufferPointer(crs_blob), ID3D10Blob_GetBufferSize(crs_blob),
            &IID_ID3D12RootSignature, (void **)&comp_rs);
        ID3D10Blob_Release(crs_blob);
    }
    D3D12_COMPUTE_PIPELINE_STATE_DESC cpso;
    memset(&cpso, 0, sizeof(cpso));
    cpso.pRootSignature     = comp_rs;
    cpso.CS.pShaderBytecode = g_d3d12_compute_cs_dxil;
    cpso.CS.BytecodeLength  = sizeof(g_d3d12_compute_cs_dxil);
    ID3D12PipelineState *comp_pso = NULL;
    (void)ID3D12Device_CreateComputePipelineState(dev, &cpso, &IID_ID3D12PipelineState, (void **)&comp_pso);

    const UINT kN = 256u;
    const UINT64 kCBytes = (UINT64)kN * sizeof(uint32_t);
    ID3D12Resource *cin  = make_buf(dev, D3D12_HEAP_TYPE_UPLOAD,   kCBytes, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE);
    ID3D12Resource *cout = make_buf(dev, D3D12_HEAP_TYPE_DEFAULT,  kCBytes, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    ID3D12Resource *crb  = make_buf(dev, D3D12_HEAP_TYPE_READBACK, kCBytes, D3D12_RESOURCE_STATE_COPY_DEST,    D3D12_RESOURCE_FLAG_NONE);
    uint32_t *cin_p = NULL;
    if (cin && SUCCEEDED(ID3D12Resource_Map(cin, 0u, &r0, (void **)&cin_p)) && cin_p) {
        for (UINT i = 0u; i < kN; i++) cin_p[i] = i + 1u;
        ID3D12Resource_Unmap(cin, 0u, NULL);
    }

    (void)ID3D12CommandAllocator_Reset(al);
    (void)ID3D12GraphicsCommandList_Reset(cl, al, comp_pso);
    ID3D12GraphicsCommandList_SetComputeRootSignature(cl, comp_rs);
    ID3D12GraphicsCommandList_SetPipelineState(cl, comp_pso);
    const UINT cvals[2] = { 7u, 0x1000u };
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, 0u, 2u, cvals, 0u);
    ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(cl, 1u, ID3D12Resource_GetGPUVirtualAddress(cin));
    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(cl, 2u, ID3D12Resource_GetGPUVirtualAddress(cout));
    ID3D12GraphicsCommandList_Dispatch(cl, kN / 64u, 1u, 1u);

    D3D12_RESOURCE_BARRIER cbars[2];
    memset(cbars, 0, sizeof(cbars));
    cbars[0].Type                   = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    cbars[0].UAV.pResource          = cout;
    cbars[1].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    cbars[1].Transition.pResource   = cout;
    cbars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cbars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    cbars[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 2u, cbars);
    ID3D12GraphicsCommandList_CopyBufferRegion(cl, crb, 0ull, cout, 0ull, kCBytes);
    (void)ID3D12GraphicsCommandList_Close(cl);

    int w4rc = exec_and_wait(q, cl, fence, ev, &fval);
    D3D12_RANGE crr = { 0u, (SIZE_T)kCBytes };
    const uint32_t *crb_p = NULL;
    UINT w4_ok = 0u;
    if (crb && SUCCEEDED(ID3D12Resource_Map(crb, 0u, &crr, (void **)&crb_p)) && crb_p) {
        for (UINT i = 0u; i < kN; i++) {
            if (crb_p[i] == (i + 1u) * 7u + 0x1000u) w4_ok++;
        }
        ID3D12Resource_Unmap(crb, 0u, &r0);
    }
    CHECK(comp_pso != NULL && w4rc == 0 && w4_ok == kN,
          "W4 Win32 PE DXIL Compute + UAV barrier exact (%u/%u elems)", w4_ok, kN);

    /* W5: Modern D3D12 Parity (Agility SDK D3D12GetInterface, ID3D12Device6/8,
     * CreatePipelineState stream, CreateCommittedResource2, ID3D12Fence1,
     * CreateCommandList1 / ID3D12GraphicsCommandList6 BeginRenderPass + QueryHeap). */
    typedef HRESULT (WINAPI *pfn_d3d12_get_if_t)(REFCLSID, REFIID, void **);
    pfn_d3d12_get_if_t p_get_if =
        (pfn_d3d12_get_if_t)(void *)GetProcAddress(h_d3d12, "D3D12GetInterface");
    ID3D12SDKConfiguration1 *sdk_cfg = NULL;
    ID3D12DeviceFactory *dev_fac = NULL;
    ID3D12Device6 *dev6 = NULL;
    ID3D12Device8 *dev8 = NULL;
    HRESULT cfg_hr = p_get_if ? p_get_if(&CLSID_D3D12SDKConfiguration,
                                         &IID_ID3D12SDKConfiguration1, (void **)&sdk_cfg)
                              : E_FAIL;
    HRESULT ver_hr = sdk_cfg ? ID3D12SDKConfiguration1_SetSDKVersion(sdk_cfg, 614u, ".\\D3D12\\") : E_FAIL;
    HRESULT fac_hr = sdk_cfg ? ID3D12SDKConfiguration1_CreateDeviceFactory(
                                   sdk_cfg, 614u, ".\\D3D12\\", &IID_ID3D12DeviceFactory, (void **)&dev_fac)
                             : E_FAIL;
    HRESULT d6_hr  = dev_fac ? ID3D12DeviceFactory_CreateDevice(
                                   dev_fac, NULL, D3D_FEATURE_LEVEL_12_0, &IID_ID3D12Device6, (void **)&dev6)
                             : E_FAIL;
    HRESULT d8_hr  = dev6 ? ID3D12Device6_QueryInterface(dev6, &IID_ID3D12Device8, (void **)&dev8) : E_FAIL;

    static const D3D_FEATURE_LEVEL kReqFLs[3] = {
        D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1
    };
    D3D12_FEATURE_DATA_FEATURE_LEVELS fl_data = { 3u, kReqFLs, (D3D_FEATURE_LEVEL)0 };
    HRESULT fl_hr = dev8 ? ID3D12Device8_CheckFeatureSupport(
                               dev8, D3D12_FEATURE_FEATURE_LEVELS, &fl_data, sizeof(fl_data))
                         : E_FAIL;
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5;
    memset(&o5, 0, sizeof(o5));
    HRESULT o5_hr = dev8 ? ID3D12Device8_CheckFeatureSupport(
                               dev8, D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5))
                         : E_FAIL;
    UINT meta_cnt = 99u;
    HRESULT meta_hr = dev8 ? ID3D12Device8_EnumerateMetaCommands(dev8, &meta_cnt, NULL) : E_FAIL;
    WINBOOL bg_more = TRUE;
    HRESULT bg_hr = dev8 ? ID3D12Device8_SetBackgroundProcessingMode(
                               dev8, D3D12_BACKGROUND_PROCESSING_MODE_ALLOWED,
                               D3D12_MEASUREMENTS_ACTION_COMMIT_RESULTS, NULL, &bg_more)
                         : E_FAIL;
    CHECK(SUCCEEDED(cfg_hr) && SUCCEEDED(ver_hr) && SUCCEEDED(fac_hr) &&
          SUCCEEDED(d6_hr) && SUCCEEDED(d8_hr) && dev8 != NULL &&
          SUCCEEDED(fl_hr) && fl_data.MaxSupportedFeatureLevel >= D3D_FEATURE_LEVEL_11_0 &&
          SUCCEEDED(o5_hr) && o5.RaytracingTier == D3D12_RAYTRACING_TIER_NOT_SUPPORTED &&
          SUCCEEDED(meta_hr) && meta_cnt == 0u && SUCCEEDED(bg_hr) && bg_more == FALSE,
          "W5a Agility SDK D3D12GetInterface -> ID3D12Device6/8 + FeatureLevels(0x%x) + Options5(RT=%u) + Meta(%u) ok",
          (unsigned)fl_data.MaxSupportedFeatureLevel, (unsigned)o5.RaytracingTier, meta_cnt);

    /* W5b: CreatePipelineState (stream), CreateCommittedResource2/GetDesc1, ID3D12Fence1, QueryHeap */
    ID3D12Device8 *main_d8 = NULL;
    (void)ID3D12Device_QueryInterface(dev, &IID_ID3D12Device8, (void **)&main_d8);

    struct {
        struct {
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
            ID3D12RootSignature *rs;
        } rs_so;
        struct {
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
            D3D12_SHADER_BYTECODE cs;
        } cs_so;
    } cs_stream;
    memset(&cs_stream, 0, sizeof(cs_stream));
    cs_stream.rs_so.type              = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
    cs_stream.rs_so.rs                = comp_rs;
    cs_stream.cs_so.type              = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS;
    cs_stream.cs_so.cs.pShaderBytecode = g_d3d12_compute_cs_dxil;
    cs_stream.cs_so.cs.BytecodeLength  = sizeof(g_d3d12_compute_cs_dxil);
    D3D12_PIPELINE_STATE_STREAM_DESC sdesc = { sizeof(cs_stream), &cs_stream };
    ID3D12PipelineState *stream_pso = NULL;
    HRESULT spso_hr = main_d8 ? ID3D12Device8_CreatePipelineState(
                                    main_d8, &sdesc, &IID_ID3D12PipelineState, (void **)&stream_pso)
                              : E_FAIL;

    const UINT kW5 = 64u, kH5 = 64u, kPitch5 = 256u;
    D3D12_RESOURCE_DESC1 rd1;
    memset(&rd1, 0, sizeof(rd1));
    rd1.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd1.Width            = kW5;
    rd1.Height           = kH5;
    rd1.DepthOrArraySize = 1u;
    rd1.MipLevels        = 1u;
    rd1.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    rd1.SampleDesc.Count = 1u;
    rd1.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Resource2 *rp_rt = NULL;
    HRESULT r2_hr = main_d8 ? ID3D12Device8_CreateCommittedResource2(
                                  main_d8, &hp_def, D3D12_HEAP_FLAG_NONE, &rd1,
                                  D3D12_RESOURCE_STATE_RENDER_TARGET, NULL, NULL,
                                  &IID_ID3D12Resource2, (void **)&rp_rt)
                            : E_FAIL;
    D3D12_RESOURCE_DESC1 got_rd1;
    memset(&got_rd1, 0, sizeof(got_rd1));
    if (rp_rt) got_rd1 = ID3D12Resource2_GetDesc1(rp_rt);

    ID3D12Fence1 *f1 = NULL;
    HRESULT f1_hr = fence ? ID3D12Fence_QueryInterface(fence, &IID_ID3D12Fence1, (void **)&f1) : E_FAIL;
    D3D12_FENCE_FLAGS f1_flags = f1 ? ID3D12Fence1_GetCreationFlags(f1) : (D3D12_FENCE_FLAGS)0xFFu;

    D3D12_QUERY_HEAP_DESC qhd = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2u, 0u };
    ID3D12QueryHeap *qheap = NULL;
    HRESULT qh_hr = main_d8 ? ID3D12Device8_CreateQueryHeap(
                                  main_d8, &qhd, &IID_ID3D12QueryHeap, (void **)&qheap)
                            : E_FAIL;
    CHECK(SUCCEEDED(spso_hr) && stream_pso != NULL &&
          SUCCEEDED(r2_hr) && rp_rt != NULL && got_rd1.Width == kW5 && got_rd1.Height == kH5 &&
          SUCCEEDED(f1_hr) && f1_flags == D3D12_FENCE_FLAG_NONE &&
          SUCCEEDED(qh_hr) && qheap != NULL,
          "W5b CreatePipelineState(stream) + CreateCommittedResource2/GetDesc1(%llux%u) + Fence1 + QueryHeap ok",
          (unsigned long long)got_rd1.Width, got_rd1.Height);

    /* W5c: CreateCommandList1 (ID3D12GraphicsCommandList6) + BeginRenderPass/EndRenderPass + Timestamp Resolve */
    ID3D12GraphicsCommandList6 *cl6 = NULL;
    HRESULT cl6_hr = main_d8 ? ID3D12Device8_CreateCommandList1(
                                   main_d8, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                   D3D12_COMMAND_LIST_FLAG_NONE,
                                   &IID_ID3D12GraphicsCommandList6, (void **)&cl6)
                             : E_FAIL;
    D3D12_DESCRIPTOR_HEAP_DESC rp_dhd = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0u };
    ID3D12DescriptorHeap *rp_dh = NULL;
    (void)ID3D12Device_CreateDescriptorHeap(dev, &rp_dhd, &IID_ID3D12DescriptorHeap, (void **)&rp_dh);
    D3D12_CPU_DESCRIPTOR_HANDLE rp_rtv = { 0u };
    if (rp_dh && rp_rt) {
        rp_rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rp_dh);
        ID3D12Device_CreateRenderTargetView(dev, (ID3D12Resource *)rp_rt, NULL, rp_rtv);
    }
    ID3D12Resource *rp_rb = make_buf(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)kPitch5 * kH5,
                                     D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
    ID3D12Resource *ts_rb = make_buf(dev, D3D12_HEAP_TYPE_READBACK, 16ull,
                                     D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
    int w5rc = -1;
    uint8_t rp_px[3] = { 0, 0, 0 };
    if (cl6 && rp_rt && rp_dh && rp_rb && ts_rb && qheap) {
        (void)ID3D12CommandAllocator_Reset(al);
        (void)ID3D12GraphicsCommandList6_Reset(cl6, al, NULL);
        ID3D12GraphicsCommandList6_EndQuery(cl6, qheap, D3D12_QUERY_TYPE_TIMESTAMP, 0u);
        D3D12_RENDER_PASS_RENDER_TARGET_DESC rpd;
        memset(&rpd, 0, sizeof(rpd));
        rpd.cpuDescriptor        = rp_rtv;
        rpd.BeginningAccess.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
        rpd.BeginningAccess.Clear.ClearValue.Format   = DXGI_FORMAT_B8G8R8A8_UNORM;
        rpd.BeginningAccess.Clear.ClearValue.Color[0] = 0.10f;
        rpd.BeginningAccess.Clear.ClearValue.Color[1] = 0.90f;
        rpd.BeginningAccess.Clear.ClearValue.Color[2] = 0.20f;
        rpd.BeginningAccess.Clear.ClearValue.Color[3] = 1.00f;
        rpd.EndingAccess.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
        ID3D12GraphicsCommandList6_BeginRenderPass(cl6, 1u, &rpd, NULL, D3D12_RENDER_PASS_FLAG_NONE);
        ID3D12GraphicsCommandList6_OMSetDepthBounds(cl6, 0.0f, 1.0f);
        ID3D12GraphicsCommandList6_EndRenderPass(cl6);
        ID3D12GraphicsCommandList6_EndQuery(cl6, qheap, D3D12_QUERY_TYPE_TIMESTAMP, 1u);
        ID3D12GraphicsCommandList6_ResolveQueryData(cl6, qheap, D3D12_QUERY_TYPE_TIMESTAMP, 0u, 2u, ts_rb, 0ull);

        D3D12_RESOURCE_BARRIER rbar;
        memset(&rbar, 0, sizeof(rbar));
        rbar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        rbar.Transition.pResource   = (ID3D12Resource *)rp_rt;
        rbar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        rbar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        rbar.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
        ID3D12GraphicsCommandList6_ResourceBarrier(cl6, 1u, &rbar);

        D3D12_TEXTURE_COPY_LOCATION dloc5, sloc5;
        memset(&dloc5, 0, sizeof(dloc5));
        memset(&sloc5, 0, sizeof(sloc5));
        dloc5.pResource                          = rp_rb;
        dloc5.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dloc5.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_B8G8R8A8_UNORM;
        dloc5.PlacedFootprint.Footprint.Width    = kW5;
        dloc5.PlacedFootprint.Footprint.Height   = kH5;
        dloc5.PlacedFootprint.Footprint.Depth    = 1u;
        dloc5.PlacedFootprint.Footprint.RowPitch = kPitch5;
        sloc5.pResource = (ID3D12Resource *)rp_rt;
        sloc5.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        ID3D12GraphicsCommandList6_CopyTextureRegion(cl6, &dloc5, 0u, 0u, 0u, &sloc5, NULL);
        (void)ID3D12GraphicsCommandList6_Close(cl6);
        w5rc = exec_and_wait(q, (ID3D12GraphicsCommandList *)cl6, fence, ev, &fval);
        D3D12_RANGE rr5 = { 0u, (SIZE_T)kPitch5 * kH5 };
        const uint8_t *px5 = NULL;
        if (SUCCEEDED(ID3D12Resource_Map(rp_rb, 0u, &rr5, (void **)&px5)) && px5) {
            const uint8_t *p = px5 + 16u * kPitch5 + 16u * 4u;
            rp_px[0] = p[2]; rp_px[1] = p[1]; rp_px[2] = p[0];
            ID3D12Resource_Unmap(rp_rb, 0u, &r0);
        }
    }
    CHECK(SUCCEEDED(cl6_hr) && cl6 != NULL && w5rc == 0 &&
          rp_px[0] < 40u && rp_px[1] > 210u && rp_px[2] < 70u,
          "W5c CreateCommandList1(CL6) + BeginRenderPass(CLEAR) + EndRenderPass + QueryResolve exact (rgb=%u,%u,%u)",
          rp_px[0], rp_px[1], rp_px[2]);

    /* W6: Async SetEventOnCompletion (warm-pool 1-idle + 20-wait overflow + warm 16-idle)
     * + Multi-Fence ALL + WriteBufferImmediate + DiscardResource + CreateCBV + CopyDescriptorsSimple */
    {
        /* W6c-pre: warm pool with 1 idle worker first so back-to-back af_blk+af_fst tests 1-idle race */
        int w6c_1idle = 0;
        {
            ID3D12Fence *wf = NULL;
            (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&wf);
            HANDLE wev = CreateEventA(NULL, TRUE, FALSE, NULL);
            if (wf && wev) {
                (void)ID3D12Fence_SetEventOnCompletion(wf, 1ull, wev);
                (void)ID3D12Fence_Signal(wf, 1ull);
                (void)WaitForSingleObject(wev, 5000u);
                w6c_1idle = run_w6c_warm_pool_rounds(dev, 1u, 1u, 5u);
            }
            if (wev) CloseHandle(wev);
            if (wf)  ID3D12Fence_Release(wf);
        }
        ID3D12Fence *af = NULL, *af2 = NULL;
        (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&af);
        (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&af2);
        HANDLE aevs[20];
        int arm_ok = (af != NULL && af2 != NULL);
        int pre_timeout_ok = 1;
        for (UINT i = 0u; i < 20u; i++) {
            aevs[i] = CreateEventA(NULL, TRUE, FALSE, NULL);
            if (!aevs[i]) { arm_ok = 0; continue; }
            if (arm_ok && FAILED(ID3D12Fence_SetEventOnCompletion(af, (UINT64)(i + 1u), aevs[i]))) {
                arm_ok = 0;
            }
            if (WaitForSingleObject(aevs[i], 0u) != WAIT_TIMEOUT) pre_timeout_ok = 0;
        }
        HANDLE mev = CreateEventA(NULL, TRUE, FALSE, NULL);
        ID3D12Fence *mf[2] = { af, af2 };
        UINT64 mv[2] = { 20ull, 7ull };
        int multi_arm_ok = (main_d8 != NULL && mev != NULL && af != NULL && af2 != NULL &&
                            SUCCEEDED(ID3D12Device8_SetEventOnMultipleFenceCompletion(
                                main_d8, mf, mv, 2u, D3D12_MULTIPLE_FENCE_WAIT_FLAG_NONE, mev)));
        if (multi_arm_ok && WaitForSingleObject(mev, 0u) != WAIT_TIMEOUT) multi_arm_ok = 0;

        /* Signal fence 1 -> all 20 single events must wake, multi-fence must STILL wait on fence 2 */
        if (af) (void)ID3D12Fence_Signal(af, 20ull);
        UINT woken = 0u;
        for (UINT i = 0u; i < 20u; i++) {
            if (aevs[i] && WaitForSingleObject(aevs[i], 5000u) == WAIT_OBJECT_0) woken++;
        }
        int multi_still_waiting = (mev != NULL && WaitForSingleObject(mev, 0u) == WAIT_TIMEOUT);
        if (af2) (void)ID3D12Fence_Signal(af2, 7ull);
        int multi_woken = (mev != NULL && WaitForSingleObject(mev, 5000u) == WAIT_OBJECT_0);

        for (UINT i = 0u; i < 20u; i++) { if (aevs[i]) CloseHandle(aevs[i]); }
        if (mev) CloseHandle(mev);
        if (af2) ID3D12Fence_Release(af2);
        if (af)  ID3D12Fence_Release(af);

        CHECK(arm_ok && pre_timeout_ok && woken == 20u &&
              multi_arm_ok && multi_still_waiting && multi_woken,
              "W6a Async SetEventOnCompletion(20/20 overflow pool, non-blocking) + MultiFence ALL exact (woken=%u)",
              woken);

        /* W6b: WriteBufferImmediate + DiscardResource + CreateCBV + CopyDescriptorsSimple */
        ID3D12Resource *wbi_buf = make_buf(dev, D3D12_HEAP_TYPE_DEFAULT, 256ull,
                                           D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
        ID3D12Resource *wbi_rb  = make_buf(dev, D3D12_HEAP_TYPE_READBACK, 256ull,
                                           D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
        D3D12_DESCRIPTOR_HEAP_DESC cdhd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0u };
        ID3D12DescriptorHeap *cdh = NULL;
        (void)ID3D12Device_CreateDescriptorHeap(dev, &cdhd, &IID_ID3D12DescriptorHeap, (void **)&cdh);
        UINT cbv_inc = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (cdh && wbi_buf) {
            D3D12_CPU_DESCRIPTOR_HANDLE c0 = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(cdh);
            D3D12_CPU_DESCRIPTOR_HANDLE c1 = { c0.ptr + cbv_inc };
            D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd = { ID3D12Resource_GetGPUVirtualAddress(wbi_buf), 256u };
            ID3D12Device_CreateConstantBufferView(dev, &cbvd, c0);
            ID3D12Device_CopyDescriptorsSimple(dev, 1u, c1, c0, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        uint32_t wgot[2] = { 0u, 0u };
        int w6rc = -1;
        if (cl6 && wbi_buf && wbi_rb && rp_rt) {
            (void)ID3D12CommandAllocator_Reset(al);
            (void)ID3D12GraphicsCommandList6_Reset(cl6, al, NULL);
            ID3D12GraphicsCommandList6_DiscardResource(cl6, (ID3D12Resource *)rp_rt, NULL);
            D3D12_GPU_VIRTUAL_ADDRESS va = ID3D12Resource_GetGPUVirtualAddress(wbi_buf);
            D3D12_WRITEBUFFERIMMEDIATE_PARAMETER wp[2] = {
                { va + 0ull, 0x11223344u },
                { va + 4ull, 0x55667788u },
            };
            D3D12_WRITEBUFFERIMMEDIATE_MODE wm[2] = {
                D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT,
                D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT,
            };
            ID3D12GraphicsCommandList6_WriteBufferImmediate(cl6, 2u, wp, wm);
            D3D12_RESOURCE_BARRIER wbar;
            memset(&wbar, 0, sizeof(wbar));
            wbar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            wbar.Transition.pResource   = wbi_buf;
            wbar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            wbar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            wbar.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
            ID3D12GraphicsCommandList6_ResourceBarrier(cl6, 1u, &wbar);
            ID3D12GraphicsCommandList6_CopyBufferRegion(cl6, wbi_rb, 0ull, wbi_buf, 0ull, 256ull);
            (void)ID3D12GraphicsCommandList6_Close(cl6);
            w6rc = exec_and_wait(q, (ID3D12GraphicsCommandList *)cl6, fence, ev, &fval);
            D3D12_RANGE wrr = { 0u, 256u };
            const uint32_t *p = NULL;
            if (SUCCEEDED(ID3D12Resource_Map(wbi_rb, 0u, &wrr, (void **)&p)) && p) {
                wgot[0] = p[0]; wgot[1] = p[1];
                ID3D12Resource_Unmap(wbi_rb, 0u, &r0);
            }
        }
        CHECK(w6rc == 0 && wgot[0] == 0x11223344u && wgot[1] == 0x55667788u,
              "W6b Win32 PE WriteBufferImmediate + DiscardResource + CreateCBV + CopyDescsSimple exact (0x%x, 0x%x)",
              wgot[0], wgot[1]);
        int w6c_16idle = run_w6c_warm_pool_rounds(dev, 16u, 4u, 3u);
        CHECK(w6c_1idle && w6c_16idle,
              "W6c Warm-pool overflow (1-idle 5x=%d, 16-idle 3x=%d) never serializes behind blocked waits",
              w6c_1idle, w6c_16idle);
        run_w6d_barrier_flush_test(dev, q, al, fence, ev, &fval, wbi_buf, wbi_rb);
        if (cdh)     ID3D12DescriptorHeap_Release(cdh);
        if (wbi_rb)  ID3D12Resource_Release(wbi_rb);
        if (wbi_buf) ID3D12Resource_Release(wbi_buf);
    }

    if (ts_rb) ID3D12Resource_Release(ts_rb);
    if (rp_rb) ID3D12Resource_Release(rp_rb);
    if (rp_dh) ID3D12DescriptorHeap_Release(rp_dh);
    if (cl6) ID3D12GraphicsCommandList6_Release(cl6);
    if (qheap) ID3D12QueryHeap_Release(qheap);
    if (f1) ID3D12Fence1_Release(f1);
    if (rp_rt) ID3D12Resource2_Release(rp_rt);
    if (stream_pso) ID3D12PipelineState_Release(stream_pso);
    if (main_d8) ID3D12Device8_Release(main_d8);
    if (dev8) ID3D12Device8_Release(dev8);
    if (dev6) ID3D12Device6_Release(dev6);
    if (dev_fac) ID3D12DeviceFactory_Release(dev_fac);
    if (sdk_cfg) ID3D12SDKConfiguration1_Release(sdk_cfg);

    if (crb) ID3D12Resource_Release(crb);
    if (cout) ID3D12Resource_Release(cout);
    if (cin) ID3D12Resource_Release(cin);
    if (comp_pso) ID3D12PipelineState_Release(comp_pso);
    if (comp_rs) ID3D12RootSignature_Release(comp_rs);
    CloseHandle(ev);
    if (fence) ID3D12Fence_Release(fence);
    if (cl) ID3D12GraphicsCommandList_Release(cl);
    if (al) ID3D12CommandAllocator_Release(al);
    if (q) ID3D12CommandQueue_Release(q);
    ID3D12Device_Release(dev);
    FreeLibrary(h_d3d12);

    printf("WINE_D3D12_HEADLESS: fails=%d\n", g_fails);
    fflush(stdout);
    return (g_fails == 0) ? 0 : 1;
}

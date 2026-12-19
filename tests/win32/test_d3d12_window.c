/*
 * vkd3d.patron/tests/win32/test_d3d12_window.c
 * Real x64 Windows PE DX12 windowed executable exercising:
 *   Win32 HWND + dxgi.dll (IDXGIFactory4::CreateSwapChainForHwnd)
 *   -> vkd3d.patron d3d12.dll (IWineDXGISwapChainFactory / IDXGIVkSwapChainFactory)
 *   -> bs_forge_ingress windowed upgrade (BS_INGRESS_WINDOW_FULL)
 *   -> bs-patron-winegen RPC -> vkd3d-proton -> vk.patron -> Blacksmith Metal 4.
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
#include <dxgi1_4.h>

#include "p_vkd3d_rpc_pod.h"

#include "d3d12_tri_ps_dxil.h"
#include "d3d12_tri_vs_dxil.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SWAP_BUFS 8u

static int  g_fails = 0;
static BOOL g_quit  = FALSE;
static UINT g_key_a_downs = 0u;
static UINT g_lbtn_downs  = 0u;

typedef int (*pfn_bs_c2_dispatch_t)(uint32_t op, void *args);

typedef struct test_disp_input {
    uint32_t event_type;
    uint32_t code;
    int32_t  x;
    int32_t  y;
} test_disp_input_t;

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
typedef HRESULT (WINAPI *pfn_create_dxgi_factory2_t)(UINT flags, REFIID riid, void **ppFactory);

static LRESULT CALLBACK win_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE || msg == WM_DESTROY) {
        g_quit = TRUE;
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == 'A') {
        g_key_a_downs++;
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        g_lbtn_downs++;
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        g_quit = TRUE;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static ID3D12Resource *make_upload_buf(ID3D12Device *dev, const void *data, UINT64 bytes) {
    D3D12_HEAP_PROPERTIES hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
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
    ID3D12Resource *res = NULL;
    HRESULT hr = ID3D12Device_CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
        NULL, &IID_ID3D12Resource, (void **)&res);
    if (FAILED(hr) || !res) return NULL;
    D3D12_RANGE r0 = { 0u, 0u };
    void *p = NULL;
    if (SUCCEEDED(ID3D12Resource_Map(res, 0u, &r0, &p)) && p) {
        memcpy(p, data, (size_t)bytes);
        ID3D12Resource_Unmap(res, 0u, NULL);
    }
    return res;
}

static int wait_gpu(ID3D12CommandQueue *q, ID3D12Fence *fence, HANDLE ev, UINT64 *fval) {
    (*fval)++;
    if (FAILED(ID3D12CommandQueue_Signal(q, fence, *fval))) return -1;
    if (ID3D12Fence_GetCompletedValue(fence) < *fval) {
        if (FAILED(ID3D12Fence_SetEventOnCompletion(fence, *fval, ev))) return -1;
        if (WaitForSingleObject(ev, 10000u) != WAIT_OBJECT_0) return -1;
    }
    return 0;
}

static int acquire_backbuffers(ID3D12Device *dev, IDXGISwapChain3 *sc3,
                               ID3D12DescriptorHeap *rtv_heap, UINT rtv_inc, UINT buf_count,
                               ID3D12Resource **out_bufs, D3D12_CPU_DESCRIPTOR_HANDLE *out_rtvs) {
    D3D12_CPU_DESCRIPTOR_HANDLE base = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    for (UINT i = 0u; i < buf_count; i++) {
        out_bufs[i] = NULL;
        HRESULT hr = IDXGISwapChain3_GetBuffer(sc3, i, &IID_ID3D12Resource, (void **)&out_bufs[i]);
        if (FAILED(hr) || !out_bufs[i]) return -1;
        out_rtvs[i].ptr = base.ptr + (SIZE_T)i * (SIZE_T)rtv_inc;
        ID3D12Device_CreateRenderTargetView(dev, out_bufs[i], NULL, out_rtvs[i]);
    }
    return 0;
}

static void release_backbuffers(ID3D12Resource **bufs, UINT buf_count) {
    for (UINT i = 0u; i < buf_count; i++) {
        if (bufs[i]) {
            ID3D12Resource_Release(bufs[i]);
            bufs[i] = NULL;
        }
    }
}

int main(int argc, char **argv) {
    UINT target_frames = 30u;
    UINT cur_w = 640u, cur_h = 480u;
    BOOL do_resize = TRUE;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            target_frames = (UINT)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            cur_w = (UINT)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            cur_h = (UINT)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--no-resize") == 0) {
            do_resize = FALSE;
        }
    }
    if (cur_w < 64u) cur_w = 640u;
    if (cur_h < 64u) cur_h = 480u;

    /* W0: Load d3d12.dll + dxgi.dll and verify Temper + live Patron bridge */
    HMODULE h_d3d12 = LoadLibraryA("d3d12.dll");
    HMODULE h_dxgi  = LoadLibraryA("dxgi.dll");
    char dxgi_path[MAX_PATH];
    memset(dxgi_path, 0, sizeof(dxgi_path));
    if (h_dxgi) (void)GetModuleFileNameA(h_dxgi, dxgi_path, (DWORD)sizeof(dxgi_path));

    PFN_D3D12_CREATE_DEVICE p_create_dev =
        h_d3d12 ? (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(h_d3d12, "D3D12CreateDevice") : NULL;
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE p_ser_rs =
        h_d3d12 ? (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)(void *)GetProcAddress(h_d3d12, "D3D12SerializeRootSignature") : NULL;
    pfn_vkd3d_get_info_t p_get_info =
        h_d3d12 ? (pfn_vkd3d_get_info_t)(void *)GetProcAddress(h_d3d12, "Vkd3dRpcGetInfo") : NULL;
    pfn_create_dxgi_factory2_t p_create_dxgi2 =
        h_dxgi ? (pfn_create_dxgi_factory2_t)(void *)GetProcAddress(h_dxgi, "CreateDXGIFactory2") : NULL;

    p_vkd3d_rpc_info_t info;
    memset(&info, 0, sizeof(info));
    int32_t ihr = p_get_info ? p_get_info(&info, (uint32_t)sizeof(info)) : -1;
    CHECK(h_d3d12 != NULL && h_dxgi != NULL && p_create_dev != NULL && p_ser_rs != NULL &&
          p_create_dxgi2 != NULL && ihr >= 0 && info.temper_present == 1u && info.gpu_family >= 7u,
          "W0 d3d12.dll + dxgi.dll('%s') live (Temper '%s' Apple%u ram=%lluGB)",
          dxgi_path[0] ? dxgi_path : "?", info.chip_name, info.gpu_family,
          (unsigned long long)(info.unified_mem_bytes >> 30));
    if (!p_create_dev || !p_ser_rs || !p_create_dxgi2) return 1;

    /* W1: Create real Win32 window */
    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = (UINT)sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = win_proc;
    wc.hInstance     = hinst;
    wc.lpszClassName = "BsVkd3dWin32Class";
    ATOM cls_atom = RegisterClassExA(&wc);

    RECT wr = { 0, 0, (LONG)cur_w, (LONG)cur_h };
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExA(
        0u, "BsVkd3dWin32Class", "Blacksmith VKD3D-Proton Win32 DX12",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, hinst, NULL);
    if (hwnd) {
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    CHECK(cls_atom != 0u && hwnd != NULL, "W1 Win32 HWND created (%ux%u)", cur_w, cur_h);
    if (!hwnd) return 1;

    /* W2: IDXGIFactory4 + ID3D12Device + ID3D12CommandQueue + CreateSwapChainForHwnd */
    IDXGIFactory4 *factory = NULL;
    HRESULT fac_hr = p_create_dxgi2(0u, &IID_IDXGIFactory4, (void **)&factory);
    ID3D12Device *dev = NULL;
    HRESULT dev_hr = p_create_dev(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);

    D3D12_COMMAND_QUEUE_DESC qd = { D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0u };
    ID3D12CommandQueue *queue = NULL;
    HRESULT q_hr = dev ? ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue) : E_FAIL;

    DXGI_SWAP_CHAIN_DESC1 scd;
    memset(&scd, 0, sizeof(scd));
    scd.Width            = cur_w;
    scd.Height           = cur_h;
    scd.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.SampleDesc.Count = 1u;
    scd.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount      = 3u;
    scd.Scaling          = DXGI_SCALING_STRETCH;
    scd.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;
    scd.Flags            = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    IDXGISwapChain1 *sc1 = NULL;
    HRESULT sc_hr = (factory && queue)
        ? IDXGIFactory4_CreateSwapChainForHwnd(factory, (IUnknown *)queue, hwnd, &scd, NULL, NULL, &sc1)
        : E_FAIL;
    IDXGISwapChain3 *sc3 = NULL;
    HRESULT sc3_hr = sc1 ? IDXGISwapChain1_QueryInterface(sc1, &IID_IDXGISwapChain3, (void **)&sc3) : E_FAIL;
    if (sc1) IDXGISwapChain1_Release(sc1);

    DXGI_SWAP_CHAIN_DESC1 actual_desc;
    memset(&actual_desc, 0, sizeof(actual_desc));
    HRESULT gd_hr = sc3 ? IDXGISwapChain3_GetDesc1(sc3, &actual_desc) : E_FAIL;
    UINT cs_sup = 0u;
    HRESULT cs_hr = sc3 ? IDXGISwapChain3_CheckColorSpaceSupport(
                              sc3, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, &cs_sup)
                        : E_FAIL;
    ID3D12Device *sc_dev = NULL;
    HRESULT scdev_hr = sc3 ? IDXGISwapChain3_GetDevice(sc3, &IID_ID3D12Device, (void **)&sc_dev) : E_FAIL;
    if (sc_dev) ID3D12Device_Release(sc_dev);

    HANDLE lat_h = sc3 ? IDXGISwapChain3_GetFrameLatencyWaitableObject(sc3) : NULL;
    HRESULT lat_hr = sc3 ? IDXGISwapChain3_SetMaximumFrameLatency(sc3, 2u) : E_FAIL;

    UINT buf_count = actual_desc.BufferCount;
    if (buf_count > MAX_SWAP_BUFS) buf_count = MAX_SWAP_BUFS;
    CHECK(SUCCEEDED(fac_hr) && SUCCEEDED(dev_hr) && SUCCEEDED(q_hr) &&
          SUCCEEDED(sc_hr) && SUCCEEDED(sc3_hr) && sc3 != NULL &&
          SUCCEEDED(gd_hr) && actual_desc.Width == cur_w && actual_desc.Height == cur_h &&
          buf_count >= 2u && SUCCEEDED(cs_hr) &&
          (cs_sup & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u &&
          SUCCEEDED(scdev_hr) && lat_h != NULL && SUCCEEDED(lat_hr),
          "W2 CreateSwapChainForHwnd -> IDXGISwapChain3 ok (fac=0x%lx sc=0x%lx sc3=0x%lx %ux%u bufs=%u lat=%p)",
          (unsigned long)fac_hr, (unsigned long)sc_hr, (unsigned long)sc3_hr,
          actual_desc.Width, actual_desc.Height, actual_desc.BufferCount, lat_h);
    if (!dev || !queue || !sc3 || buf_count < 2u) {
        if (sc3) IDXGISwapChain3_Release(sc3);
        if (queue) ID3D12CommandQueue_Release(queue);
        if (dev) ID3D12Device_Release(dev);
        if (factory) IDXGIFactory4_Release(factory);
        DestroyWindow(hwnd);
        return 1;
    }

    /* W3: Build DXIL triangle pipeline, command objects, RTV heap & backbuffers */
    ID3D12CommandAllocator *alloc = NULL;
    ID3D12GraphicsCommandList *cl = NULL;
    ID3D12Fence *fence = NULL;
    (void)ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc);
    (void)ID3D12Device_CreateCommandList(dev, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL, &IID_ID3D12GraphicsCommandList, (void **)&cl);
    if (cl) (void)ID3D12GraphicsCommandList_Close(cl);
    (void)ID3D12Device_CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    UINT64 fval = 0ull;

    D3D12_DESCRIPTOR_HEAP_DESC dhd = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MAX_SWAP_BUFS, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0u };
    ID3D12DescriptorHeap *rtv_heap = NULL;
    (void)ID3D12Device_CreateDescriptorHeap(dev, &dhd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);
    UINT rtv_inc = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    ID3D12Resource *backbuffers[MAX_SWAP_BUFS];
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[MAX_SWAP_BUFS];
    memset(backbuffers, 0, sizeof(backbuffers));
    memset(rtvs, 0, sizeof(rtvs));
    int acq_rc = (rtv_heap) ? acquire_backbuffers(dev, sc3, rtv_heap, rtv_inc, buf_count, backbuffers, rtvs) : -1;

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
    gpso.RasterizerState.CullMode      = D3D12_CULL_MODE_NONE;
    gpso.RasterizerState.DepthClipEnable = TRUE;
    gpso.InputLayout.pInputElementDescs = kElems;
    gpso.InputLayout.NumElements       = 2u;
    gpso.PrimitiveTopologyType         = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    gpso.NumRenderTargets              = 1u;
    gpso.RTVFormats[0]                 = DXGI_FORMAT_B8G8R8A8_UNORM;
    gpso.SampleDesc.Count              = 1u;
    ID3D12PipelineState *tri_pso = NULL;
    HRESULT pso_hr = tri_rs ? ID3D12Device_CreateGraphicsPipelineState(dev, &gpso, &IID_ID3D12PipelineState, (void **)&tri_pso) : E_FAIL;

    static const float kVerts[18] = {
         0.00f,  0.65f, 1.00f, 0.20f, 0.15f, 1.00f,
         0.62f, -0.52f, 0.15f, 1.00f, 0.30f, 1.00f,
        -0.62f, -0.52f, 0.20f, 0.45f, 1.00f, 1.00f,
    };
    ID3D12Resource *vb = make_upload_buf(dev, kVerts, sizeof(kVerts));
    CHECK(alloc != NULL && cl != NULL && fence != NULL && ev != NULL &&
          rtv_heap != NULL && acq_rc == 0 && SUCCEEDED(pso_hr) && tri_pso != NULL && vb != NULL,
          "W3 DXIL triangle PSO + %u swapchain backbuffers + RTVs ready", buf_count);

    /* W4 & W5: Animated DX12 presentation loop + mid-run ResizeBuffers test */
    UINT presented = 0u;
    UINT present_errs = 0u;
    UINT lat_timeouts = 0u;
    BOOL resized_ok = (!do_resize || target_frames < 10u) ? TRUE : FALSE;
    UINT resize_frame = (target_frames >= 10u) ? (target_frames / 2u) : 0u;

    if (alloc && cl && fence && ev && rtv_heap && acq_rc == 0 && tri_pso && vb) {
        D3D12_VERTEX_BUFFER_VIEW vbv = { ID3D12Resource_GetGPUVirtualAddress(vb), sizeof(kVerts), 24u };
        while (!g_quit && (target_frames == 0u || presented < target_frames)) {
            MSG msg;
            while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
                if (msg.message == WM_QUIT) g_quit = TRUE;
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            if (g_quit) break;

            if (do_resize && resize_frame > 0u && presented == resize_frame) {
                UINT new_w = 800u, new_h = 600u;
                int drain_rc = wait_gpu(queue, fence, ev, &fval);
                release_backbuffers(backbuffers, buf_count);
                HRESULT rs_hr = IDXGISwapChain3_ResizeBuffers(
                    sc3, buf_count, new_w, new_h, DXGI_FORMAT_B8G8R8A8_UNORM,
                    DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
                DXGI_SWAP_CHAIN_DESC1 rd1;
                memset(&rd1, 0, sizeof(rd1));
                HRESULT gd2_hr = IDXGISwapChain3_GetDesc1(sc3, &rd1);
                int re_rc = SUCCEEDED(rs_hr)
                    ? acquire_backbuffers(dev, sc3, rtv_heap, rtv_inc, buf_count, backbuffers, rtvs)
                    : -1;
                resized_ok = (drain_rc == 0 && SUCCEEDED(rs_hr) && SUCCEEDED(gd2_hr) &&
                              rd1.Width == new_w && rd1.Height == new_h && re_rc == 0) ? TRUE : FALSE;
                CHECK(resized_ok, "W5 ResizeBuffers(%ux%u) + re-acquire %u backbuffers ok (hr=0x%lx desc=%ux%u)",
                      new_w, new_h, buf_count, (unsigned long)rs_hr, rd1.Width, rd1.Height);
                if (!resized_ok) break;
                cur_w = new_w;
                cur_h = new_h;
            }

            if (lat_h && WaitForSingleObject(lat_h, 200u) != WAIT_OBJECT_0) {
                lat_timeouts++;
                break;
            }
            UINT bb_idx = IDXGISwapChain3_GetCurrentBackBufferIndex(sc3);
            if (bb_idx >= buf_count || !backbuffers[bb_idx]) {
                present_errs++;
                break;
            }

            (void)ID3D12CommandAllocator_Reset(alloc);
            (void)ID3D12GraphicsCommandList_Reset(cl, alloc, tri_pso);

            D3D12_RESOURCE_BARRIER bar;
            memset(&bar, 0, sizeof(bar));
            bar.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            bar.Transition.pResource   = backbuffers[bb_idx];
            bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            bar.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
            ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);

            ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1u, &rtvs[bb_idx], FALSE, NULL);
            float t = (float)presented * 0.08f;
            float bg_r = 0.05f + 0.04f * (float)(presented % 10u) / 10.0f;
            const FLOAT clear_c[4] = { bg_r, 0.09f, 0.18f, 1.0f };
            ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtvs[bb_idx], clear_c, 0u, NULL);

            D3D12_VIEWPORT vp = { 0.0f, 0.0f, (FLOAT)cur_w, (FLOAT)cur_h, 0.0f, 1.0f };
            D3D12_RECT sc = { 0, 0, (LONG)cur_w, (LONG)cur_h };
            ID3D12GraphicsCommandList_RSSetViewports(cl, 1u, &vp);
            ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1u, &sc);
            ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, tri_rs);
            ID3D12GraphicsCommandList_SetPipelineState(cl, tri_pso);
            const FLOAT rconsts[2] = { t, (FLOAT)cur_w / (FLOAT)cur_h };
            ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(cl, 0u, 2u, rconsts, 0u);
            ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0u, 1u, &vbv);
            ID3D12GraphicsCommandList_DrawInstanced(cl, 3u, 1u, 0u, 0u);

            bar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            bar.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
            ID3D12GraphicsCommandList_ResourceBarrier(cl, 1u, &bar);
            (void)ID3D12GraphicsCommandList_Close(cl);

            ID3D12CommandList *lists[1] = { (ID3D12CommandList *)cl };
            ID3D12CommandQueue_ExecuteCommandLists(queue, 1u, lists);
            HRESULT pr_hr = IDXGISwapChain3_Present(sc3, 1u, 0u);
            if (FAILED(pr_hr) || wait_gpu(queue, fence, ev, &fval) != 0) {
                present_errs++;
                break;
            }
            if (presented == 4u) {
                HMODULE h_ing = GetModuleHandleA("bs_forge_ingress.dll");
                pfn_bs_c2_dispatch_t p_disp =
                    h_ing ? (pfn_bs_c2_dispatch_t)(void *)GetProcAddress(h_ing, "bs_c2_dispatch") : NULL;
                if (p_disp) {
                    test_disp_input_t kd = { 1u, 0x00u, 0, 'a' }; /* BS_INPUT_EVENT_KEYDOWN 'A' */
                    test_disp_input_t ku = { 2u, 0x00u, 0, 0 };   /* BS_INPUT_EVENT_KEYUP 'A' */
                    test_disp_input_t md = { 4u, 0u | (1u << 8), 120, 120 }; /* MOUSEDOWN LMB */
                    test_disp_input_t mu = { 5u, 0u, 120, 120 };  /* MOUSEUP LMB */
                    (void)p_disp(29u, &kd);
                    (void)p_disp(29u, &ku);
                    (void)p_disp(29u, &md);
                    (void)p_disp(29u, &mu);
                }
            }
            presented++;
        }
    }
    UINT expected_min = (target_frames > 0u) ? target_frames : 1u;
    CHECK(present_errs == 0u && lat_timeouts == 0u && presented >= expected_min && resized_ok,
          "W4 Win32 DXGI Present loop clean (frames=%u/%u errs=%u lat_to=%u final=%ux%u)",
          presented, target_frames, present_errs, lat_timeouts, cur_w, cur_h);
    CHECK(g_key_a_downs >= 1u && g_lbtn_downs >= 1u,
          "W6 Display input relay delivered keyboard & mouse to HWND (keyA=%u lbtn=%u)",
          g_key_a_downs, g_lbtn_downs);

    /* W6: Clean GPU drain & COM teardown */
    if (fence && ev) (void)wait_gpu(queue, fence, ev, &fval);
    release_backbuffers(backbuffers, buf_count);
    if (vb) ID3D12Resource_Release(vb);
    if (tri_pso) ID3D12PipelineState_Release(tri_pso);
    if (tri_rs) ID3D12RootSignature_Release(tri_rs);
    if (rtv_heap) ID3D12DescriptorHeap_Release(rtv_heap);
    if (ev) CloseHandle(ev);
    if (lat_h) CloseHandle(lat_h);
    if (fence) ID3D12Fence_Release(fence);
    if (cl) ID3D12GraphicsCommandList_Release(cl);
    if (alloc) ID3D12CommandAllocator_Release(alloc);
    IDXGISwapChain3_Release(sc3);
    ID3D12CommandQueue_Release(queue);
    ID3D12Device_Release(dev);
    IDXGIFactory4_Release(factory);
    DestroyWindow(hwnd);
    FreeLibrary(h_dxgi);
    FreeLibrary(h_d3d12);

    printf("WINE_D3D12_WINDOW: fails=%d (frames=%u)\n", g_fails, presented);
    fflush(stdout);
    return (g_fails == 0) ? 0 : 1;
}

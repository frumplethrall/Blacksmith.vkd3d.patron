/*
 * vkd3d.patron/tests/test_p_vkd3d_rpc_gpu.c
 * Real-boundary pure-C23 GPU verification of vkd3d.patron's bs-patron-winegen
 * "guest.rpc.d3d12" bridge (build/gen/vkd3d_wine_pe.c -> bs_guest_rpc_service_v1_t
 * -> build/gen/vkd3d_wine_host.c -> libvkd3d_native.dylib -> vk.patron -> Metal 4).
 *
 * ZERO vkd3d_d3d12.h, ZERO Win32/COM/Vulkan headers, ZERO hand-rolled wire structs:
 * exercises the exact generated PE client stubs, 64 KiB auto-batching ring, and
 * auto-flush ordering that Kind #2's Windows ARM64EC/x64 PE d3d12.dll executes.
 */
#include "bs_abi_guest_rpc.h"
#include "bs_bellows_mem_ops.h"
#include "bs_core.h"
#include "bs_shopkeep_host.h"
#include "bs_wine_patron_bridge.h"
#include "p_vkd3d_contract.h"
#include "p_vkd3d_rpc_pe.h"
#include "p_vkd3d_rpc_pod.h"
#include "vkd3d_wine_host.h"

#include "d3d12_compute_cs_dxil.h"
#include "d3d12_tri_ps_dxil.h"
#include "d3d12_tri_vs_dxil.h"

#include <stdint.h>
#include <stdio.h>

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

/* Standard pointer-free D3D12 POD layouts (cross-ABI identical on arm64 & ARM64EC). */
typedef struct test_heap_props {
    uint32_t type, cpu_page, mem_pool, create_mask, vis_mask;
} test_heap_props_t;
_Static_assert(sizeof(test_heap_props_t) == 20u, "D3D12_HEAP_PROPERTIES size");

typedef struct test_res_desc {
    uint32_t dimension, pad0_;
    uint64_t alignment, width;
    uint32_t height;
    uint16_t depth_or_array, mip_levels;
    uint32_t format, sample_count, sample_quality, layout, flags, pad1_;
} test_res_desc_t;
_Static_assert(sizeof(test_res_desc_t) == 56u, "D3D12_RESOURCE_DESC size");

typedef struct test_placed_fp {
    uint64_t offset;
    uint32_t format, width, height, depth, row_pitch, pad_;
} test_placed_fp_t;
_Static_assert(sizeof(test_placed_fp_t) == 32u, "D3D12_PLACED_SUBRESOURCE_FOOTPRINT size");

enum {
    K_FMT_UNKNOWN       = 0u,
    K_FMT_RGBA32F       = 2u,
    K_FMT_RG32F         = 16u,
    K_FMT_BGRA8         = 87u,

    K_HEAP_DEFAULT      = 1u,
    K_HEAP_UPLOAD       = 2u,
    K_HEAP_READBACK     = 3u,

    K_DIM_BUFFER        = 1u,
    K_DIM_TEX2D         = 3u,
    K_LAYOUT_UNKNOWN    = 0u,
    K_LAYOUT_ROW_MAJOR  = 1u,
    K_RES_FLAG_RT       = 1u,
    K_RES_FLAG_UAV      = 4u,

    K_STATE_COMMON      = 0u,
    K_STATE_RT          = 4u,
    K_STATE_UAV         = 8u,
    K_STATE_COPY_DEST   = 0x400u,
    K_STATE_COPY_SRC    = 0x800u,
    K_STATE_GENERIC_RD  = 0xAC3u,
    K_ALL_SUBRES        = 0xFFFFFFFFu,

    K_CL_DIRECT         = 0u,
    K_DESC_RTV          = 2u,
    K_RS_32BIT_CONSTS   = 1u,
    K_RS_SRV            = 3u,
    K_RS_UAV            = 4u,
    K_VIS_ALL           = 0u,
    K_VIS_VERTEX        = 1u,
    K_RS_FLAG_IA        = 1u,
    K_PRIM_TRIANGLE     = 3u,
    K_TOPO_TRILIST      = 4u,
    K_FEAT_MSAA_QUAL    = 4u,
};

static uint64_t create_buf(uint64_t dev_h, uint32_t heap_type, uint64_t bytes,
                           uint32_t state, uint32_t flags, uint64_t *out_va) {
    test_heap_props_t hp = { heap_type, 0u, 0u, 0u, 0u };
    test_res_desc_t rd;
    (void)bs_mem_zero(NULL, &rd, sizeof(rd));
    rd.dimension      = K_DIM_BUFFER;
    rd.width          = bytes;
    rd.height         = 1u;
    rd.depth_or_array = 1u;
    rd.mip_levels     = 1u;
    rd.format         = K_FMT_UNKNOWN;
    rd.sample_count   = 1u;
    rd.layout         = K_LAYOUT_ROW_MAJOR;
    rd.flags          = flags;
    uint64_t res_h = 0ull, va = 0ull;
    int32_t hr = Vkd3dRpcCreateCommittedRes(dev_h, &hp, 0u, &rd, state, NULL, &res_h, &va);
    if (hr < 0) return 0ull;
    if (out_va) *out_va = va;
    return res_h;
}

static int exec_and_wait(uint64_t q_h, uint64_t cl_h, uint64_t f_h, uint64_t *fval) {
    if (Vkd3dRpcQueueExecute(q_h, &cl_h, 1u) < 0) return -1;
    (*fval)++;
    if (Vkd3dRpcQueueSignal(q_h, f_h, *fval) < 0) return -1;
    if (Vkd3dRpcFenceWait(f_h, *fval) < 0) return -1;
    return 0;
}

static uint64_t core_faults(bs_core_t *core, uint64_t *out_non_lag) {
    bs_core_stats_t s;
    (void)bs_mem_zero(NULL, &s, sizeof(s));
    if (core) {
        bs_core_flush_contracts(core);
        bs_core_get_stats(core, &s);
    }
    uint64_t non_lag = (s.contract_violations >= s.contract_station_lag)
                           ? (s.contract_violations - s.contract_station_lag)
                           : s.contract_violations;
    if (out_non_lag) *out_non_lag = non_lag;
    return s.contract_stale_res + s.contract_oob_bind + s.contract_argbuf_bad +
           s.contract_drops + s.contract_manifest_mismatch +
           s.contract_unbound_slots + s.contract_leaks;
}

static void run_rpc_triangle_test(bs_core_t *core, uint64_t dev_h, uint64_t q_h,
                                  uint64_t al_h, uint64_t cl_h, uint64_t f_h, uint64_t *fval) {
    p_vkd3d_rpc_root_param_t rp = { K_RS_32BIT_CONSTS, K_VIS_VERTEX, 0u, 0u, 2u, 0u };
    uint8_t blob[4096];
    uint32_t blob_len = 0u;
    int32_t shr = Vkd3dRpcSerializeRootSig(1u, K_RS_FLAG_IA, &rp, 1u, NULL, 0u, NULL, 0u,
                                           blob, (uint32_t)sizeof(blob), &blob_len);
    uint64_t rs_h = 0ull;
    if (shr >= 0 && blob_len > 0u) {
        (void)Vkd3dRpcCreateRootSig(dev_h, 0u, blob, blob_len, &rs_h);
    }

    p_vkd3d_rpc_gfx_pso_state_t st;
    (void)bs_mem_zero(NULL, &st, sizeof(st));
    st.blend_raw[8 + 36]  = 0x0Fu; /* RenderTarget[0].RenderTargetWriteMask = ALL */
    st.sample_mask        = 0xFFFFFFFFu;
    uint32_t fill = 3u, cull = 3u, dclip = 1u;
    (void)bs_mem_copy(NULL, st.rast_raw + 0u, 4u, &fill, 4u);
    (void)bs_mem_copy(NULL, st.rast_raw + 4u, 4u, &cull, 4u);
    (void)bs_mem_copy(NULL, st.rast_raw + 24u, 4u, &dclip, 4u);
    st.prim_topology_type = K_PRIM_TRIANGLE;
    st.num_render_targets = 1u;
    st.rtv_formats[0]     = K_FMT_BGRA8;
    st.sample_count       = 1u;

    p_vkd3d_rpc_input_elem_t elems[2];
    (void)bs_mem_zero(NULL, elems, sizeof(elems));
    (void)bs_mem_copy(NULL, elems[0].semantic_name, 32u, "POSITION", 9u);
    elems[0].format = K_FMT_RG32F;
    (void)bs_mem_copy(NULL, elems[1].semantic_name, 32u, "COLOR", 6u);
    elems[1].format = K_FMT_RGBA32F;
    elems[1].aligned_byte_offset = 8u;

    uint64_t pso_h = 0ull;
    int32_t phr = Vkd3dRpcCreateGfxPso(
        dev_h, rs_h, &st, elems, 2u,
        g_d3d12_tri_vs_dxil, (uint32_t)sizeof(g_d3d12_tri_vs_dxil),
        g_d3d12_tri_ps_dxil, (uint32_t)sizeof(g_d3d12_tri_ps_dxil),
        NULL, 0u, NULL, 0u, NULL, 0u, &pso_h);
    CHECK(rs_h != 0ull && phr >= 0 && pso_h != 0ull,
          "R4a SerializeRS + CreateRS + CreateGfxPSO (DXIL) ok");
    if (!pso_h) { (void)Vkd3dRpcReleaseObj(rs_h); return; }

    const uint32_t kW = 128u, kH = 128u, kPitch = kW * 4u;
    test_heap_props_t hp_def = { K_HEAP_DEFAULT, 0u, 0u, 0u, 0u };
    test_res_desc_t rt_desc;
    (void)bs_mem_zero(NULL, &rt_desc, sizeof(rt_desc));
    rt_desc.dimension      = K_DIM_TEX2D;
    rt_desc.width          = kW;
    rt_desc.height         = kH;
    rt_desc.depth_or_array = 1u;
    rt_desc.mip_levels     = 1u;
    rt_desc.format         = K_FMT_BGRA8;
    rt_desc.sample_count   = 1u;
    rt_desc.layout         = K_LAYOUT_UNKNOWN;
    rt_desc.flags          = K_RES_FLAG_RT;
    uint64_t rt_h = 0ull, rt_va = 0ull;
    (void)Vkd3dRpcCreateCommittedRes(dev_h, &hp_def, 0u, &rt_desc, K_STATE_RT, NULL, &rt_h, &rt_va);

    uint64_t dh_h = 0ull, rtv_cpu = 0ull, rtv_gpu = 0ull;
    uint32_t rtv_inc = 0u;
    (void)Vkd3dRpcCreateDescHeap(dev_h, K_DESC_RTV, 1u, 0u, 0u, &dh_h, &rtv_cpu, &rtv_gpu, &rtv_inc);
    (void)Vkd3dRpcCreateView(dev_h, rt_h, 0ull, rtv_cpu, P_VKD3D_VIEW_RTV, NULL, 0u);

    static const float kVerts[18] = {
         0.00f,  0.65f, 1.00f, 0.15f, 0.15f, 1.00f,
         0.65f, -0.55f, 0.15f, 1.00f, 0.25f, 1.00f,
        -0.65f, -0.55f, 0.20f, 0.45f, 1.00f, 1.00f,
    };
    uint64_t vb_va = 0ull;
    uint64_t vb_h = create_buf(dev_h, K_HEAP_UPLOAD, sizeof(kVerts), K_STATE_GENERIC_RD, 0u, &vb_va);
    uint64_t vb_ptr = 0ull;
    if (Vkd3dRpcResMap(vb_h, 0u, 1u, 0ull, 0ull, &vb_ptr) >= 0 && vb_ptr) {
        (void)bs_mem_copy(NULL, (void *)(uintptr_t)vb_ptr, sizeof(kVerts), kVerts, sizeof(kVerts));
        (void)Vkd3dRpcResUnmap(vb_h, 0u, 1u, 0ull, 0ull);
    }
    uint64_t rb_h = create_buf(dev_h, K_HEAP_READBACK, (uint64_t)kPitch * kH, K_STATE_COPY_DEST, 0u, NULL);

    /* Record triangle render pass via auto-batched winegen calls + sync flush points. */
    (void)Vkd3dRpcResetAllocator(al_h);
    Vkd3dRpcCmdReset(cl_h, al_h, pso_h);
    Vkd3dRpcCmdOmSetRt1(cl_h, 1u, rtv_cpu, 0u, 0ull);
    Vkd3dRpcCmdClearRtv(cl_h, rtv_cpu, 0.05f, 0.08f, 0.16f, 1.0f);
    Vkd3dRpcCmdRsSetViewport1(cl_h, 0.0f, 0.0f, (float)kW, (float)kH, 0.0f, 1.0f);
    Vkd3dRpcCmdRsSetScissor1(cl_h, 0, 0, (int32_t)kW, (int32_t)kH);
    Vkd3dRpcCmdSetRootSig(cl_h, 0u, rs_h);
    Vkd3dRpcCmdSetPso(cl_h, pso_h);
    const float rconsts[2] = { 0.0f, 1.0f };
    uint32_t rc_u[2] = { 0u, 0u };
    (void)bs_mem_copy(NULL, rc_u, sizeof(rc_u), rconsts, sizeof(rconsts));
    Vkd3dRpcCmdSetRootConsts8(cl_h, (2u << 4u), rc_u[0], rc_u[1], 0u, 0u, 0u, 0u, 0u, 0u);
    Vkd3dRpcCmdIaSetTopology(cl_h, K_TOPO_TRILIST);
    Vkd3dRpcCmdIaSetVb1(cl_h, 0u, vb_va, (uint32_t)sizeof(kVerts), 24u);
    Vkd3dRpcCmdDrawInstanced(cl_h, 3u, 1u, 0u, 0u);
    Vkd3dRpcCmdBarrierTransition(cl_h, rt_h, K_ALL_SUBRES, K_STATE_RT, K_STATE_COPY_SRC, 0u);

    p_vkd3d_rpc_tex_loc_t dst_loc, src_loc;
    (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
    (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
    dst_loc.res_h               = rb_h;
    dst_loc.type                = 1u; /* PLACED_FOOTPRINT */
    dst_loc.footprint_format    = K_FMT_BGRA8;
    dst_loc.footprint_width     = kW;
    dst_loc.footprint_height    = kH;
    dst_loc.footprint_depth     = 1u;
    dst_loc.footprint_row_pitch = kPitch;
    src_loc.res_h               = rt_h;
    src_loc.type                = 0u; /* SUBRESOURCE_INDEX */
    int32_t cthr = Vkd3dRpcCmdCopyTexture(cl_h, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
    Vkd3dRpcCmdClose(cl_h);

    int wrc = (cthr >= 0) ? exec_and_wait(q_h, cl_h, f_h, fval) : -1;

    uint64_t rb_ptr = 0ull;
    (void)Vkd3dRpcResMap(rb_h, 0u, 1u, 0ull, (uint64_t)kPitch * kH, &rb_ptr);
    const uint8_t *px = (const uint8_t *)(uintptr_t)rb_ptr;
    uint8_t bg[3] = { 0, 0, 0 }, ctr[3] = { 0, 0, 0 }, top[3] = { 0, 0, 0 };
    if (px) {
        const uint8_t *p0 = px + 4u * kPitch + 4u * 4u;
        const uint8_t *pc = px + 64u * kPitch + 64u * 4u;
        const uint8_t *pt = px + 26u * kPitch + 64u * 4u;
        bg[0] = p0[2]; bg[1] = p0[1]; bg[2] = p0[0];
        ctr[0] = pc[2]; ctr[1] = pc[1]; ctr[2] = pc[0];
        top[0] = pt[2]; top[1] = pt[1]; top[2] = pt[0];
        (void)Vkd3dRpcResUnmap(rb_h, 0u, 1u, 0ull, 0ull);
    }

    uint64_t non_lag = 0ull, faults = core_faults(core, &non_lag);
    CHECK(cthr >= 0 && wrc == 0 && px != NULL &&
          bg[0] < 25u && bg[2] > 30u && ctr[0] > 100u && top[0] > 200u &&
          faults == 0ull && non_lag == 0ull,
          "R4b winegen auto-batch DXIL triangle exact (bg=%u,%u,%u ctr=%u,%u,%u top=%u,%u,%u faults=%llu)",
          bg[0], bg[1], bg[2], ctr[0], ctr[1], ctr[2], top[0], top[1], top[2],
          (unsigned long long)non_lag);

    (void)Vkd3dRpcReleaseObj(rb_h);
    (void)Vkd3dRpcReleaseObj(vb_h);
    (void)Vkd3dRpcReleaseObj(dh_h);
    (void)Vkd3dRpcReleaseObj(rt_h);
    (void)Vkd3dRpcReleaseObj(pso_h);
    (void)Vkd3dRpcReleaseObj(rs_h);
}

static void run_rpc_compute_test(bs_core_t *core, uint64_t dev_h, uint64_t q_h,
                                 uint64_t al_h, uint64_t cl_h, uint64_t f_h, uint64_t *fval) {
    const p_vkd3d_rpc_root_param_t rps[3] = {
        { K_RS_32BIT_CONSTS, K_VIS_ALL, 0u, 0u, 2u, 0u },
        { K_RS_SRV,          K_VIS_ALL, 0u, 0u, 0u, 0u },
        { K_RS_UAV,          K_VIS_ALL, 0u, 0u, 0u, 0u },
    };
    uint8_t blob[4096];
    uint32_t blob_len = 0u;
    (void)Vkd3dRpcSerializeRootSig(1u, 0u, rps, 3u, NULL, 0u, NULL, 0u,
                                   blob, (uint32_t)sizeof(blob), &blob_len);
    uint64_t rs_h = 0ull, cpo_h = 0ull;
    (void)Vkd3dRpcCreateRootSig(dev_h, 0u, blob, blob_len, &rs_h);
    (void)Vkd3dRpcCreateCompPso(dev_h, rs_h, g_d3d12_compute_cs_dxil,
                                (uint32_t)sizeof(g_d3d12_compute_cs_dxil), 0u, 0u, &cpo_h);

    const uint32_t kN = 256u;
    const uint64_t kBytes = (uint64_t)kN * sizeof(uint32_t);
    uint64_t in_va = 0ull, out_va = 0ull;
    uint64_t in_h  = create_buf(dev_h, K_HEAP_UPLOAD,   kBytes, K_STATE_GENERIC_RD, 0u, &in_va);
    uint64_t out_h = create_buf(dev_h, K_HEAP_DEFAULT,  kBytes, K_STATE_UAV, K_RES_FLAG_UAV, &out_va);
    uint64_t rb_h  = create_buf(dev_h, K_HEAP_READBACK, kBytes, K_STATE_COPY_DEST, 0u, NULL);

    uint64_t in_ptr = 0ull;
    if (Vkd3dRpcResMap(in_h, 0u, 1u, 0ull, 0ull, &in_ptr) >= 0 && in_ptr) {
        uint32_t *p = (uint32_t *)(uintptr_t)in_ptr;
        for (uint32_t i = 0u; i < kN; i++) p[i] = i + 1u;
        (void)Vkd3dRpcResUnmap(in_h, 0u, 1u, 0ull, 0ull);
    }

    (void)Vkd3dRpcResetAllocator(al_h);
    Vkd3dRpcCmdReset(cl_h, al_h, cpo_h);
    Vkd3dRpcCmdSetRootSig(cl_h, 1u, rs_h);
    Vkd3dRpcCmdSetPso(cl_h, cpo_h);
    const uint32_t cvals[2] = { 7u, 0x1000u };
    Vkd3dRpcCmdSetRootConsts8(cl_h, 1u | (2u << 4u), cvals[0], cvals[1], 0u, 0u, 0u, 0u, 0u, 0u);
    Vkd3dRpcCmdSetRootView(cl_h, 1u, P_VKD3D_ROOT_VIEW_SRV, 1u, in_va);
    Vkd3dRpcCmdSetRootView(cl_h, 1u, P_VKD3D_ROOT_VIEW_UAV, 2u, out_va);
    Vkd3dRpcCmdDispatch(cl_h, kN / 64u, 1u, 1u);
    Vkd3dRpcCmdBarrierUav(cl_h, out_h, 0u);
    Vkd3dRpcCmdBarrierTransition(cl_h, out_h, K_ALL_SUBRES, K_STATE_UAV, K_STATE_COPY_SRC, 0u);
    Vkd3dRpcCmdCopyBuffer(cl_h, rb_h, 0ull, out_h, 0ull, kBytes);
    Vkd3dRpcCmdClose(cl_h);

    int wrc = exec_and_wait(q_h, cl_h, f_h, fval);

    uint64_t rb_ptr = 0ull;
    (void)Vkd3dRpcResMap(rb_h, 0u, 1u, 0ull, kBytes, &rb_ptr);
    uint32_t match = 0u;
    if (rb_ptr) {
        const uint32_t *p = (const uint32_t *)(uintptr_t)rb_ptr;
        for (uint32_t i = 0u; i < kN; i++) {
            if (p[i] == (i + 1u) * 7u + 0x1000u) match++;
        }
        (void)Vkd3dRpcResUnmap(rb_h, 0u, 1u, 0ull, 0ull);
    }

    uint64_t non_lag = 0ull, faults = core_faults(core, &non_lag);
    CHECK(wrc == 0 && match == kN && faults == 0ull && non_lag == 0ull,
          "R5 winegen auto-batch DXIL Compute + UAV barrier exact (%u/%u elems, faults=%llu)",
          match, kN, (unsigned long long)non_lag);

    (void)Vkd3dRpcReleaseObj(rb_h);
    (void)Vkd3dRpcReleaseObj(out_h);
    (void)Vkd3dRpcReleaseObj(in_h);
    (void)Vkd3dRpcReleaseObj(cpo_h);
    (void)Vkd3dRpcReleaseObj(rs_h);
}

static void run_rpc_swapchain_test(bs_core_t *core, uint64_t dev_h, uint64_t q_h,
                                   uint64_t al_h, uint64_t cl_h, uint64_t f_h, uint64_t *fval) {
    uint64_t sc_h = 0ull;
    uint32_t actual_bufs = 0u;
    int32_t scr = Vkd3dRpcSwapChainCreate(q_h, 128u, 128u, 3u, K_FMT_BGRA8, 0u, &sc_h, &actual_bufs);

    uint64_t dh_h = 0ull, rtv_cpu = 0ull, rtv_gpu = 0ull;
    uint32_t rtv_inc = 0u;
    int32_t dhr = Vkd3dRpcCreateDescHeap(dev_h, K_DESC_RTV, 3u, 0u, 0u, &dh_h, &rtv_cpu, &rtv_gpu, &rtv_inc);

    uint64_t bbs[3] = { 0ull, 0ull, 0ull };
    int bb_ok = (scr >= 0 && sc_h != 0ull && actual_bufs == 3u && dhr >= 0);
    for (uint32_t i = 0u; bb_ok && i < 3u; i++) {
        uint64_t va = 0ull;
        test_res_desc_t bd;
        (void)bs_mem_zero(NULL, &bd, sizeof(bd));
        int32_t ghr = Vkd3dRpcSwapChainGetBuffer(sc_h, i, &bbs[i], &va, &bd);
        if (ghr < 0 || !bbs[i]) { bb_ok = 0; break; }
        (void)Vkd3dRpcCreateView(dev_h, bbs[i], 0ull, rtv_cpu + (uint64_t)i * rtv_inc,
                                 P_VKD3D_VIEW_RTV, NULL, 0u);
    }

    uint32_t seen[3] = { 99u, 99u, 99u };
    int pres_ok = bb_ok;
    for (uint32_t f = 0u; pres_ok && f < 3u; f++) {
        if (Vkd3dRpcSwapChainGetIndex(sc_h, &seen[f]) < 0 || seen[f] >= 3u) { pres_ok = 0; break; }
        (void)Vkd3dRpcResetAllocator(al_h);
        Vkd3dRpcCmdReset(cl_h, al_h, 0ull);
        Vkd3dRpcCmdBarrierTransition(cl_h, bbs[seen[f]], K_ALL_SUBRES, K_STATE_COMMON, K_STATE_RT, 0u);
        Vkd3dRpcCmdClearRtv(cl_h, rtv_cpu + (uint64_t)seen[f] * rtv_inc,
                            0.2f * (float)(f + 1u), 0.3f, 0.5f, 1.0f);
        Vkd3dRpcCmdBarrierTransition(cl_h, bbs[seen[f]], K_ALL_SUBRES, K_STATE_RT, K_STATE_COMMON, 0u);
        Vkd3dRpcCmdClose(cl_h);
        if (Vkd3dRpcQueueExecute(q_h, &cl_h, 1u) < 0) { pres_ok = 0; break; }
        if (Vkd3dRpcSwapChainPresent(sc_h, 1u, 0u) < 0) { pres_ok = 0; break; }
        (*fval)++;
        (void)Vkd3dRpcQueueSignal(q_h, f_h, *fval);
        (void)Vkd3dRpcFenceWait(f_h, *fval);
    }

    uint32_t wrap_idx = 99u;
    (void)Vkd3dRpcSwapChainGetIndex(sc_h, &wrap_idx);
    for (uint32_t i = 0u; i < 3u; i++) { (void)Vkd3dRpcReleaseObj(bbs[i]); bbs[i] = 0ull; }

    int32_t rzhr = Vkd3dRpcSwapChainResize(sc_h, 256u, 192u, 0u, 0u);
    uint64_t bb0 = 0ull, bb0_va = 0ull;
    test_res_desc_t bd0;
    (void)bs_mem_zero(NULL, &bd0, sizeof(bd0));
    int32_t g0hr = (rzhr >= 0) ? Vkd3dRpcSwapChainGetBuffer(sc_h, 0u, &bb0, &bb0_va, &bd0) : -1;

    uint64_t non_lag = 0ull, faults = core_faults(core, &non_lag);
    CHECK(pres_ok && seen[0] == 0u && seen[1] == 1u && seen[2] == 2u && wrap_idx == 0u &&
          rzhr >= 0 && g0hr >= 0 && bd0.width == 256ull && bd0.height == 192u &&
          faults == 0ull && non_lag == 0ull,
          "R6 winegen SwapChain Present x3 (%u,%u,%u->%u) + Resize(256x192 -> %llux%u, faults=%llu)",
          seen[0], seen[1], seen[2], wrap_idx,
          (unsigned long long)bd0.width, bd0.height, (unsigned long long)non_lag);

    (void)Vkd3dRpcReleaseObj(bb0);
    (void)Vkd3dRpcReleaseObj(dh_h);
    (void)Vkd3dRpcReleaseObj(sc_h);
}

static void run_rpc_batch_lane1_test(bs_core_t *core, uint64_t dev_h, uint64_t q_h,
                                     uint64_t al_h, uint64_t cl_h, uint64_t f_h, uint64_t *fval) {
    const uint32_t kW = 64u, kH = 64u, kPitch = 256u; /* 64 * 4 = 256 (aligned) */
    test_heap_props_t hp_def = { K_HEAP_DEFAULT, 0u, 0u, 0u, 0u };
    test_res_desc_t rt_desc;
    (void)bs_mem_zero(NULL, &rt_desc, sizeof(rt_desc));
    rt_desc.dimension = K_DIM_TEX2D; rt_desc.width = kW; rt_desc.height = kH;
    rt_desc.depth_or_array = 1u; rt_desc.mip_levels = 1u; rt_desc.format = K_FMT_BGRA8;
    rt_desc.sample_count = 1u; rt_desc.layout = K_LAYOUT_UNKNOWN; rt_desc.flags = K_RES_FLAG_RT;

    uint64_t rt0_h = 0ull, rt1_h = 0ull, dummy_va = 0ull;
    (void)Vkd3dRpcCreateCommittedRes(dev_h, &hp_def, 0u, &rt_desc, K_STATE_COMMON, NULL, &rt0_h, &dummy_va);
    (void)Vkd3dRpcCreateCommittedRes(dev_h, &hp_def, 0u, &rt_desc, K_STATE_COMMON, NULL, &rt1_h, &dummy_va);

    uint64_t rtv_dh = 0ull, rtv_cpu = 0ull, rtv_gpu = 0ull;
    uint32_t rtv_inc = 0u;
    (void)Vkd3dRpcCreateDescHeap(dev_h, K_DESC_RTV, 2u, 0u, 0u, &rtv_dh, &rtv_cpu, &rtv_gpu, &rtv_inc);
    (void)Vkd3dRpcCreateView(dev_h, rt0_h, 0ull, rtv_cpu, P_VKD3D_VIEW_RTV, NULL, 0u);
    (void)Vkd3dRpcCreateView(dev_h, rt1_h, 0ull, rtv_cpu + rtv_inc, P_VKD3D_VIEW_RTV, NULL, 0u);

    uint64_t cbv_dh = 0ull, cbv_cpu = 0ull, cbv_gpu = 0ull;
    uint32_t cbv_inc = 0u;
    (void)Vkd3dRpcCreateDescHeap(dev_h, 0u, 2u, 0u, 0u, &cbv_dh, &cbv_cpu, &cbv_gpu, &cbv_inc);

    uint64_t wbi_va = 0ull;
    uint64_t wbi_h  = create_buf(dev_h, K_HEAP_DEFAULT, 256u, K_STATE_COPY_DEST, 0u, &wbi_va);
    uint64_t wrb_h  = create_buf(dev_h, K_HEAP_READBACK, 256u, K_STATE_COPY_DEST, 0u, NULL);
    uint64_t trb_h  = create_buf(dev_h, K_HEAP_READBACK, (uint64_t)kPitch * kH, K_STATE_COPY_DEST, 0u, NULL);

    (void)Vkd3dRpcResetAllocator(al_h);

    /* Batch purity gate: record all new Lane 1 ops with ZERO sync flushes! */
    uint32_t p0 = 0u, f0 = 0u, s0 = 0u, p1 = 0u, f1 = 0u, s1 = 0u;
    bs_pe_sim_get_stats(&p0, &f0, &s0);

    Vkd3dRpcCreateCbv(dev_h, cbv_cpu, 1u, wbi_va, 256u);
    Vkd3dRpcCopyDescsSimple(dev_h, 1u, cbv_cpu + cbv_inc, cbv_cpu, 0u);
    Vkd3dRpcCmdReset(cl_h, al_h, 0ull);
    Vkd3dRpcCmdBarrierTransition(cl_h, rt0_h, K_ALL_SUBRES, K_STATE_COMMON, K_STATE_RT, P_VKD3D_BARRIER_DEFER_BIT);
    Vkd3dRpcCmdBarrierTransition(cl_h, rt1_h, K_ALL_SUBRES, K_STATE_COMMON, K_STATE_RT, 0u);
    Vkd3dRpcCmdDiscardRes(cl_h, rt0_h, 0u, 0u, 0u);
    Vkd3dRpcCmdOmSetRts8(cl_h, 2u, rtv_cpu, rtv_cpu + rtv_inc, 0ull, 0ull, 0ull, 0ull, 0ull, 0ull, 0ull);
    /* Native BeginRenderPass: RT0 CLEAR(0.25, 0.50, 0.75, 1.0) -> PRESERVE; RT1 DISCARD -> DISCARD */
    Vkd3dRpcCmdBeginRpRt(cl_h, 0u | (2u << 4u) | (1u << 8u), rtv_cpu, K_FMT_BGRA8, 0.25f, 0.50f, 0.75f, 1.0f);
    Vkd3dRpcCmdBeginRpRt(cl_h, 1u | (0u << 4u) | (0u << 8u), rtv_cpu + rtv_inc, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
    Vkd3dRpcCmdBeginRpCommit(cl_h, 0u);
    Vkd3dRpcCmdEndRp(cl_h);
    Vkd3dRpcCmdWriteBufImm1(cl_h, wbi_va + 0ull, 0xCAFE1234u, 0u);
    Vkd3dRpcCmdWriteBufImm1(cl_h, wbi_va + 4ull, 0xDEADBEEFu, 2u);
    Vkd3dRpcCmdBarrierTransition(cl_h, wbi_h, K_ALL_SUBRES, K_STATE_COPY_DEST, K_STATE_COPY_SRC, P_VKD3D_BARRIER_DEFER_BIT);
    Vkd3dRpcCmdBarrierTransition(cl_h, rt0_h, K_ALL_SUBRES, K_STATE_RT, K_STATE_COPY_SRC, 0u);
    Vkd3dRpcCmdCopyBuffer(cl_h, wrb_h, 0ull, wbi_h, 0ull, 256u);

    bs_pe_sim_get_stats(&p1, &f1, &s1);

    p_vkd3d_rpc_tex_loc_t dst_loc, src_loc;
    (void)bs_mem_zero(NULL, &dst_loc, sizeof(dst_loc));
    (void)bs_mem_zero(NULL, &src_loc, sizeof(src_loc));
    dst_loc.res_h = trb_h; dst_loc.type = 1u;
    dst_loc.footprint_format = K_FMT_BGRA8; dst_loc.footprint_width = kW;
    dst_loc.footprint_height = kH; dst_loc.footprint_depth = 1u; dst_loc.footprint_row_pitch = kPitch;
    src_loc.res_h = rt0_h; src_loc.type = 0u;
    int32_t cthr = Vkd3dRpcCmdCopyTexture(cl_h, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
    Vkd3dRpcCmdClose(cl_h);

    int wrc = (cthr >= 0) ? exec_and_wait(q_h, cl_h, f_h, fval) : -1;

    uint32_t wbi_got[2] = { 0u, 0u };
    uint64_t wrb_ptr = 0ull;
    if (Vkd3dRpcResMap(wrb_h, 0u, 1u, 0ull, 256u, &wrb_ptr) >= 0 && wrb_ptr) {
        const uint32_t *wp = (const uint32_t *)(uintptr_t)wrb_ptr;
        wbi_got[0] = wp[0]; wbi_got[1] = wp[1];
        (void)Vkd3dRpcResUnmap(wrb_h, 0u, 1u, 0ull, 0ull);
    }

    uint8_t px_rgb[3] = { 0u, 0u, 0u };
    uint64_t trb_ptr = 0ull;
    if (Vkd3dRpcResMap(trb_h, 0u, 1u, 0ull, (uint64_t)kPitch * kH, &trb_ptr) >= 0 && trb_ptr) {
        const uint8_t *tp = (const uint8_t *)(uintptr_t)trb_ptr + 8u * kPitch + 8u * 4u;
        px_rgb[0] = tp[2]; px_rgb[1] = tp[1]; px_rgb[2] = tp[0];
        (void)Vkd3dRpcResUnmap(trb_h, 0u, 1u, 0ull, 0ull);
    }

    uint64_t non_lag = 0ull, faults = core_faults(core, &non_lag);
    CHECK(wrc == 0 && (s1 - s0) == 0u && (f1 - f0) == 0u && (p1 - p0) == 16u &&
          wbi_got[0] == 0xCAFE1234u && wbi_got[1] == 0xDEADBEEFu &&
          px_rgb[0] >= 60u && px_rgb[0] <= 68u &&
          px_rgb[1] >= 124u && px_rgb[1] <= 132u &&
          px_rgb[2] >= 187u && px_rgb[2] <= 195u &&
          faults == 0ull && non_lag == 0ull,
          "R8 Lane1 pure-batch (0 sync, %u cmds) WBI=(0x%x,0x%x) BeginRP=(%u,%u,%u) faults=%llu",
          (p1 - p0), wbi_got[0], wbi_got[1], px_rgb[0], px_rgb[1], px_rgb[2],
          (unsigned long long)non_lag);

    /* R8b: Deferred valid barrier must flush before a non-deferred invalid-handle tail clears stage.
     * Barrier 0 carries an invalid D3D12 StateBefore (0x00800000u) on a valid handle with DEFER_BIT:
     * if flushed to vkd3d-proton before Barrier 1 fails !res, cl_b is marked invalid and skipped
     * (wrb remains 0); if silently dropped by cl_stage_clear_bars, cl_b wrongly writes 0xCAFEBABEu. */
    {
        uint64_t cl_b = 0ull;
        (void)Vkd3dRpcResetAllocator(al_h);
        (void)Vkd3dRpcCreateCmdList(dev_h, 0u, K_CL_DIRECT, al_h, 0ull, &cl_b);
        uint64_t zp = 0ull;
        if (Vkd3dRpcResMap(wrb_h, 0u, 1u, 0ull, 256u, &zp) >= 0 && zp) {
            (void)bs_mem_zero(NULL, (void *)(uintptr_t)zp, 256u);
            (void)Vkd3dRpcResUnmap(wrb_h, 0u, 1u, 0ull, 0ull);
        }
        if (cl_b) {
            Vkd3dRpcCmdBarrierTransition(cl_b, wbi_h, K_ALL_SUBRES, K_STATE_COPY_SRC, K_STATE_COPY_DEST, 0u);
            Vkd3dRpcCmdWriteBufImm1(cl_b, wbi_va + 0ull, 0xCAFEBABEu, 0u);
            Vkd3dRpcCmdBarrierTransition(cl_b, wbi_h, K_ALL_SUBRES, K_STATE_COPY_DEST, K_STATE_COPY_SRC, 0u);
            Vkd3dRpcCmdCopyBuffer(cl_b, wrb_h, 0ull, wbi_h, 0ull, 256u);
            Vkd3dRpcCmdBarrierTransition(cl_b, wbi_h, K_ALL_SUBRES, 0x00800000u, K_STATE_COPY_DEST,
                                         P_VKD3D_BARRIER_DEFER_BIT);
            Vkd3dRpcCmdBarrierTransition(cl_b, 0xDEADBEEFull, K_ALL_SUBRES, K_STATE_COPY_DEST,
                                         K_STATE_COPY_SRC, 0u);
            /* Flush Batch 1 (where 0xDEADBEEF returns error and aborts batch tail) before Close. */
            uint64_t r8b_flush = 0ull;
            (void)Vkd3dRpcFenceGetValue(f_h, &r8b_flush);
            Vkd3dRpcCmdClose(cl_b);
            (void)exec_and_wait(q_h, cl_b, f_h, fval);
            (void)Vkd3dRpcReleaseObj(cl_b);
        }
        uint32_t r8b_got = 0xFFFFFFFFu;
        uint64_t rp = 0ull;
        if (Vkd3dRpcResMap(wrb_h, 0u, 1u, 0ull, 256u, &rp) >= 0 && rp) {
            r8b_got = ((const uint32_t *)(uintptr_t)rp)[0];
            (void)Vkd3dRpcResUnmap(wrb_h, 0u, 1u, 0ull, 0ull);
        }
        CHECK(cl_b != 0ull && r8b_got == 0u,
              "R8b Deferred valid barrier flushed before !defer invalid-handle tail (rb=0x%x)", r8b_got);
    }

    (void)Vkd3dRpcReleaseObj(trb_h);
    (void)Vkd3dRpcReleaseObj(wrb_h);
    (void)Vkd3dRpcReleaseObj(wbi_h);
    (void)Vkd3dRpcReleaseObj(cbv_dh);
    (void)Vkd3dRpcReleaseObj(rtv_dh);
    (void)Vkd3dRpcReleaseObj(rt1_h);
    (void)Vkd3dRpcReleaseObj(rt0_h);
}

int main(int argc, char **argv) {
    const char *vkd3d_path = (argc > 1) ? argv[1] : "build/vkd3d.patron";
    const char *vk_path    = (argc > 2) ? argv[2] : "../vk.patron/build/vk.patron";

    bs_host_create_info_t ci;
    (void)bs_mem_zero(NULL, &ci, sizeof(ci));
    ci.size        = (uint32_t)sizeof(ci);
    ci.abi_version = BS_HOST_ABI_VERSION;
    ci.window_mode = BS_HOST_WINDOW_HEADLESS;
    bs_host_t *host = bs_host_create(&ci);
    CHECK(host != NULL, "R0 bs_host_create headless");
    if (!host) return 1;

    int l_vk  = bs_host_load_plugin(host, vk_path, NULL);
    int l_d3d = bs_host_load_plugin(host, vkd3d_path, NULL);
    bs_cap_info_v1_t cap;
    (void)bs_mem_zero(NULL, &cap, sizeof(cap));
    int r_rpc = bs_host_resolve_capability(host, BS_CAP_DOMAIN_ANY, P_VKD3D_WINE_CAP_NAME, &cap);
    const bs_guest_rpc_service_v1_t *rpc = (const bs_guest_rpc_service_v1_t *)cap.service_ptr;
    CHECK(l_vk == 0 && l_d3d == 0 && r_rpc == 0 && rpc != NULL &&
          rpc->abi_version == BS_GUEST_RPC_ABI_V1 && rpc->call != NULL && rpc->exec_batch != NULL,
          "R0b resolved %s via Forge capability registry (prio=%u)", P_VKD3D_WINE_CAP_NAME, cap.priority);
    if (!rpc) { bs_host_destroy(host); return 1; }

    /* Wire bs-patron-winegen's generated PE stub straight to the live capability. */
    bs_pe_sim_attach(rpc);

    /* R1: GET_INFO + Temper live without spinning up native runtime or persistent VkInstance */
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
    p_vkd3d_rpc_info_t info;
    (void)bs_mem_zero(NULL, &info, sizeof(info));
    int32_t ihr = Vkd3dRpcGetInfo(&info, (uint32_t)sizeof(info));
    p_vkd3d_status_t st_probe;
    (void)bs_mem_zero(NULL, &st_probe, sizeof(st_probe));
    if (vkd3d) (void)vkd3d->get_status(vkd3d->ctx, &st_probe);
    CHECK(ihr >= 0 && info.pod_version == P_VKD3D_RPC_POD_VER &&
          info.temper_present == 1u && info.gpu_family >= 7u && info.chip_name[0] != '\0' &&
          info.max_buffer_bytes > 0ull && info.unified_mem_bytes > 0ull &&
          info.vk_api_version >= 0x00403000u &&
          vkd3d != NULL && st_probe.vk_bridge_ready == 1u &&
          st_probe.vk_session_active == 0u && st_probe.backend_loaded == 0u &&
          st_probe.active_devices == 0u,
          "R1 Vkd3dRpcGetInfo + Temper live lightweight ('%s' Apple%u ram=%lluGB vk=0x%x active=%u loaded=%u)",
          info.chip_name, info.gpu_family, (unsigned long long)(info.unified_mem_bytes >> 30),
          info.vk_api_version, st_probe.vk_session_active, st_probe.backend_loaded);

    /* R1b: Missing native runtime fails closed on Vkd3dRpcGetInfo with zero backend bind */
    if (vkd3d) {
        (void)vkd3d->set_runtime_dir(vkd3d->ctx, "/tmp/bs_vkd3d_missing_runtime");
        p_vkd3d_rpc_info_t miss_info;
        (void)bs_mem_zero(NULL, &miss_info, sizeof(miss_info));
        int32_t mhr0 = Vkd3dRpcGetInfo(&miss_info, (uint32_t)sizeof(miss_info));
        p_vkd3d_status_t st_miss;
        (void)bs_mem_zero(NULL, &st_miss, sizeof(st_miss));
        (void)vkd3d->get_status(vkd3d->ctx, &st_miss);
        (void)vkd3d->set_runtime_dir(vkd3d->ctx, NULL);
        CHECK(mhr0 < 0 && st_miss.vk_session_active == 0u && st_miss.backend_loaded == 0u,
              "R1b Vkd3dRpcGetInfo fails closed when runtime dir missing (hr=0x%x active=%u loaded=%u)",
              (unsigned)mhr0, st_miss.vk_session_active, st_miss.backend_loaded);
    }

    /* R2: CreateDevice + CheckFeatureSupport + GetCopyableFootprints + GetResAllocInfo */
    uint64_t dev_h = 0ull;
    uint32_t desc_inc[4] = { 0u, 0u, 0u, 0u };
    int32_t dhr = Vkd3dRpcCreateDevice(0xB000u, &dev_h, desc_inc);

    struct { uint32_t fmt, samples, flags, levels; } mq = { K_FMT_BGRA8, 4u, 0u, 0u };
    int32_t mhr = Vkd3dRpcCheckFeature(dev_h, K_FEAT_MSAA_QUAL, &mq, &mq, (uint32_t)sizeof(mq));

    test_res_desc_t td;
    (void)bs_mem_zero(NULL, &td, sizeof(td));
    td.dimension = K_DIM_TEX2D; td.width = 128u; td.height = 128u;
    td.depth_or_array = 1u; td.mip_levels = 1u; td.format = K_FMT_BGRA8; td.sample_count = 1u;
    test_placed_fp_t fp;
    (void)bs_mem_zero(NULL, &fp, sizeof(fp));
    uint32_t num_rows = 0u;
    uint64_t row_sz = 0ull, total_bytes = 0ull;
    int32_t fphr = Vkd3dRpcGetCopyableFootprints(dev_h, &td, 0u, 1u, 0ull,
                                                 &fp, &num_rows, &row_sz, &total_bytes);

    uint64_t alloc_sz = 0ull, alloc_align = 0ull;
    int32_t aihr = Vkd3dRpcGetResAllocInfo(dev_h, 0u, &td, 1u, &alloc_sz, &alloc_align);

    CHECK(dhr >= 0 && dev_h != 0ull && desc_inc[0] > 0u && desc_inc[2] > 0u &&
          mhr >= 0 && mq.levels >= 1u &&
          fphr >= 0 && fp.row_pitch >= 512u && num_rows == 128u &&
          aihr >= 0 && alloc_sz >= 65536ull,
          "R2 Device + CheckFeature(4xMSAA=%u) + Footprints(pitch=%u) + AllocInfo(%lluB) ok",
          mq.levels, fp.row_pitch, (unsigned long long)alloc_sz);

    uint64_t q_h = 0ull, al_h = 0ull, cl_h = 0ull, f_h = 0ull;
    (void)Vkd3dRpcCreateQueue(dev_h, K_CL_DIRECT, 0, 0u, 0u, &q_h);
    (void)Vkd3dRpcCreateAllocator(dev_h, K_CL_DIRECT, &al_h);
    (void)Vkd3dRpcCreateCmdList(dev_h, 0u, K_CL_DIRECT, al_h, 0ull, &cl_h);
    (void)Vkd3dRpcCreateFence(dev_h, 0ull, 0u, &f_h);

    /* R3: Zero-copy Map + winegen auto-batch UPLOAD -> DEFAULT -> READBACK + auto-flush */
    uint64_t fval = 0ull;
    const uint32_t kWords = 64u;
    const uint64_t kBytes = (uint64_t)kWords * sizeof(uint32_t);
    uint64_t up_h  = create_buf(dev_h, K_HEAP_UPLOAD,   kBytes, K_STATE_GENERIC_RD, 0u, NULL);
    uint64_t def_h = create_buf(dev_h, K_HEAP_DEFAULT,  kBytes, K_STATE_COPY_DEST,  0u, NULL);
    uint64_t rb_h  = create_buf(dev_h, K_HEAP_READBACK, kBytes, K_STATE_COPY_DEST,  0u, NULL);

    uint64_t up_ptr = 0ull;
    if (Vkd3dRpcResMap(up_h, 0u, 1u, 0ull, 0ull, &up_ptr) >= 0 && up_ptr) {
        uint32_t *u = (uint32_t *)(uintptr_t)up_ptr;
        for (uint32_t i = 0u; i < kWords; i++) u[i] = 0x51C00000u + i * 29u;
        (void)Vkd3dRpcResUnmap(up_h, 0u, 1u, 0ull, 0ull);
    }

    uint32_t p0 = 0u, f0 = 0u, p1 = 0u, f1 = 0u;
    bs_pe_sim_get_stats(&p0, &f0, NULL);
    Vkd3dRpcCmdCopyBuffer(cl_h, def_h, 0ull, up_h, 0ull, kBytes);
    Vkd3dRpcCmdBarrierTransition(cl_h, def_h, K_ALL_SUBRES, K_STATE_COPY_DEST, K_STATE_COPY_SRC, 0u);
    Vkd3dRpcCmdCopyBuffer(cl_h, rb_h, 0ull, def_h, 0ull, kBytes);
    Vkd3dRpcCmdClose(cl_h);
    int wrc = exec_and_wait(q_h, cl_h, f_h, &fval);
    bs_pe_sim_get_stats(&p1, &f1, NULL);

    uint64_t fcur = 0ull;
    (void)Vkd3dRpcFenceGetValue(f_h, &fcur);

    uint64_t rb_ptr = 0ull;
    (void)Vkd3dRpcResMap(rb_h, 0u, 1u, 0ull, kBytes, &rb_ptr);
    uint32_t match = 0u;
    if (rb_ptr) {
        const uint32_t *r = (const uint32_t *)(uintptr_t)rb_ptr;
        for (uint32_t i = 0u; i < kWords; i++) {
            if (r[i] == 0x51C00000u + i * 29u) match++;
        }
        (void)Vkd3dRpcResUnmap(rb_h, 0u, 1u, 0ull, 0ull);
    }
    bs_core_t *core = bs_host_get_core(host);
    uint64_t non_lag = 0ull, faults = core_faults(core, &non_lag);
    CHECK(wrc == 0 && fcur == fval && match == kWords &&
          (p1 - p0) == 4u && (f1 - f0) == 1u && faults == 0ull && non_lag == 0ull,
          "R3 Zero-copy Map + auto-batch(4 cmds -> 1 flush) UPLOAD->DEFAULT->READBACK exact (%u/%u, fence=%llu)",
          match, kWords, (unsigned long long)fcur);
    (void)Vkd3dRpcReleaseObj(rb_h);
    (void)Vkd3dRpcReleaseObj(def_h);
    (void)Vkd3dRpcReleaseObj(up_h);

    /* R4, R5, R6, R8: DXIL Graphics Triangle, DXIL Compute, SwapChain, Lane 1 Batch Purity */
    run_rpc_triangle_test(core, dev_h, q_h, al_h, cl_h, f_h, &fval);
    run_rpc_compute_test(core, dev_h, q_h, al_h, cl_h, f_h, &fval);
    run_rpc_swapchain_test(core, dev_h, q_h, al_h, cl_h, f_h, &fval);
    run_rpc_batch_lane1_test(core, dev_h, q_h, al_h, cl_h, f_h, &fval);

    /* R7: Stale-handle / wrong-kind rejection + intentional unreleased-object teardown safety */
    int32_t stale_hr = Vkd3dRpcReleaseObj(up_h); /* already released in R3 */
    uint64_t dummy_val = 0ull;
    int32_t bad_kind_hr = Vkd3dRpcFenceGetValue(q_h, &dummy_val); /* queue passed where fence expected */
    uint64_t leaked_h = create_buf(dev_h, K_HEAP_UPLOAD, 256u, K_STATE_GENERIC_RD, 0u, NULL);
    uint32_t tot_p = 0u, tot_f = 0u, tot_s = 0u;
    bs_pe_sim_get_stats(&tot_p, &tot_f, &tot_s);
    CHECK(stale_hr < 0 && bad_kind_hr < 0 && leaked_h != 0ull && tot_p >= 30u && tot_f >= 5u,
          "R7 Stale (hr=0x%x) & wrong-kind (hr=0x%x) rejected; winegen stats (batch_cmds=%u flushes=%u sync=%u)",
          (unsigned)stale_hr, (unsigned)bad_kind_hr, tot_p, tot_f, tot_s);

    (void)Vkd3dRpcReleaseObj(f_h);
    (void)Vkd3dRpcReleaseObj(cl_h);
    (void)Vkd3dRpcReleaseObj(al_h);
    (void)Vkd3dRpcReleaseObj(q_h);
    (void)Vkd3dRpcReleaseObj(dev_h);
    bs_host_destroy(host);

    printf("P_VKD3D_RPC_GPU: fails=%d\n", g_fails);
    return (g_fails == 0) ? 0 : 1;
}

/*
 * vkd3d.patron/include/p_vkd3d_rpc_pod.h
 * Minimal pure-C23 payload PODs shared by vkd3d.patron's bs-patron-winegen
 * bridge handlers and PE COM frontends ONLY for D3D12 structs whose native
 * Win32 layouts contain embedded pointers (all 27 pointer-free D3D12 POD
 * structs pass directly via in_buf / out_buf).
 *
 * ZERO opcodes, ZERO call/dispatch structs, ZERO functions, ZERO static inline,
 * ZERO Win32/COM/Vulkan/Metal headers.
 */
#ifndef P_VKD3D_RPC_POD_H
#define P_VKD3D_RPC_POD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P_VKD3D_RPC_POD_VER         1u
#define P_VKD3D_RPC_MAX_INPUT_ELEMS 32u
#define P_VKD3D_RPC_SEMANTIC_MAX    32u
#define P_VKD3D_RPC_MAX_RTVS        8u

enum p_vkd3d_rpc_view_kind {
    P_VKD3D_VIEW_RTV     = 0u,
    P_VKD3D_VIEW_DSV     = 1u,
    P_VKD3D_VIEW_CBV     = 2u,
    P_VKD3D_VIEW_SRV     = 3u,
    P_VKD3D_VIEW_UAV     = 4u,
    P_VKD3D_VIEW_SAMPLER = 5u,
};

enum p_vkd3d_rpc_root_view_kind {
    P_VKD3D_ROOT_VIEW_CBV = 0u,
    P_VKD3D_ROOT_VIEW_SRV = 1u,
    P_VKD3D_ROOT_VIEW_UAV = 2u,
};

typedef struct p_vkd3d_rpc_info {
    uint32_t pod_version;
    uint32_t temper_present;
    uint32_t temper_overridden;
    uint32_t gpu_family;
    uint32_t feature_mask;
    uint32_t max_tex_2d;
    uint64_t max_buffer_bytes;
    uint64_t unified_mem_bytes;
    uint32_t vk_api_version;
    uint32_t reserved;
    char     chip_name[64];
    char     device_name[128];
} p_vkd3d_rpc_info_t;

typedef struct p_vkd3d_rpc_root_param {
    uint32_t param_type;
    uint32_t shader_visibility;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t pad_;
} p_vkd3d_rpc_root_param_t;

typedef struct p_vkd3d_rpc_input_elem {
    char     semantic_name[P_VKD3D_RPC_SEMANTIC_MAX];
    uint32_t semantic_index;
    uint32_t format;
    uint32_t input_slot;
    uint32_t aligned_byte_offset;
    uint32_t input_slot_class;
    uint32_t instance_data_step_rate;
} p_vkd3d_rpc_input_elem_t;

typedef struct p_vkd3d_rpc_gfx_pso_state {
    uint8_t  blend_raw[328];
    uint32_t sample_mask;
    uint8_t  rast_raw[44];
    uint8_t  ds_raw[52];
    uint32_t ib_strip_cut_value;
    uint32_t prim_topology_type;
    uint32_t num_render_targets;
    uint32_t rtv_formats[P_VKD3D_RPC_MAX_RTVS];
    uint32_t dsv_format;
    uint32_t sample_count;
    uint32_t sample_quality;
    uint32_t node_mask;
    uint32_t flags;
    uint32_t pad_;
} p_vkd3d_rpc_gfx_pso_state_t;

typedef struct p_vkd3d_rpc_barrier {
    uint32_t type;
    uint32_t flags;
    uint64_t res_a_h;
    uint64_t res_b_h;
    uint32_t subresource;
    uint32_t state_before;
    uint32_t state_after;
    uint32_t pad_;
} p_vkd3d_rpc_barrier_t;

typedef struct p_vkd3d_rpc_tex_loc {
    uint64_t res_h;
    uint32_t type; /* 0 = SUBRESOURCE_INDEX, 1 = PLACED_FOOTPRINT */
    uint32_t subresource_index;
    uint64_t footprint_offset;
    uint32_t footprint_format;
    uint32_t footprint_width;
    uint32_t footprint_height;
    uint32_t footprint_depth;
    uint32_t footprint_row_pitch;
    uint32_t pad_;
} p_vkd3d_rpc_tex_loc_t;

_Static_assert(sizeof(p_vkd3d_rpc_info_t) == 240u, "rpc_info size");
_Static_assert(sizeof(p_vkd3d_rpc_root_param_t) == 24u, "rpc_root_param size");
_Static_assert(sizeof(p_vkd3d_rpc_input_elem_t) == 56u, "rpc_input_elem size");
_Static_assert(sizeof(p_vkd3d_rpc_gfx_pso_state_t) == 496u, "rpc_gfx_pso_state size");
_Static_assert(sizeof(p_vkd3d_rpc_barrier_t) == 40u, "rpc_barrier size");
_Static_assert(sizeof(p_vkd3d_rpc_tex_loc_t) == 48u, "rpc_tex_loc size");

#ifdef __cplusplus
}
#endif

#endif /* P_VKD3D_RPC_POD_H */

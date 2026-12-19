/*
 * vkd3d.patron/tests/shaders/d3d12_compute.hlsl
 * Minimal SM 6.0 compute shader exercising root 32-bit constants (b0),
 * root SRV StructuredBuffer (t0), and root UAV RWStructuredBuffer (u0).
 */
cbuffer Params : register(b0) {
    uint scale;
    uint bias;
};

StructuredBuffer<uint>   g_in  : register(t0);
RWStructuredBuffer<uint> g_out : register(u0);

[numthreads(64, 1, 1)]
void cs_main(uint3 tid : SV_DispatchThreadID) {
    g_out[tid.x] = g_in[tid.x] * scale + bias;
}

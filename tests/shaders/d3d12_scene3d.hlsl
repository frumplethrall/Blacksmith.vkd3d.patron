/*
 * vkd3d.patron/tests/shaders/d3d12_scene3d.hlsl
 * SM 6.0 D3D12 3D textured + tinted shader (CBV b0, SRV t0, Sampler s0).
 * Reused by D12 (indexed depth occlusion), D13 (descriptor heaps + texture + alpha blend),
 * and Kind #8's interactive 3D textured cube window.
 */
cbuffer SceneCB : register(b0) {
    row_major float4x4 mvp;
    float4             tint;
    float              use_tex;
    float3             pad0;
};

Texture2D<float4> g_tex : register(t0);
SamplerState      g_smp : register(s0);

struct VSIn {
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR;
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR;
};

VSOut vs_main(VSIn v) {
    VSOut o;
    o.pos = mul(float4(v.pos, 1.0f), mvp);
    o.uv  = v.uv;
    o.col = v.col;
    return o;
}

float4 ps_main(VSOut i) : SV_Target0 {
    float4 base = i.col * tint;
    if (use_tex > 0.5f) {
        float4 t = g_tex.Sample(g_smp, i.uv);
        base *= t;
    }
    return base;
}

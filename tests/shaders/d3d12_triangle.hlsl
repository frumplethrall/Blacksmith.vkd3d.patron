/*
 * vkd3d.patron/tests/shaders/d3d12_triangle.hlsl
 * Minimal SM 6.0 D3D12 vertex + pixel shader compiled offline by dxc to DXIL
 * and lowered at runtime by vkd3d-proton (dxil-spirv) -> vk.patron -> Smelter -> Metal 4.
 */
cbuffer FrameConstants : register(b0) {
    float angle;
    float aspect;
};

struct VSIn {
    float2 pos : POSITION;
    float4 col : COLOR;
};

struct VSOut {
    float4 pos : SV_Position;
    float4 col : COLOR;
};

VSOut vs_main(VSIn v) {
    float s = sin(angle);
    float c = cos(angle);
    float2 r = float2(v.pos.x * c - v.pos.y * s,
                      v.pos.x * s + v.pos.y * c);
    r.x /= max(aspect, 0.01f);
    VSOut o;
    o.pos = float4(r, 0.0f, 1.0f);
    o.col = v.col;
    return o;
}

float4 ps_main(VSOut i) : SV_Target0 {
    return i.col;
}

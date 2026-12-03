// Effect drawn by the headless render test (tests/test_render.cpp).
// Every quad is one unit square from the vertex buffer, placed by push
// constants and mapped to clip space by frame.toClip, which the test fills
// through ParamWriter (so a transposed matrix would put everything off
// screen).
import sfx;

struct Frame {
    float4x4 toClip;     // unit square [0,1]^2 -> clip space
};

struct Material {
    float4 tint;
    Texture2D checker;   // 2x2
    SamplerState pointSampler;
};

struct Draw {
    float4 rect;         // x0, y0, x1, y1 in [0,1]
    float4 color;
    float depth;
};

ParameterBlock<Frame> frame;
ParameterBlock<Material> material;
[vk::push_constant] ConstantBuffer<Draw> draw;

struct VIn {
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float3 color : COLOR;
};

struct VOut {
    float4 position : SV_Position;
    float2 uv;
    float3 color;
};

[shader("vertex")]
[Pass("scene", "opaque")]
[Pass("scene", "additive")]
VOut quadVS(VIn v) {
    VOut o;
    float2 p = lerp(draw.rect.xy, draw.rect.zw, v.position);
    o.position = mul(frame.toClip, float4(p, draw.depth, 1));
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

[shader("fragment")]
[Pass("scene", "opaque")]
[Cull(CullMode.None)]
float4 texturedPS(VOut i) : SV_Target {
    float4 t = material.checker.Sample(material.pointSampler, i.uv);
    return float4(t.rgb * i.color, 1) * draw.color * material.tint;
}

[shader("fragment")]
[Pass("scene", "additive")]
[Blend(BlendPreset.Additive)]
[Depth(DepthTest.LessEqual, false)]
[Cull(CullMode.None)]
float4 flatPS(VOut i) : SV_Target {
    return draw.color;
}

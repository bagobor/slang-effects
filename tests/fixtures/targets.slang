// Two color targets with their own blend and write masks, like
// vulkan-shadow-demo's transmittance pass, plus every preset on its own pass.
import sfx;

struct PassData { float4 color; };
ConstantBuffer<PassData> passData;

struct VOut { float4 pos : SV_Position; };

struct Targets
{
    float4 accum         : SV_Target0;
    float4 transmittance : SV_Target1;
};

[shader("vertex")]
[Pass("transparent", "accumulate")]
[Pass("presets", "opaque")]
[Pass("presets", "alpha")]
[Pass("presets", "premultiplied")]
[Pass("presets", "additive")]
[Pass("presets", "multiply")]
VOut fullscreenVS(uint id : SV_VertexID)
{
    VOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * 2 - 1, 0, 1);
    return o;
}

[shader("fragment")]
[Pass("transparent", "accumulate")]
[Blend(BlendPreset.Additive, 0)]
[BlendCustom(BlendFactor.Zero, BlendFactor.SrcColor, BlendOp.Add,
             BlendFactor.Zero, BlendFactor.SrcAlpha, BlendOp.Max, 1)]
[ColorWrite(ColorRGB, 1)]
[Depth(DepthTest.Off)]
Targets accumulatePS(VOut i)
{
    Targets t;
    t.accum = passData.color;
    t.transmittance = 1 - passData.color;
    return t;
}

[shader("fragment")] [Pass("presets", "opaque")] [Blend(BlendPreset.Opaque)]
float4 opaquePS(VOut i) : SV_Target { return passData.color; }

[shader("fragment")] [Pass("presets", "alpha")] [Blend(BlendPreset.Alpha)]
float4 alphaPS(VOut i) : SV_Target { return passData.color; }

[shader("fragment")] [Pass("presets", "premultiplied")] [Blend(BlendPreset.Premultiplied)]
float4 premultipliedPS(VOut i) : SV_Target { return passData.color; }

[shader("fragment")] [Pass("presets", "additive")] [Blend(BlendPreset.Additive)]
float4 additivePS(VOut i) : SV_Target { return passData.color; }

[shader("fragment")] [Pass("presets", "multiply")] [Blend(BlendPreset.Multiply)]
float4 multiplyPS(VOut i) : SV_Target { return passData.color; }

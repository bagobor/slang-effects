// The design doc's example: two parameter blocks, tool annotations, a lit
// pass and a depth-only shadow pass that shares the vertex stage.
import sfx;

struct Frame
{
    float4x4 viewProj;
    float3   cameraPos;
    float    time;
};

struct Material
{
    [UIRange(0.0, 4.0)] [UIName("Glow")] float glow;
    [UIColor] [UIGroup("Surface")]       float4 tint;
    [UIHidden]                           float2 uvScale;
    Texture2D    baseColor;
    SamplerState linearSampler;
};

ParameterBlock<Frame>    frame;
ParameterBlock<Material> material;

struct VIn
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
};

struct VOut
{
    float4 pos : SV_Position;
    float3 normal;
    float2 uv;
};

[shader("vertex")]
[Pass("lit")]
[Pass("shadow")]
VOut litVS(VIn v)
{
    VOut o;
    o.pos = mul(frame.viewProj, float4(v.position, 1));
    o.normal = v.normal;
    o.uv = v.uv * material.uvScale;
    return o;
}

[shader("fragment")]
[Pass("lit")]
[Blend(BlendPreset.Premultiplied)]
[Depth(DepthTest.LessEqual, false)]
[Cull(CullMode.None)]
float4 litPS(VOut i) : SV_Target
{
    float4 c = material.baseColor.Sample(material.linearSampler, i.uv) * material.tint;
    return c * (1 + material.glow * saturate(i.normal.z));
}

// expect-error: SFX206 line 6
import sfx;

struct Material {
    float4 tint;
    Texture2D layers[2];
    SamplerState smp;
};
ParameterBlock<Material> material;

[shader("vertex")] [Pass("p")]
float4 vs(float4 p : POSITION) : SV_Position { return p; }
[shader("fragment")] [Pass("p")]
float4 ps(float4 p : SV_Position) : SV_Target { return material.layers[1].Sample(material.smp, p.xy) * material.tint; }

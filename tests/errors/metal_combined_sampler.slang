// expect-error: SFX206 line 5
import sfx;

struct Material {
    Sampler2D albedo;
};
ParameterBlock<Material> material;

[shader("vertex")] [Pass("p")]
float4 vs(float4 p : POSITION) : SV_Position { return p; }
[shader("fragment")] [Pass("p")]
float4 ps(float4 p : SV_Position) : SV_Target { return material.albedo.Sample(p.xy); }

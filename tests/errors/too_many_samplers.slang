// expect-error: SFX204
// targets: spirv,metal
import sfx;
struct M { Texture2D t; SamplerState s[17]; };
ParameterBlock<M> m;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("fragment")] [Pass("p")]
float4 ps(float4 pos : SV_Position) : SV_Target
{
    float4 c = 0;
    for (int i = 0; i < 17; ++i) c += m.t.Sample(m.s[i], pos.xy);
    return c;
}

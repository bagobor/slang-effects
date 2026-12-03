// expect-error: SFX206 line 6
import sfx;
struct Params { float4 tint; };
[[vk::binding(0, 40)]] ConstantBuffer<Params> params;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return params.tint; }

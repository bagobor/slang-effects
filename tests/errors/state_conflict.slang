// expect-error: SFX105 line 6
import sfx;
[shader("vertex")] [Pass("p")] [Cull(CullMode.None)]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("fragment")] [Pass("p")] [Cull(CullMode.Front)]
float4 ps() : SV_Target { return 1; }

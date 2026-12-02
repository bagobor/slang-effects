// expect-error: SFX103 line 8
import sfx;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return 1; }
[shader("fragment")] [Pass("p")]
float4 otherPS() : SV_Target { return 0; }

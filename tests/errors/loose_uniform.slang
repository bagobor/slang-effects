// expect-error: SFX201 line 3
import sfx;
uniform float4 tint;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1) * tint; }

// expect-error: SFX202 line 4
import sfx;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION, uniform float4x4 mvp) : SV_Position { return mul(mvp, float4(p, 1)); }

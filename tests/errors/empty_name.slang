// expect-error: SFX112 line 4
import sfx;
[shader("vertex")] [Pass("")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }

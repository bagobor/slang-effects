// expect-error: SFX001 line 3
import sfx;
[shader("vertex")] [Pass("p")] [Blnd(BlendPreset.Alpha)]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }

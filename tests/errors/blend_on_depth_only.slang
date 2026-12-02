// expect-error: SFX108 line 4
import sfx;
[shader("vertex")] [Pass("p")] [Blend(BlendPreset.Alpha)]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }

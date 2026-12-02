// expect-error: SFX111 line 6
import sfx;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("fragment")] [Pass("p")] [Blend(BlendPreset.Alpha, 8)]
float4 ps() : SV_Target { return 1; }

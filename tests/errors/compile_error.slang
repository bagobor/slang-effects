// expect-error: SFX002 line 4
import sfx;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return undefinedThing(p); }

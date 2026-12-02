// expect-error: SFX104 line 6
import sfx;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1); }
[shader("compute")] [numthreads(8, 1, 1)] [Pass("p")]
void cs(uint3 id : SV_DispatchThreadID) {}

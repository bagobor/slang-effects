// expect-error: SFX107 line 4
import sfx;
[shader("compute")] [numthreads(8, 1, 1)] [Pass("p")] [Blend(BlendPreset.Alpha)]
void cs(uint3 id : SV_DispatchThreadID) {}

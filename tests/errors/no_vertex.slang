// expect-error: SFX102 line 4
import sfx;
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return 1; }

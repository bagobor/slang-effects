// expect-error: SFX113 line 5
import sfx;

[Pass("t")]
float4 ps() : SV_Target { return 1; }

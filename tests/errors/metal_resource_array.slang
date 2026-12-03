// expect-error: SFX206 line 4
import sfx;

Texture2D layers[4];
SamplerState smp;

[shader("vertex")] [Pass("p")]
float4 vs(float4 p : POSITION) : SV_Position { return p; }
[shader("fragment")] [Pass("p")]
float4 ps(float4 p : SV_Position) : SV_Target { return layers[1].Sample(smp, p.xy); }

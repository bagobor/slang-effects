// expect-error: SFX206
import sfx;

struct VIn {
    float3 position : POSITION;
    float4x4 instance : INSTANCE;
};

[shader("vertex")] [Pass("p")]
float4 vs(VIn v) : SV_Position { return mul(v.instance, float4(v.position, 1)); }
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return 1; }

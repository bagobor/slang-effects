// expect-error: SFX206 line 5
import sfx;

struct Draw {
    float weights[4];
};
[vk::push_constant] ConstantBuffer<Draw> draw;

[shader("vertex")] [Pass("p")]
float4 vs(float4 p : POSITION) : SV_Position { return p * draw.weights[1]; }
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return 1; }

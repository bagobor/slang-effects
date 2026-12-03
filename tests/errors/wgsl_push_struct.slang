// expect-error: SFX206 line 7
import sfx;

struct Inner { float2 v; };
struct Draw {
    float scale;
    Inner inner;
};
[vk::push_constant] ConstantBuffer<Draw> draw;

[shader("vertex")] [Pass("p")]
float4 vs(float4 p : POSITION) : SV_Position { return p * draw.scale + draw.inner.v.xyxy; }
[shader("fragment")] [Pass("p")]
float4 ps() : SV_Target { return 1; }

// expect-error: SFX205
import sfx;
struct A { float4 a; };
struct B { float4 b; };
[vk::push_constant] ConstantBuffer<A> pa;
[vk::push_constant] ConstantBuffer<B> pb;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return float4(p, 1) + pa.a + pb.b; }

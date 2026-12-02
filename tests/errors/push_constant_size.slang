// expect-error: SFX203 line 4
import sfx;
struct Big { float4x4 a; float4x4 b; float4 c; };
[vk::push_constant] ConstantBuffer<Big> big;
[shader("vertex")] [Pass("p")]
float4 vs(float3 p : POSITION) : SV_Position { return mul(big.a, float4(p, 1)) + big.c; }

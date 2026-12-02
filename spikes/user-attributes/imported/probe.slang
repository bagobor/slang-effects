import sfx;
[PassState("lit", BlendMode.Alpha)] struct LitPass {};
ConstantBuffer<LitPass> litPassDummy;

struct Params { [UIRange(0.0, 4.0, "Glow")] float glow; float4 tint; };
ParameterBlock<Params> material;

struct VOut { float4 pos : SV_Position; };

[shader("vertex")]
[Pass("lit", "base", 0)]
VOut vsMain(float3 p : POSITION) { VOut o; o.pos = float4(p, 1); return o; }

[shader("fragment")]
[Pass("lit", "base", 0)]
[Blend(BlendMode.Additive)]
[Depth(1, 0)]
float4 psMain(VOut i) : SV_Target { return material.tint * material.glow; }

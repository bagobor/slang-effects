enum class BlendMode { Opaque, Alpha, Additive };

[__AttributeUsage(_AttributeTargets.Function)]
struct PassAttribute { string technique; string pass; int order; };

[__AttributeUsage(_AttributeTargets.Function)]
struct BlendAttribute { BlendMode mode; };

[__AttributeUsage(_AttributeTargets.Function)]
struct DepthAttribute { int test; int write; };

[__AttributeUsage(_AttributeTargets.Var)]
struct UIRangeAttribute { float lo; float hi; string label; };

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

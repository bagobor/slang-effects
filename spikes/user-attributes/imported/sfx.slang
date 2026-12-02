module sfx;
public enum class BlendMode { Opaque, Alpha, Additive };
[__AttributeUsage(_AttributeTargets.Function)]
public struct PassAttribute { string technique; string pass; int order; };
[__AttributeUsage(_AttributeTargets.Function)]
public struct BlendAttribute { BlendMode mode; };
[__AttributeUsage(_AttributeTargets.Function)]
public struct DepthAttribute { int test; int write; };
[__AttributeUsage(_AttributeTargets.Var)]
public struct UIRangeAttribute { float lo; float hi; string label; };
[__AttributeUsage(_AttributeTargets.Struct)]
public struct PassStateAttribute { string pass; BlendMode blend; };

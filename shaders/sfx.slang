// sfx: pass and render-state attributes for slang-effects.
//
//     import sfx;
//
//     [shader("fragment")]
//     [Pass("lit")]
//     [Blend(BlendPreset.Alpha)]
//     [Depth(DepthTest.LessEqual, false)]
//     float4 litPS(VOut i) : SV_Target { ... }
//
// The attributes never change generated code. The cooker (sfxc) reads them
// through Slang's reflection API and stores them in the package. Arguments are
// positional. Values here must stay in step with include/sfx/package.h,
// src/cook/cook.cpp (pass and state attributes) and src/cook/reflect.cpp
// (UI annotations).
module sfx;

// ------------------------------------------------------------------ enums

public enum class BlendPreset
{
    Opaque,         // blending off
    Alpha,          // SrcAlpha, OneMinusSrcAlpha
    Premultiplied,  // One, OneMinusSrcAlpha
    Additive,       // SrcAlpha, One
    Multiply,       // DstColor, Zero
};

public enum class BlendFactor
{
    Zero, One,
    SrcColor, OneMinusSrcColor,
    DstColor, OneMinusDstColor,
    SrcAlpha, OneMinusSrcAlpha,
    DstAlpha, OneMinusDstAlpha,
};

public enum class BlendOp { Add, Subtract, ReverseSubtract, Min, Max };

public enum class DepthTest
{
    Off,            // no depth test, no depth write
    Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always,
};

public enum class CullMode { None, Front, Back };

public enum class Winding { CounterClockwise, Clockwise };

public enum class PrimitiveTopology { TriangleList, TriangleStrip, LineList, LineStrip, PointList };

// ColorWrite masks.
public static const int ColorR = 1;
public static const int ColorG = 2;
public static const int ColorB = 4;
public static const int ColorA = 8;
public static const int ColorRGB = 7;
public static const int ColorAll = 15;

// ------------------------------------------------------------------ passes

// Puts an entry point into a pass. An entry point may carry several.
[__AttributeUsage(_AttributeTargets.Function)]
public struct PassAttribute { string technique; string pass = "main"; };

// ------------------------------------------------------------------ state
// State attributes may sit on any stage of a graphics pass. Unstated state
// keeps the defaults: depth test Less with write on, cull Back, CCW front
// faces, triangle list, opaque, all channels written.

[__AttributeUsage(_AttributeTargets.Function)]
public struct BlendAttribute { BlendPreset preset; int target = 0; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct BlendCustomAttribute
{
    BlendFactor srcColor; BlendFactor dstColor; BlendOp colorOp;
    BlendFactor srcAlpha; BlendFactor dstAlpha; BlendOp alphaOp;
    int target = 0;
};

[__AttributeUsage(_AttributeTargets.Function)]
public struct ColorWriteAttribute { int mask; int target = 0; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct DepthAttribute { DepthTest test; bool write = true; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct DepthBiasAttribute { float constant; float slope; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct CullAttribute { CullMode mode; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct FrontFaceAttribute { Winding winding; };

[__AttributeUsage(_AttributeTargets.Function)]
public struct TopologyAttribute { PrimitiveTopology topology; };

// ------------------------------------------------------------------ tool annotations
// For editors and inspectors only.

[__AttributeUsage(_AttributeTargets.Var)]
public struct UIRangeAttribute { float lo; float hi; };

[__AttributeUsage(_AttributeTargets.Var)]
public struct UINameAttribute { string name; };

[__AttributeUsage(_AttributeTargets.Var)]
public struct UIColorAttribute {};

[__AttributeUsage(_AttributeTargets.Var)]
public struct UIHiddenAttribute {};

[__AttributeUsage(_AttributeTargets.Var)]
public struct UIGroupAttribute { string group; };

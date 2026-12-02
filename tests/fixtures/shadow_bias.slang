// State on the vertex stage of a depth-only pass, a second technique, and
// state given on both stages that agrees.
import sfx;

struct Object { float4x4 world; float4x4 lightViewProj; };
ParameterBlock<Object> object;

[shader("vertex")]
[Pass("shadow", "depth")]
[DepthBias(1.25, 2)]
[Cull(CullMode.Front)]
float4 shadowVS(float3 p : POSITION) : SV_Position
{
    return mul(object.lightViewProj, mul(object.world, float4(p, 1)));
}

[shader("vertex")]
[Pass("debug", "wire")]
[Topology(PrimitiveTopology.LineList)]
[Cull(CullMode.None)]
float4 wireVS(float3 p : POSITION, float4 color : COLOR) : SV_Position
{
    return mul(object.lightViewProj, float4(p, 1)) + color * 0;
}

[shader("fragment")]
[Pass("debug", "wire")]
[Cull(CullMode.None)]
[FrontFace(Winding.Clockwise)]
float4 wirePS() : SV_Target { return float4(1, 1, 0, 1); }

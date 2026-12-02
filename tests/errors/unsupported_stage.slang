// expect-error: SFX206 line 6
import sfx;
struct GIn { float4 pos : SV_Position; };
struct GOut { float4 pos : SV_Position; };
[shader("geometry")] [maxvertexcount(3)] [Pass("p")]
void gs(triangle GIn v[3], inout TriangleStream<GOut> s) { GOut o; o.pos = v[0].pos; s.Append(o); }

// expect-error: SFX206 line 3
import sfx;
Buffer<float4> texels;
[shader("vertex")] [Pass("p")]
float4 vs(uint id : SV_VertexID) : SV_Position { return texels[id]; }

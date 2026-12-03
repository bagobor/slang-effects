// A compute pass with storage resources and push constants, and arrays in a
// parameter block. WGSL has no resource arrays, so no WGSL.
// targets: spirv,metal
import sfx;

struct Particle { float3 position; float life; float3 velocity; float size; };

struct Sim
{
    float4 gravity;
    float  drag[4];
    float3x4 bounds;
    RWStructuredBuffer<Particle> particles;
    StructuredBuffer<float4>     forces;
    RWTexture2D<float4>          density;
    Texture2D                    noise[2];
    SamplerState                 noiseSampler;
};
ParameterBlock<Sim> sim;

struct Step { float dt; uint count; };
[vk::push_constant] ConstantBuffer<Step> step;

[shader("compute")]
[numthreads(64, 1, 1)]
[Pass("particles", "update")]
void updateCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= step.count) return;
    Particle p = sim.particles[id.x];
    float4 n = sim.noise[id.x & 1].SampleLevel(sim.noiseSampler, p.position.xy, 0);
    p.velocity += (sim.gravity.xyz + sim.forces[0].xyz + n.xyz) * step.dt * sim.drag[0];
    p.position += p.velocity * step.dt + sim.bounds[0].xyz * 0;
    sim.particles[id.x] = p;
    sim.density[uint2(id.x, 0)] = float4(p.life, 0, 0, 1);
}

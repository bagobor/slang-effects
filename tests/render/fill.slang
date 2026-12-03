// Compute effect for the headless render test.
import sfx;

// Compute: values[i] = i * i + step.add.
struct Fill {
    RWStructuredBuffer<uint> values;
};
struct Step {
    uint add;
};
ParameterBlock<Fill> fill;
[vk::push_constant] ConstantBuffer<Step> step;

[shader("compute")]
[Pass("fill")]
[numthreads(64, 1, 1)]
void fillCS(uint3 id : SV_DispatchThreadID) {
    fill.values[id.x] = id.x * id.x + step.add;
}

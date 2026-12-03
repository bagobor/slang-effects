# slang-effects

Working name. Techniques, passes and render state declared in Slang next to
the shader code, cooked offline into a package, and turned into pipelines by
a small runtime — what the Direct3D 9 effect framework gave HLSL, without its
API or its legacy.

```slang
import sfx;

[shader("fragment")] [Pass("lit")] [Blend(BlendPreset.Alpha)] [Depth(DepthTest.LessEqual, false)]
float4 litPS(VOut v) : SV_Target { ... }
```

Status: early. The design and milestones are in [docs/DESIGN.md](docs/DESIGN.md).

| | |
|---|---|
| M1 | `sfx_cook` + `sfxc` cooker, `SFXP` package, JSON dump; SPIR-V — done |
| M2 | `sfx` runtime (`ParamWriter`, `StateOverride`) + `sfx_vk`; headless Vulkan render test under validation — done |
| M3 | MSL + `sfx_mtl`; headless Metal render test — planned (§10.3) |

## Build

Needs CMake 3.24+, a C++20 compiler, the Slang SDK (tested with 2026.17), and
for `sfx_vk` the Vulkan headers and loader.

```sh
cmake -S . -B build -G Ninja -DSLANG_ROOT=/path/to/slang
cmake --build build
cd build && ctest --output-on-failure
```

Options: `SFX_BUILD_COOKER`, `SFX_BUILD_VK`, `SFX_BUILD_TESTS`.
`SFX_REQUIRE_GPU=1` and `SFX_REQUIRE_VALIDATION=1` make the render tests fail
instead of skipping when there is no Vulkan device or validation layer.

## Layout

- `shaders/sfx.slang` — the attributes effects import
- `include/sfx/`, `src/` — package format, runtime, cooker, Vulkan helper
- `tools/sfxc.cpp` — command-line cooker
- `tests/` — golden fixtures, one error fixture per diagnostic, render tests
- `spikes/user-attributes/` — the spike that proved the attribute approach

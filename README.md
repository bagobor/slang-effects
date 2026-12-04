# slang-effects

Techniques, passes and render state declared in Slang next to
the shader code, cooked offline into a package, and turned into pipelines by
a small runtime — what the Direct3D 9 effect framework gave HLSL, without its
API or its legacy.

```slang
import sfx;

[shader("fragment")] [Pass("lit")] [Blend(BlendPreset.Alpha)] [Depth(DepthTest.LessEqual, false)]
float4 litPS(VOut v) : SV_Target { ... }
```

Not an official Slang project; it builds on the [Slang](https://github.com/shader-slang/slang)
compiler. Status: early. The design and milestones are in [docs/DESIGN.md](docs/DESIGN.md).

| | |
|---|---|
| M1 | `sfx_cook` + `sfxc` cooker, `SFXP` package, JSON dump; SPIR-V — done |
| M2 | `sfx` runtime (`ParamWriter`, `StateOverride`) + `sfx_vk`; headless Vulkan render test under validation — done |
| M3 | MSL + `sfx_mtl` (argument buffers); headless Metal render test under API validation — done (§10.3) |
| M4 | WGSL with WebGPU bind group layouts in the package — done (§10.5); vsd-render's Vulkan renderer on `sfx::vk`, captures byte-identical — done (§10.6); the demo's web build on `sfx_wgpu`, captures byte-identical — done (§10.7) |
| M5 | Hot reload (`sfx_reload`: `sfx::Reloader` recooks on save, keeps the last good package) — done (§10.9); fxforge's shaders on a package, reloaded in its editor — done (§10.10) |

## Build

Needs CMake 3.24+, a C++20 compiler, the Slang SDK (tested with 2026.17), and
for `sfx_vk` the Vulkan headers and loader. `sfx_mtl` (Apple only) needs a
Metal 3 GPU. `sfx_wgpu` builds under Emscripten (its emdawnwebgpu port) or
against Dawn named by `SFX_WGPU_TARGET`.

```sh
cmake -S . -B build -G Ninja -DSLANG_ROOT=/path/to/slang
cmake --build build
cd build && ctest --output-on-failure
```

Options: `SFX_BUILD_COOKER`, `SFX_BUILD_RELOAD`, `SFX_BUILD_VK`, `SFX_BUILD_MTL`, `SFX_BUILD_WGPU` (with `SFX_WGPU_TARGET` outside Emscripten), `SFX_BUILD_TESTS`.
`SFX_REQUIRE_GPU=1` and `SFX_REQUIRE_VALIDATION=1` make the render tests fail
instead of skipping when there is no GPU or validation layer.
`sfxc --target spirv,metal,wgsl` picks the code targets (all three by default);
`sfxc --extract <dir> <pkg>` writes each stage's code to a file. `-O<n>` and
`-matrix-layout-column-major` mean what they mean to slangc.

On Windows an executable loads whichever `slang-compiler.dll` it finds first,
and a Vulkan SDK on PATH brings its own. The build copies the SDK's DLLs and
standard module next to `sfxc` and `sfx_tests`; a project that links
`sfx::cook` or `sfx::reload` into its own executable calls
`sfx_copy_slang_runtime(<target>)` for it. `sfxc --version` prints the Slang
it was built against and the one it loaded, and exits 1 when they differ; a
cook with a different Slang warns.

The WGSL is checked in a browser, by hand:

```sh
python3 tests/webgpu/build_page.py build/sfxc build/webgpu
python3 -m http.server 8740 -d build/webgpu   # open http://localhost:8740 in a WebGPU browser
```

## Layout

- `shaders/sfx.slang` — the attributes effects import
- `include/sfx/`, `src/` — package format, runtime, cooker, hot reload, Vulkan and Metal helpers
- `tools/sfxc.cpp` — command-line cooker
- `tests/` — golden fixtures, one error fixture per diagnostic, render tests, WebGPU check page
- `spikes/user-attributes/` — the spike that proved the attribute approach

## License

slang-effects is licensed under either of

- the Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE)), or
- the MIT license ([LICENSE-MIT](LICENSE-MIT)),

at your option. Unless you state otherwise, any contribution you submit for inclusion in
slang-effects is dual licensed as above, without additional terms.

Slang and the fetched test dependency (doctest) keep their own licenses.

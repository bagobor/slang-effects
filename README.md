# slang-effects

[![CI](https://github.com/bagobor/slang-effects/actions/workflows/ci.yml/badge.svg)](https://github.com/bagobor/slang-effects/actions/workflows/ci.yml)

You declare techniques, passes and render state in Slang, next to the shader
code. An offline cooker turns the file into a package, and a small runtime
builds pipelines from it. The Direct3D 9 effect framework gave HLSL the same
thing; this project keeps the idea and drops that API.

```slang
import sfx;

[shader("fragment")] [Pass("lit")] [Blend(BlendPreset.Alpha)] [Depth(DepthTest.LessEqual, false)]
float4 litPS(VOut v) : SV_Target { ... }
```

This is not an official Slang project. It builds on the
[Slang](https://github.com/shader-slang/slang) compiler and is at an early
stage. [docs/DESIGN.md](docs/DESIGN.md) has the design and the milestones.

| Milestone | Status |
|---|---|
| M1 | Done. `sfx_cook` and the `sfxc` cooker, the `SFXP` package, JSON dump, SPIR-V. |
| M2 | Done. `sfx` runtime (`ParamWriter`, `StateOverride`) and `sfx_vk`; headless Vulkan render test under validation. |
| M3 | Done (§10.3). MSL and `sfx_mtl` (argument buffers); headless Metal render test under API validation. |
| M4 | Done. WGSL with WebGPU bind group layouts in the package (§10.5). vsd-render's Vulkan renderer runs on `sfx::vk` with byte-identical captures (§10.6). The demo's web build runs on `sfx_wgpu`, also byte-identical (§10.7). |
| M5 | Done. Hot reload: `sfx::Reloader` in `sfx_reload` recooks on save and keeps the last good package (§10.9). fxforge cooks its shaders into packages and reloads them in its editor (§10.10). |

## Build

You need CMake 3.24+ and a C++20 compiler. `sfx_vk` also needs the Vulkan
headers and loader. `sfx_mtl` builds on Apple platforms only and needs a
Metal 3 GPU. `sfx_wgpu` builds under Emscripten (its emdawnwebgpu port) or
against a Dawn target you name with `SFX_WGPU_TARGET`.

```sh
cmake -S . -B build -G Ninja
cmake --build build
cd build && ctest --output-on-failure
```

Without `SLANG_ROOT`, CMake downloads the pinned Slang release (2026.17,
`SLANG_VERSION`) for the host. Only the macOS arm64 download has a checked
SHA-256; the others arrive unverified, and CMake warns. To use your own SDK,
pass `-DSLANG_ROOT=<dir with include/slang.h>` or set the `SLANG_ROOT`
environment variable.

Options: `SFX_BUILD_COOKER`, `SFX_BUILD_RELOAD`, `SFX_BUILD_VK`,
`SFX_BUILD_MTL` (on by default on Apple), `SFX_BUILD_WGPU` (off by default;
outside Emscripten it needs `SFX_WGPU_TARGET`), `SFX_BUILD_TESTS`.

The render tests skip when they find no GPU. Set `SFX_REQUIRE_GPU=1` to make
them fail instead. `SFX_REQUIRE_VALIDATION=1` does the same for the Vulkan
test when the validation layer is missing. ctest runs the Metal test with
`MTL_DEBUG_LAYER=1` and `MTL_SHADER_VALIDATION=1`.

CI builds the cooker, the package reader and the reloader on Linux (GCC),
macOS (Clang) and Windows (MSVC) and runs their tests. It turns off
`sfx_vk` and `sfx_mtl`, so it runs no render tests.

### sfxc

```sh
sfxc [options] <effect.slang>
sfxc --dump <effect.sfxpkg>
sfxc --extract <dir> <effect.sfxpkg>
```

- `--target spirv,metal,wgsl` picks the code targets. The default is all
  three, and sfxc cooks SPIR-V even when you leave it out.
- `--extract` writes each stage's code to `<entry point>.spv`, `.metal` or `.wgsl`.
- `--json <file>` also writes the package as JSON (`-` for stdout).
- `--depfile <file>` writes a Make-style list of the files the cook read.
- `-I`, `-D`, `-O<n>` and `-matrix-layout-column-major` mean what they mean
  to slangc.
- `sfxc --help` lists the rest.

### Slang on Windows

Windows loads the first `slang-compiler.dll` it finds, and a Vulkan SDK on
PATH ships its own. The build copies the SDK's DLLs and standard module next
to `sfxc` and `sfx_tests`. If you link `sfx::cook` or `sfx::reload` into your
own executable, call `sfx_copy_slang_runtime(<target>)` for it (on other
platforms the helper does nothing).

`sfxc --version` prints the Slang sfxc was built against and the one it
loaded, and exits 1 when they differ. A cook under a different Slang prints a
warning.

### WebGPU check

You check the WGSL in a browser, by hand:

```sh
python3 tests/webgpu/build_page.py build/sfxc build/webgpu
python3 -m http.server 8740 -d build/webgpu   # open http://localhost:8740 in a WebGPU browser
```

## Layout

- `shaders/sfx.slang`: the attributes your effects import
- `include/sfx/`, `src/`: package format, runtime, cooker, hot reload, and the Vulkan, Metal and WebGPU helpers
- `cmake/Slang.cmake`: finds or downloads Slang; defines `sfx_copy_slang_runtime`
- `tools/sfxc.cpp`: command-line cooker
- `tests/`: golden fixtures, one error fixture per diagnostic, render tests, the WebGPU check page
- `spikes/user-attributes/`: the spike that tested the attribute approach

## License

slang-effects is licensed under either of

- the Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE)), or
- the MIT license ([LICENSE-MIT](LICENSE-MIT)),

at your option. Unless you state otherwise, any contribution you submit for inclusion in
slang-effects is dual licensed as above, without additional terms.

Slang and the test dependency CMake fetches (doctest) keep their own licenses.

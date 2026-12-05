# slang-effects

[![CI](https://github.com/bagobor/slang-effects/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/bagobor/slang-effects/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/bagobor/slang-effects)](https://github.com/bagobor/slang-effects/releases/latest)
[![License: MIT OR Apache-2.0](https://img.shields.io/badge/license-MIT%20OR%20Apache--2.0-blue)](#license)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)](https://en.cppreference.com/w/cpp/20)
[![Slang 2026.17](https://img.shields.io/badge/Slang-2026.17-5a3e8e)](https://github.com/shader-slang/slang/releases/tag/v2026.17)
<br>
![Linux](https://img.shields.io/badge/Linux-supported-success?logo=linux&logoColor=white)
![macOS](https://img.shields.io/badge/macOS-supported-success?logo=apple&logoColor=white)
![Windows](https://img.shields.io/badge/Windows-supported-success?logo=windows&logoColor=white)
![Web](https://img.shields.io/badge/Web-Emscripten-success?logo=webassembly&logoColor=white)
<br>
![Vulkan](https://img.shields.io/badge/Vulkan-sfx__vk-AC162C?logo=vulkan&logoColor=white)
![Metal](https://img.shields.io/badge/Metal_3-sfx__mtl-147EFB?logo=apple&logoColor=white)
![WebGPU](https://img.shields.io/badge/WebGPU-sfx__wgpu-005A9C)

Render state and pass structure for [Slang](https://github.com/shader-slang/slang)
shaders, declared as attributes in the shader source.

You mark entry points with attributes such as `[Pass]`, `[Blend]` and
`[Depth]`. The `sfxc` cooker compiles the module to SPIR-V, MSL and WGSL and
writes one package with the code, the resource bindings, vertex inputs,
parameter layouts and render state of every pass. At run time a small C++
library reads the package and makes Vulkan, Metal or WebGPU pipelines from it.
The Direct3D 9 effect framework did the same job for HLSL; slang-effects keeps
the idea and leaves its API behind.

slang-effects is an independent project, not part of Slang.

## Features

- **State in the shader.** Passes, techniques, blending, color write masks,
  depth test and bias, culling, winding and topology sit next to the entry
  points they apply to. The attributes never change the generated code.
- **One package for three APIs.** A package holds SPIR-V, MSL and WGSL with
  bindings matched across targets, plus WebGPU bind group layouts and Metal
  argument buffer layouts.
- **Thin backends.** `sfx_vk`, `sfx_mtl` and `sfx_wgpu` make the objects a
  pass needs: binding layouts, shader modules or libraries, and pipelines.
  Buffers, textures and command recording stay yours.
- **Overrides at pipeline creation.** `StateOverride` replaces any part of a
  pass's state, so a material system or a shadow pass can pick blend modes
  and depth bias without editing the shader.
- **Parameters by name.** `ParamWriter` fills a parameter block's uniform
  bytes by field name, using each target's layout rules. UI annotations
  (`[UIRange]`, `[UIName]`, `[UIColor]`, `[UIGroup]`, `[UIHidden]`) reach the
  package for editors.
- **Hot reload.** `sfx::Reloader` watches the source and every file it
  imports, recooks on a worker thread, and keeps the last good package when a
  cook fails.
- **No Slang at run time.** Only the cooker links Slang. The package reader
  and the backends depend on the graphics API alone.

## Example

An effect with a lit pass and a depth-only shadow pass that shares its
vertex stage:

```slang
import sfx;

struct Frame    { float4x4 viewProj; float3 cameraPos; float time; };
struct Material
{
    [UIRange(0.0, 4.0)] [UIName("Glow")] float  glow;
    [UIColor]                            float4 tint;
    Texture2D    baseColor;
    SamplerState linearSampler;
};

ParameterBlock<Frame>    frame;
ParameterBlock<Material> material;

[shader("vertex")] [Pass("lit")] [Pass("shadow")]
VOut litVS(VIn v) { ... }

[shader("fragment")] [Pass("lit")]
[Blend(BlendPreset.Premultiplied)] [Depth(DepthTest.LessEqual, false)] [Cull(CullMode.None)]
float4 litPS(VOut i) : SV_Target { ... }
```

Cook it:

```sh
sfxc effect.slang -o effect.sfxpkg --json -
```

Make a Vulkan pipeline and fill the material block:

```cpp
#include <sfx/params.h>
#include <sfx/vk.h>

std::string error;
std::optional<sfx::Package> pkg = sfx::Package::load("effect.sfxpkg", &error);
if (!pkg) fail(error);

sfx::vk::Effect effect(device, std::move(*pkg));
const sfx::PassRec* lit = effect.pass("lit");

const VkFormat color = VK_FORMAT_B8G8R8A8_UNORM;
const sfx::vk::VertexBinding binding{sizeof(Vertex)};
const sfx::vk::VertexAttribute attributes[] = {
    {"POSITION", 0, 0, offsetof(Vertex, position)},
    {"NORMAL",   0, 0, offsetof(Vertex, normal)},
    {"TEXCOORD", 0, 0, offsetof(Vertex, uv)},
};

sfx::vk::PipelineDesc desc;
desc.colorFormats = {&color, 1};
desc.depthFormat = VK_FORMAT_D32_SFLOAT;
desc.vertexBindings = {&binding, 1};
desc.vertexAttributes = attributes;
VkPipeline pipeline = effect.graphicsPipeline(*lit, desc);  // null on error: effect.error()

sfx::ParamWriter params(effect.package(), *effect.package().findBlock("material"));
params.set("glow", 1.5f);
params.set("tint", {1.0f, 0.8f, 0.6f, 1.0f});
// Upload params.bytes() to the material block's uniform buffer.
```

`effect.setLayout(set)` returns the descriptor set layouts, shared by every
pass of the package, and `effect.layout(*lit)` the pipeline layout and push
constant range.

## Getting started

### Requirements

- CMake 3.24 or newer and a C++20 compiler
- `sfx_vk`: Vulkan headers and loader
- `sfx_mtl`: an Apple platform and a Metal 3 GPU
- `sfx_wgpu`: Emscripten (its emdawnwebgpu port), or a Dawn target named by
  `SFX_WGPU_TARGET`

CMake downloads the pinned Slang release (2026.17, cache variable
`SLANG_VERSION`) for the host unless you set `SLANG_ROOT`, as a CMake or
environment variable, to an SDK with `include/slang.h`. Only the macOS arm64
download is checked against a SHA-256; CMake warns about the others.

### Build and test

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

| Option | Default | Builds |
|---|---|---|
| `SFX_BUILD_COOKER` | `ON` | `sfx_cook` and `sfxc` |
| `SFX_BUILD_RELOAD` | `ON` | `sfx_reload` (needs the cooker) |
| `SFX_BUILD_VK` | `ON` | `sfx_vk` |
| `SFX_BUILD_MTL` | `ON` on Apple | `sfx_mtl` |
| `SFX_BUILD_WGPU` | `OFF` | `sfx_wgpu` |
| `SFX_BUILD_TESTS` | `ON` | `sfx_tests`, plus the render tests of the enabled backends |

The render tests skip when they find no GPU. `SFX_REQUIRE_GPU=1` makes them
fail instead, and `SFX_REQUIRE_VALIDATION=1` does the same for the Vulkan test
when the validation layer is missing. ctest runs the Metal test with
`MTL_DEBUG_LAYER=1` and `MTL_SHADER_VALIDATION=1`.

### Use it in your project

Pull it in with FetchContent and turn off what you don't need. The public
headers need C++20, and the targets don't yet require it for you, so set it
in your project:

```cmake
set(CMAKE_CXX_STANDARD 20)

include(FetchContent)
set(SFX_BUILD_TESTS OFF)
set(SFX_BUILD_MTL OFF)
FetchContent_Declare(slang_effects
    GIT_REPOSITORY https://github.com/bagobor/slang-effects.git
    GIT_TAG        v0.1.0)
FetchContent_MakeAvailable(slang_effects)

# Cook at build time.
add_custom_command(
    OUTPUT  ${CMAKE_CURRENT_BINARY_DIR}/effect.sfxpkg
    COMMAND sfxc ${CMAKE_CURRENT_SOURCE_DIR}/shaders/effect.slang
            -o ${CMAKE_CURRENT_BINARY_DIR}/effect.sfxpkg
            --depfile ${CMAKE_CURRENT_BINARY_DIR}/effect.d
    DEPFILE ${CMAKE_CURRENT_BINARY_DIR}/effect.d
    DEPENDS shaders/effect.slang sfxc)

target_link_libraries(my_renderer PRIVATE sfx::vk)
```

Targets: `sfx::sfx` (package reader, `ParamWriter`), `sfx::vk`, `sfx::mtl`,
`sfx::wgpu`, `sfx::cook` (the cooker as a library) and `sfx::reload`. If you
link `sfx::cook` or `sfx::reload` into an executable, call
`sfx_copy_slang_runtime(<target>)` for it. On Windows that copies the pinned
Slang DLLs next to the executable, so it doesn't load another Slang from PATH
(a Vulkan SDK ships one). Elsewhere it does nothing.

## sfxc

```text
sfxc [options] <effect.slang>
sfxc --dump <effect.sfxpkg>
sfxc --extract <dir> <effect.sfxpkg>
```

| Option | Meaning |
|---|---|
| `-o`, `--out <file>` | Package to write (default `<input>.sfxpkg`) |
| `--target <list>` | Code targets: any of `spirv,metal,wgsl` (default all; SPIR-V is always cooked) |
| `--json <file>` | Also write the package as JSON (`-` for stdout); `--json-code` adds code sizes and hashes |
| `--depfile <file>` | Make-style list of the files the cook read |
| `-I <dir>`, `-D <name>[=<value>]` | Module search path, preprocessor define |
| `-O<n>` | Slang optimization level 0 to 3 (default 1) |
| `-matrix-layout-column-major` | Column-major matrices in buffers (default row-major, as in Slang) |
| `--sfx-dir <dir>` | Where `import sfx;` is found (default: built in) |
| `--extract <dir> <pkg>` | Write each stage's code to `<entry point>.spv`, `.metal` or `.wgsl` |
| `--version` | Slang version built against and loaded; exits 1 when they differ |

A cook under a Slang other than the one sfxc was built against prints a
warning.

## Platform support

| Platform | Toolchain in CI | Backends | Tested |
|---|---|---|---|
| Linux | GCC | Vulkan | CI: build and unit tests |
| macOS | Apple Clang | Vulkan (MoltenVK), Metal | CI: build and unit tests. Vulkan and Metal render tests run locally (Apple M5, v0.1.0) |
| Windows | MSVC | Vulkan | CI: build and unit tests |
| Web | Emscripten | WebGPU | Through vulkan-shadow-demo's web build in headless Chrome |

CI builds without `sfx_vk` and `sfx_mtl`, so it runs no GPU tests. To check
the WGSL by hand in a WebGPU browser:

```sh
python3 tests/webgpu/build_page.py build/sfxc build/webgpu
python3 -m http.server 8740 -d build/webgpu   # then open http://localhost:8740
```

## Used by

- [vsd-render](https://github.com/bagobor/vsd-render): a Vulkan renderer
  library with point-light shadows, transparency, frosted glass, HDR and
  depth of field. Its shaders are one slang-effects module, and `sfx::vk`
  makes its pipelines.
- [vulkan-shadow-demo](https://github.com/bagobor/vulkan-shadow-demo): the
  demo for vsd-render. Its native build gets slang-effects through
  vsd-render; its [web version](https://bagobor.github.io/vulkan-shadow-demo/)
  runs on `sfx_wgpu`.
- [fxforge](https://github.com/bagobor/fxforge): a game effects editor. It
  renders through `sfx::vk` and reloads its shaders in the editor with
  `sfx::reload`.

Using slang-effects in a public project? Open a pull request to add it here.

## Repository layout

| Path | Contents |
|---|---|
| `shaders/sfx.slang` | The attributes and enums effects import |
| `include/sfx/` | Public headers |
| `src/core/` | Package reader and builder, JSON, `ParamWriter`, WGSL layouts |
| `src/cook/` | The cooker over the Slang API |
| `src/reload/` | `sfx::Reloader` |
| `src/vk/`, `src/mtl/`, `src/wgpu/` | Backends |
| `tools/sfxc.cpp` | Command-line cooker |
| `cmake/Slang.cmake` | Finds or downloads Slang; `sfx_copy_slang_runtime` |
| `tests/` | Golden fixtures, one error fixture per diagnostic, render tests, WebGPU check page |
| `spikes/user-attributes/` | The spike that tested the attribute approach |

## Documentation and status

[docs/DESIGN.md](docs/DESIGN.md) covers the authoring model, the cooker, the
package format, the runtime, and how each milestone was built and checked.

The project is young. Until 1.0, a minor release may change the package
format (version 3 in 0.1.0) or the C++ API; the release notes will say when.
There are no `install()` rules yet, so use FetchContent or `add_subdirectory`.

## License

Licensed under either of

- Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE))
- MIT license ([LICENSE-MIT](LICENSE-MIT))

at your option. Unless you state otherwise, any contribution you submit for
inclusion in slang-effects is dual licensed as above, without additional
terms.

Slang and the test dependency CMake fetches (doctest) keep their own licenses.

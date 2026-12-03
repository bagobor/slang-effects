# slang-effects: design

Status: draft 1, 2026-12-02. Working name; see [Open questions](#13-open-questions).

## 1. Summary

A small library that gives Slang what the Direct3D 9 effect framework gave
HLSL, without its API or its legacy:

- A shader file declares **techniques, passes and render state** next to the
  code, as Slang user attributes.
- An offline **cooker** compiles the file with the Slang API and writes a
  **package**: per pass, the shader code for each target, the render state,
  the vertex inputs it reads, and the descriptor and parameter layout taken
  from reflection.
- A small **runtime** loads packages and hands out plain pipeline descriptions.
  The application creates the pipelines. Optional helpers do that for Vulkan
  and Metal.
- In development, the same cooker runs in-process and **reloads** changed
  shaders.

It does not own a device, buffers, textures or command buffers. It is not a
rendering hardware interface.

## 2. Why

Three of our projects hand-roll the same layer, each differently
(survey of 2026-12-02):

| | vulkan-shadow-demo | fxforge | gamegui |
|---|---|---|---|
| Shader source | Slang, 1 file of 1,485 lines | GLSL, 6 files | GLSL + MSL string + GL GLSL, hand-ported copies |
| Techniques | `[[technique]]` pulled out by a CMake regex, own SPIR-V parser (`ShaderCatalog`) | none | none |
| Pipelines | 13 Vulkan + ~13 WebGPU, state written twice in C++ | 10, `makePipeline` with a `BlendMode` switch | 2 per backend, written once per backend |
| Render state | C++ (`renderer.cpp:1634-2160`) | C++ (`renderer3d.cpp:155-315`) | C++ / Objective-C++ |
| Bindings | hand `[[vk::binding]]` (23), set layouts reflected | hand-written | hand-written |
| Vertex input | C++ table, reflection picks the subset | hand-written per pipeline | hand-written per backend |
| Web | 20 WGSL files, rewritten at run time with regexes (binding doubling, push constant at 200, matrix-column locations) | – | software device |
| Hot reload | no | no | no |

What repeats: state that belongs to a shader lives in C++ far from it; layouts
are written by hand and checked by nothing; every second backend is a copy.

And the WELL client port (welldoners/client, `rendersystemvk` + `tools/fx_split.py`)
already proved that a cooked, data-driven description of passes and state works
on Vulkan, at the cost of carrying D3D9 along.

## 3. Goals and non-goals

Goals:

1. One Slang file is the single source of truth for a pass's code, state and
   layout.
2. Every target from one cook: SPIR-V (Vulkan), MSL (Metal), WGSL (WebGPU).
   The package records the *final* binding numbers for each target, so no
   application rewrites generated code.
3. Layouts come from reflection, never hand-written; push-constant sizes too.
4. Mistakes fail at cook time with a file and line: unknown attributes,
   conflicting state, too many samplers for Metal, a pass missing a stage.
5. Editors can set parameters by name and draw widgets from annotations.
6. Hot reload in development; no Slang library in a shipping build.
7. Small: target well under 5,000 lines for the core, cooker and Vulkan helper.

Non-goals:

- **No D3DX API.** No `SetFloat` + `CommitChanges` per draw, no handles, no
  state blocks, no preshaders, no effect pools.
- **No RHI.** No device, resource or command-buffer abstraction. Compare
  [slang-rhi](https://github.com/shader-slang/slang-rhi) if that is what you
  need.
- **No macro permutations as the main variant mechanism** (see §6.4).
- No runtime compile of shader source in shipping builds.
- No HLSL `.fx` import. Old effects are ported by hand.

## 4. What the WELL port taught, and what it did not

Carries over:

- **Render state as data per pass**, resolved by the library and applied by the
  renderer. WELL's `GfxEffectVK` talks to the renderer only through
  `EffectDeviceVK` (`beginEffectPass` with resolved states). Same split here:
  the package describes, the application applies.
- **Cook offline; ship packages.** WELL's `.fxpkg` meant gameplay never compiles
  source.
- **Metal's 16 samplers per stage** is a hard limit worth checking at cook time,
  not at draw time.
- **Reject unknown attributes.** Slang only warns (E31000) and the code still
  compiles; vulkan-shadow-demo already whitelists attributes for this reason.
- **One writer and one reader.** WELL has the package format twice (Python
  writer `fxpkg.py`, C++ reader `EffectPackage.cpp`). Here both are the same
  C++ code.

Does not carry over (D3D9 baggage that a Slang-native design avoids):

- the implicit-truncation repair loop, the `tex2D`/`sampler2D` rewrites;
- the D3D9 sampler register model and its 1+j / 17+j descriptor slots;
- a column-major CPU copy of every parameter;
- state *expressions* evaluated per pass (D3DX allowed `ZEnable = bShadow`);
- 13-macro permutation directory names.

## 5. Authoring model

A shader imports the library's attribute module:

```slang
import sfx;   // defines the attributes below

struct Material
{
    [UIRange(0.0, 4.0)] [UIName("Glow")] float glow;
    [UIColor]                            float4 tint;
    Texture2D    baseColor;
    SamplerState linear;
};
ParameterBlock<Frame>    frame;     // set 0
ParameterBlock<Material> material;  // set 1

[shader("vertex")]
[Pass("lit")]
VOut litVS(VIn v) { ... }

[shader("fragment")]
[Pass("lit")]
[Blend(BlendPreset.Premultiplied)]
[Depth(DepthTest.LessEqual, false)]   // arguments are positional
[Cull(CullMode.None)]
float4 litPS(VOut i) : SV_Target { ... }
```

Rules:

- `[Pass(name)]` / `[Pass(technique, pass)]` ties entry points into a pass. A
  pass has a vertex and a fragment stage, or one compute stage. One entry point
  may belong to several passes (vulkan-shadow-demo shares vertex stages).
- State attributes may sit on any stage of the pass. Two stages giving the same
  state differently is an error.
- Unstated state takes documented defaults (depth test less, write on, cull
  back, opaque).
- Field annotations (`UIRange`, `UIName`, `UIColor`, `UIHidden`, `UIGroup`) are
  for tools only and never change code.

The spike in `spikes/user-attributes/` shows function attributes with string,
int and enum arguments, field attributes with offsets, and struct attributes,
read back through the Slang API (2026.17), with SPIR-V, MSL and WGSL generated
from the same source. The attributes can be declared in an imported module
(`public` structs), so `import sfx;` works as written above.

### 5.1 Initial attribute set

| Attribute | Arguments |
|---|---|
| `Pass` | technique, pass (default `"main"`), order |
| `Blend` | preset: Opaque, Alpha, Premultiplied, Additive, Multiply |
| `BlendCustom` | srcColor, dstColor, colorOp, srcAlpha, dstAlpha, alphaOp, target index |
| `Depth` | test (Off, Less, LessEqual, Equal, Greater, Always), write, bias, slope bias |
| `Cull` | None, Back, Front; winding |
| `ColorWrite` | mask, target index |
| `Topology` | TriangleList, TriangleStrip, LineList, PointList |
| `Stencil` | later, when a project needs it |
| `UIRange`, `UIName`, `UIColor`, `UIHidden`, `UIGroup` | tool annotations |

These presets cover every blend mode the three projects use today (fxforge's
`BlendMode` {Alpha, Additive, Premultiplied, Multiply}, gamegui's alpha and
additive, vulkan-shadow-demo's alpha, premultiplied refraction and
multiplicative transmittance).

### 5.2 Overrides

Blend and depth often depend on where something is drawn rather than on the
shader. The state in the package is the default. At pipeline creation the
application may pass a `StateOverride` (any subset of fields), so a material
system or a shadow pass can change it without a second shader.

## 6. Cooker

`sfxc` is a command-line tool and a library (`sfx_cook`) over the Slang C++ API.

```
sfxc --target spirv,metal,wgsl --out build/shaders/demo.sfxpkg shaders/demo.slang
```

Steps:

1. Load the module with diagnostics on. E31000 (unknown attribute) and any
   attribute argument that fails to parse are errors.
2. Collect entry points and their attributes; group them into techniques and
   passes; check completeness and state conflicts.
3. For each pass and target: link, generate code, take the layout from
   reflection.
4. Validate against target limits (Metal: 16 samplers, 31 buffers per stage;
   WebGPU default limits; Vulkan push-constant size 128 unless raised).
5. Write the package, plus a JSON dump of it for diffs and golden tests.
6. Emit a depfile from Slang's dependency list, so CMake recooks when an
   imported file changes.

### 6.1 Bindings

Slang assigns bindings; nothing is hand-numbered. Convention, not enforced:
`ParameterBlock` 0 is per frame, 1 per material, 2 per object; small per-draw
data is a push constant (Vulkan), `setBytes` (Metal) or a dynamic uniform
buffer (WebGPU). The package records, per target, each resource's set and
binding *as generated*, including the WGSL combined-sampler split and where
push constants went, so vulkan-shadow-demo's run-time WGSL regexes disappear.

### 6.2 Vertex inputs

Reflection gives each pass's inputs: semantic, location, format. The package
stores them. The application supplies one table describing its vertex buffers
(semantic to buffer, offset, stride). The helper matches the two, as
vulkan-shadow-demo's `vertexAttributesFor` does today. A pass reading an input
the table lacks is an error at pipeline creation.

### 6.3 Parameters

For each parameter block: fields with name, type, offset, size, array stride,
and annotations. The runtime uses this to write fields by name into a CPU
buffer for tools. Rendering code is expected to use matching C++ structs; an
optional generated header (`sfxc --header`) gives them with `static_assert`s on
offsets.

### 6.4 Variants

Variants use Slang's own mechanisms, in this order of preference:

1. **Specialization constants** for cheap runtime switches (one SPIR-V, many
   pipelines).
2. **Link-time constants and generic/interface specialization**, listed in the
   file with `[Variant("name", ...)]` on the module, cooked into separate
   entries of the same package.
3. Preprocessor defines only for platform differences (vulkan-shadow-demo's
   `VSD_NO_MULTIVIEW`), passed on the command line, one package each.

No combinatorial explosion by default: a variant must be listed to be cooked.

## 7. Package format

One file per Slang module. Little-endian, versioned, read with no allocation
beyond the file buffer (offsets into one blob), so it can be memory-mapped.

```
header      magic "SFXP", version, target mask, string pool, sections
techniques  name -> passes
passes      name, stages, state block, vertex inputs, layout ref, per-target code ref
layouts     sets -> bindings (kind, count, stages), push range, per-target binding remaps
params      blocks -> fields (name, type, offset, size, stride, annotations)
code        per target: SPIR-V words / MSL text / WGSL text, entry point names
```

The JSON dump has the same content and is what tests compare.

## 8. Runtime

Library `sfx` (no Slang dependency):

```cpp
auto pkg = sfx::Package::load("demo.sfxpkg");            // or fromMemory
const sfx::PassRec* p = pkg->findPass("lit");            // or technique + pass
p->state;                       // sfx::State: blend, depth, cull, topology
pkg->vertexInputs(*p);          // {semantic, location, scalar, components}
pkg->bindings(*p);              // {name, set, binding, kind, stageMask}
pkg->findBinding(*p, "material.albedo");
pkg->spirv(*pkg->findStage(*p, sfx::Stage::Fragment, sfx::Target::SpirV));

sfx::ParamWriter w(*pkg, *pkg->findBlock("material"));  // by field name
w.set("glow", 2.0f);  w.bytes();                         // upload yourself
```

Optional helpers, each a separate target:

- `sfx_vk`: `VkDescriptorSetLayout`, `VkPipelineLayout` and `VkPipeline` from a
  pass, given formats (dynamic rendering) or a render pass, the vertex table and
  a `StateOverride`. Cache by pass + override + formats.
- `sfx_mtl`: `MTLRenderPipelineDescriptor` and `MTLDepthStencilDescriptor`, the
  vertex descriptor, and a binding table.
- `sfx_wgpu`: later, for vulkan-shadow-demo's web build.

### 8.1 Hot reload

Development builds link `sfx_cook` (and so Slang) and watch each package's
source and dependencies. On change: recook in a worker thread; on success swap
the package and bump `Package::generation()`; on failure keep the old one and
report diagnostics. Applications rebuild pipelines whose generation changed.
Shipping builds load cooked packages and never link Slang
(`libslang-compiler` is 28 MB in 2026.17).

## 9. Migration plans

Order: smallest proof first, then the project with most to delete.

1. **gamegui** (2 pipelines, 3 hand-ported shader copies). Port `gui.vert/frag`
   to one Slang file; Vulkan and Metal read the same package. Proves Metal
   output and the `sfx_mtl` helper. The OpenGL backend keeps its GLSL unless
   Slang's GLSL output is good enough (check, not assumed).
2. **vulkan-shadow-demo** (13 + ~13 pipelines). Replace `ExtractTechniques.cmake`,
   `ShaderCatalog`'s SPIR-V parser, `[[vk::binding]]` numbers, the state code
   in `createPipelines`, the web build's duplicated `PipelineDesc` and its WGSL
   regexes. Success = both builds read the same package and render the same
   offscreen captures as before.
3. **fxforge** (10 pipelines, GLSL). Port to Slang; `BlendMode` becomes a
   `StateOverride` on one pass instead of 4 pipelines written out; the inspector
   draws parameters from `UI*` annotations. Hot reload here first, since it is
   an editor.

The library is "done" for v1 when at least two of these have migrated and
each deleted more code than it gained.

## 10. Milestones

| | Content | Proof |
|---|---|---|
| M0 | Attribute spike | done: `spikes/user-attributes/` |
| M1 | `sfx_cook` + `sfxc` + package + JSON dump; SPIR-V only | done: `tests/golden/`, `tests/errors/` (see §10.1) |
| M2 | `sfx` runtime + `sfx_vk`; headless render test | done: `tests/test_render.cpp` (see §10.2) |
| M3 | MSL + `sfx_mtl`; gamegui migration | gamegui Vulkan and Metal screenshots unchanged |
| M4 | vulkan-shadow-demo migration incl. WGSL | native and web captures unchanged; regexes deleted |
| M5 | Hot reload; fxforge migration | edit-reload test in the editor's `--input` harness |
| M6 | Public release | CI on macOS, Linux (lavapipe), Windows; docs; examples |

### 10.1 M1 as built

- `shaders/sfx.slang` declares the attributes; `include/sfx/package.h` is the
  format (`SFXP` v1: a header of string/range records, then 4-byte aligned
  record sections; stage code is stored once per distinct byte content).
- `sfxc effect.slang [-o pkg] [--json file|-] [--depfile file]`;
  `sfxc --dump pkg` prints any package as JSON.
- Code is SPIR-V 1.3, one composite link per pass. Every binding the code
  declares is checked against what reflection reported (SFX900 if not), and
  per-stage use comes from the code, so unused bindings are not marked.
- Matrices use Slang's default layout. Entry-point `uniform` parameters are
  rejected (SFX202); `UI*` annotations on resources are ignored for now (only
  uniform fields carry them).
- Error codes, each with a fixture in `tests/errors/`:

| Code | Check |
|---|---|
| SFX000 | source cannot be read |
| SFX001 | unknown attribute (Slang E31000 made an error) |
| SFX002 | Slang compile error |
| SFX101 | entry point without `[Pass]` |
| SFX102 | graphics pass without a vertex stage |
| SFX103 | two entry points for one stage of a pass |
| SFX104 | compute mixed with graphics stages |
| SFX105 | stages of a pass state the same thing differently |
| SFX106 | attribute or pass given twice |
| SFX107 | render state on a compute pass |
| SFX108 | blend/write mask for a target the pass does not write |
| SFX111 | attribute argument out of range |
| SFX112 | empty technique or pass name |
| SFX113 | `[Pass]` on a function without `[shader(...)]` |
| SFX114 | module defines no pass |
| SFX201 | loose global uniform |
| SFX202 | entry-point uniform parameter |
| SFX203 | push constants over 128 bytes |
| SFX204 | over 16 samplers in a stage |
| SFX205 | more than one push-constant block |
| SFX206 | unsupported stage or resource type, or a descriptor set above 31 |
| SFX900 | internal: reflection and code disagree |

### 10.2 M2 as built

- `sfx::ParamWriter` (`include/sfx/params.h`) fills a block by field name:
  type and value count must match exactly, arrays take an element index, and
  matrices are given row by row (the order `mul(m, v)` reads). The row stride
  is the element size over the row count, so `float3x3` in a uniform buffer
  (48 bytes) gets 16-byte rows without a format change.
- `sfx::StateOverride` replaces any subset of a pass's `State` when a pipeline
  is made; `setMask` keeps describing what the shader chose.
- `sfx_vk` (`include/sfx/vk.h`, option `SFX_BUILD_VK`) makes set layouts,
  pipeline layouts, shader modules and pipelines, and owns them:
  - Set layouts are per package, not per pass. Globals sit at the same set and
    binding in every pass of a module, stage flags are the union over passes,
    and a binding no pass reads gets all stages. A descriptor set written once
    binds with every pass of the package. Unbounded arrays are refused.
  - Graphics pipelines are cached by pass, resolved state, attachment formats
    (dynamic rendering by default, or a render pass + subpass), samples and the
    vertex table; compute pipelines by pass. Viewport and scissor are dynamic.
  - The application gives one vertex table; attributes match inputs by
    semantic + index or field path, and ones a pass does not read are ignored.
    A missing input or too few color formats is an error naming it.
- Cooking: entry points need `[shader(...)]` as well as `[Pass]`. Without it
  Slang does not see an entry point, so SFX113 and SFX114 now report what was
  silently dropped before.
- `sfx_render_tests` cooks `tests/render/{scene,fill}.slang` with sfxc at build
  time and runs on a real device with the Khronos validation layer (any
  warning or error fails). It draws four quads into 64x64 RGBA8 + D32 — opaque
  textured, depth-tested additive, and an override with depth testing off —
  compares every pixel to an analytic reference (±2) and writes
  `render_scene.ppm` / `render_scene_expected.ppm` into the build directory.
  A compute pass fills a storage buffer. Without a device the tests pass with
  a message unless `SFX_REQUIRE_GPU` is set; `SFX_REQUIRE_VALIDATION` fails
  the run when the layer cannot load. On macOS, Homebrew's layer manifest has
  a bare library name, so ctest sets `DYLD_FALLBACK_LIBRARY_PATH` to the
  loader's directory.
- Verified on MoltenVK 1.4.2 (Apple M5) only; Linux/lavapipe and Windows are
  untested until CI (M6).

### 10.3 M3 plan (not started)

Findings from a first look at gamegui (2026-12-02):

- **Format change.** `BindingRec` holds Vulkan's set and binding only. Metal
  needs its own slot per binding (buffer, texture or sampler index, from
  Slang's Metal reflection), and the push-constant block becomes a buffer
  index for `setBytes`. Bump the package to `SFXP` v2 and store a per-target
  slot table rather than widen `BindingRec` for every target.
- **Vertex buffers share Metal's buffer slots** with uniform buffers.
  `sfx_mtl` places vertex buffer layouts above the highest slot the pass's
  code uses (counting down from 30), and reports a clash.
- **Cook MSL** per stage alongside SPIR-V; extend the cook-time limits (31
  buffers per stage) and add a cross-target test that the layouts agree.
- **`sfx_mtl`**: `MTLRenderPipelineDescriptor`, `MTLDepthStencilDescriptor`,
  the vertex descriptor and a binding table, cached like `sfx_vk`; a headless
  Metal test drawing the same scene as `sfx_render_tests` and comparing to
  the same reference.
- **gamegui** today: `src/guiplatform/vulkan/shaders/gui.{vert,frag}` (GLSL,
  compiled by `compile.sh` into `gui_shaders_spv.h`) and a hand-ported MSL
  copy in `src/guiplatform/metal/renderer_metal.mm`; each backend builds an
  alpha and an additive pipeline. Port both to one `gui.slang` with two
  passes, cooked at build time; work on a branch off gamegui `master`
  (393ddffb). Proof: the control gallery screenshots on Vulkan and Metal are
  unchanged.

## 11. Testing

- Cook fixtures under `tests/fixtures/*.slang`, written for this project only
  (public, no game assets). Each has a golden JSON dump.
- One negative fixture per cook-time error (misspelt attribute, conflicting
  state, missing stage, 17 samplers on Metal, push constant over the limit).
- Cross-target test: the same pass's layout agrees across SPIR-V, MSL and WGSL
  (counts, kinds, block sizes).
- Render tests draw offscreen and compare against reference images, with
  Vulkan validation layers on; lavapipe on Linux CI, Metal on macOS CI.
- A Slang-version test: CI cooks every fixture with the pinned Slang and with
  the latest release, so API or reflection changes show up before an upgrade.

## 12. Risks

| Risk | Mitigation |
|---|---|
| User-attribute reflection is lightly documented and could change | The spike is a CI test; pin Slang; latest-release job warns early |
| WGSL binding remaps differ from what reflection reports | Record what the generated WGSL actually uses (parse its `@binding`s at cook time if needed); M4 proves it against the web build |
| Metal binding model (argument buffers vs direct) differs from Vulkan sets | Start with direct bindings, recorded per target; argument buffers only if a project needs them |
| Scope grows into an RHI | Non-goals in §3; helpers stay optional and thin; review every new type against them |
| Slang compile time hurts hot reload | Reload per module in a worker; measure in M5 |
| Nobody migrates | §9's "done" rule: stop if the first two migrations don't delete code |

## 13. Open questions

1. **Name.** "slang-effects" may read as an official Slang project; something
   of our own is safer. `slangfx` is taken (small repo).
2. **License.** MIT OR Apache-2.0, as with fxforge and verdant?
3. **Pass declaration form.** Attributes on entry points (this draft) or a
   struct per pass with attributes on the struct (keeps state in one place).
   The spike shows struct attributes reflect through `TypeReflection`, so both
   are possible; the question is which reads better.
4. **C API** for other languages, or C++ only for v1?
5. **Compute passes** in v1, or graphics only?
6. Does gamegui's OpenGL backend stay on hand-written GLSL?

## Appendix: references

- WELL client effect port: `client_modern/sources/client/rendersystemvk/`
  (`GfxEffectVK`, `EffectPackage`), `tools/fx_split.py`, `tools/fxpkg.py`,
  `TASKS/port/effects-seam-design.md` (welldoners/client main).
- vulkan-shadow-demo: `cmake/ExtractTechniques.cmake`, `src/vsd/shader_catalog.*`,
  `src/renderer.cpp` `createPipelines`, `src/web/web_renderer.cpp:160-215`
  (branch render-library).
- fxforge: `src/render/renderer3d.cpp:155-315`.
- gamegui: `src/guiplatform/vulkan/renderer_vulkan.cpp:180-298`,
  `src/guiplatform/metal/renderer_metal.mm`.
- Slang user attributes: Slang maintainer's answer in
  [shader-slang/slang discussion 3758](https://github.com/shader-slang/slang/discussions/3758);
  reflection API in `slang.h` (`FunctionReflection::getUserAttributeByIndex`,
  `VariableReflection::getUserAttributeByIndex`, `Attribute::getArgumentValue*`).

# slang-effects: design

Status: draft 1, 2026-12-02. Name, license and API decisions in [§13](#13-decisions).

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
- `sfx_wgpu`: per-pass `BindGroupLayout`s and `PipelineLayout`, shader
  modules, `RenderPipeline`s from formats, the vertex table and a
  `StateOverride`, and bind groups filled by binding name. Written against
  `webgpu_cpp.h` (Emscripten's emdawnwebgpu port, or Dawn). See §10.7.

### 8.1 Hot reload

Development builds link `sfx_reload` (and so Slang): an `sfx::Reloader`
watches a package's source and dependencies. On change: recook in a worker
thread; on success hand the new package over and bump
`Reloader::generation()`; on failure keep the old one and report diagnostics.
Applications rebuild pipelines when `poll()` says a new package arrived
(§10.9).
Shipping builds load cooked packages and never link Slang
(`libslang-compiler` is 28 MB in 2026.17).

## 9. Migration plans

Order: smallest proof first, then the project with most to delete.

1. **gamegui** (2 pipelines, 3 hand-ported shader copies). Not scheduled in
   a milestone. Port `gui.vert/frag` to one Slang file; Vulkan and Metal read
   the same package. The OpenGL backend keeps its GLSL unless Slang's GLSL
   output is good enough (check, not assumed).
2. **vulkan-shadow-demo** (13 + ~13 pipelines). Replace `ExtractTechniques.cmake`,
   `ShaderCatalog`'s SPIR-V parser, `[[vk::binding]]` numbers, the state code
   in `createPipelines`, the web build's duplicated `PipelineDesc` and its WGSL
   regexes. Success = both builds read the same package and render the same
   offscreen captures as before.
3. **fxforge** (about 30 pipelines from 4 GLSL shader pairs plus shadow
   variants). Port to Slang; each of its 7 `BlendMode`s becomes a
   `StateOverride` on one pass instead of a pipeline written out per mode.
   Hot reload here first, since it is an editor. (Drawing the inspector from
   `UI*` annotations was planned here too; it is left out of M5, see §10.8.)

The library is "done" for v1 when at least two of these have migrated and
each deleted more code than it gained.

## 10. Milestones

| | Content | Proof |
|---|---|---|
| M0 | Attribute spike | done: `spikes/user-attributes/` |
| M1 | `sfx_cook` + `sfxc` + package + JSON dump; SPIR-V only | done: `tests/golden/`, `tests/errors/` (see §10.1) |
| M2 | `sfx` runtime + `sfx_vk`; headless render test | done: `tests/test_render.cpp` (see §10.2) |
| M3 | MSL + `sfx_mtl` | headless Metal render matches the Vulkan test's reference; layouts agree across targets |
| M4 | vulkan-shadow-demo migration incl. WGSL | native and web captures unchanged; regexes deleted (step 1, WGSL, done: §10.5; step 2, vsd-render, done: §10.6; step 3, web build on `sfx_wgpu`, done: §10.7) |
| M5 | Hot reload; fxforge migration (plan: §10.8) | done: step 1 `sfx_reload` (§10.9); steps 2–3, fxforge on a package with hot reload in its editor (§10.10) |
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
| SFX206 | unsupported stage or resource type, a descriptor set above 31, or (M3) something Metal cannot place: a combined texture-sampler, an array of resources outside a ParameterBlock, a resource inside a ConstantBuffer |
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

### 10.3 M3 as built

M3 is the Metal target and its helper only; no project migrates in it (gamegui
is unscheduled, see §9).

- **Package v2.** Every target is cooked from one Slang session; SPIR-V is
  always cooked and Metal by default (`CookOptions::targets`, `sfxc --target
  spirv,metal`). Slang checks every target when it loads a module, so a module
  Metal cannot take (a geometry stage) is cooked SPIR-V-only and the cook
  reports the Metal error. `BindingRec` gains `metalIndex` (slot in the
  buffer, texture or sampler table) and `metalOffset` (byte offset in its
  block's argument buffer); `BlockRec` gains `size[target]` and
  `metalBuffer`; `FieldRec` records offset, size and array stride per target,
  because the rules differ (a `float` array has stride 16 in a Vulkan uniform
  buffer and 4 on Metal; `float3` takes 12 or 16 bytes). The reader checks
  every Metal slot against the table it sits in and every offset against its
  block's Metal size.
- **Argument buffers, not direct bindings.** Slang lowers a `ParameterBlock`
  to a Metal 3 tier 2 argument buffer: uniforms inline, then 8-byte handles
  (`MTLResourceID` for textures and samplers, GPU address for buffers). So a
  block is one `setBuffer` on Metal as it is one descriptor set on Vulkan, and
  `ParamWriter(pkg, block, Target::Metal)` fills the whole argument buffer:
  `set()` for uniforms, `setHandle()` (typed wrappers `sfx::mtl::setTexture`
  etc.) for resources. The program layout gives argument buffer members as
  element indices; byte offsets come from re-laying the element type with
  `LayoutRules::MetalArgumentBufferTier2`. Push-constant and ConstantBuffer
  blocks are plain buffer slots (`setBytes` works); globals outside blocks get
  `[[texture(n)]]` / `[[sampler(n)]]` / `[[buffer(n)]]`.
- **What Metal refuses (SFX206):** combined texture-samplers, arrays of
  resources outside a ParameterBlock (Slang 2026.17 emits no slot attribute
  for them), resources inside a ConstantBuffer (they leak to separate slots).
  Each message says to use a ParameterBlock.
- **Entry names.** Slang renames `main` to `main_0` in MSL; the package stores
  `getNameOverride()`.
- **`sfx_mtl`** (`include/sfx/mtl.h`, Objective-C++, ARC, option
  `SFX_BUILD_MTL`, on for Apple): libraries from MSL source (cached per code
  blob), render pipelines cached like `sfx_vk` (pass, resolved state, formats,
  samples, vertex table) and returned as `RenderPipeline` — pipeline state,
  depth-stencil state, cull, winding, depth bias and primitive, applied to an
  encoder in one call. Compute pipelines check the pass's thread group against
  the device limit. `bindBuffer/bindBytes/bindTexture/bindSampler` take a
  parameter name and set it in every stage of the pass that reads it; a
  resource inside an argument buffer is refused with a pointer to
  `ParamWriter`. `renderStages()` gives the stages for `useResource`.
- **Vertex buffers** take buffer slots from the top: binding n is slot 30 − n
  (`vertexBufferSlot`), attribute index = the input's location. A pipeline
  whose vertex slots reach a parameter slot fails with the slot named.
- **Clip space.** Metal's NDC y points up, Vulkan's down; the shaders are
  identical and the application flips y in its projection for one of them
  (the test negates row 1 of `toClip`). Window-space winding then agrees.
- **Proof.** `sfx_mtl_tests` (ctest sets `MTL_DEBUG_LAYER=1` and
  `MTL_SHADER_VALIDATION=1`) draws the same four quads as
  `sfx_render_tests`, compares against the shared reference in
  `tests/render/scene_reference.h` and writes `render_scene_mtl.ppm`; runs
  `fill.slang` through an argument buffer holding a device buffer's address;
  and builds a Metal pipeline for every pass of every cook fixture. The
  render-test reference failing with an unflipped `toClip` was checked by hand.
- Verified on an Apple M5 (macOS 27) only.

### 10.4 M4 plan

M4 is three steps, each one landing on its own:

1. **WGSL target in the cooker** (this repo). Package v3 records, per
   binding, the WGSL `@group`/`@binding` Slang generated (read from the WGSL
   program layout, then checked against the declarations in the generated
   text), WGSL field layouts and block sizes. What Slang 2026.17 gets wrong
   is the cooker's job, not the application's:
   - push constants come out as a bare `var<uniform>` with no binding and an
     std430 struct. The cooker gives them `@group(G) @binding(0)`, where G is
     one past the highest group the package uses, and records it on the
     block; the application feeds them from a dynamic-offset uniform buffer.
     A push-constant block whose layout is not a valid WGSL uniform buffer
     (an array with a stride that is not a multiple of 16) is an error;
   - a combined sampler inside a `ParameterBlock` crashes slangc's WGSL
     back end, and a matrix vertex input becomes one `mat4x4` location,
     which WGSL forbids. Both are SFX206 on WGSL, as combined samplers
     already are on Metal: one rule, "a Texture and a SamplerState", for
     every target but SPIR-V;
   - WGSL's uniformity analysis rejects derivatives in branches SPIR-V and
     MSL accept; the cooker prepends `diagnostic(off, derivative_uniformity)`
     so the same source compiles everywhere.
   Proof: golden JSON with WGSL layouts, a cook test that every generated
   declaration is one the package records, and every fixture's WGSL compiled
   and given a pipeline by a browser's WebGPU (Chromium/Dawn), since no WGSL
   validator ships with the build.
2. **vsd-render shaders and Vulkan renderer.** `vsd.slang` moves from
   `[[technique]]` and `[[vk::binding]]` to `[Pass]` and per-frame/per-
   material `ParameterBlock`s with separate textures and samplers (the
   multiview and no-multiview variants become two cooks of one file with a
   define). `ShaderCatalog`, `ExtractTechniques.cmake` and the state code in
   `createPipelines` give way to `sfx::vk::Effect`. Built after vsd-render's
   PR 1 (scene draw hook), since both touch the renderer.
3. **The demo's web build** reads the same `.sfxpkg`: its regexes and its
   `PipelineDesc` go; bind group layouts and pipelines come from the
   package, through a thin `sfx_wgpu` helper (webgpu.h, the subset
   emdawnwebgpu exposes) if the code it saves is worth one.

Proof for steps 2 and 3: the demo's deterministic `--frames/--screenshot`
captures, native and web, byte-identical (or, where a sampler split changes
filtering, diffed and explained) before and after.

### 10.5 M4 step 1 as built

The cooker writes WGSL next to SPIR-V and MSL (`sfxc --target` defaults to
all three); the package is version 3.

- Each binding records its WGSL `[group, binding]` and the declaration type
  the generated text uses (`"uniform"`, `"storage, read"`, `"sampler"`,
  `"texture_2d<f32>"`, `"texture_storage_2d<rgba32float, write>"`…), which
  is all a `GPUBindGroupLayoutEntry` needs. Blocks record their WGSL binding
  and size (rounded up to 16), fields their WGSL offset and size. The cooker
  reads the declarations back from every generated stage and checks them
  against the layout; a disagreement is SFX900.
- A parameter a pass does not read is missing from that pass's WGSL. Its
  type is taken from a pass that declares it, so one bind group layout
  serves every pass that shares a `ParameterBlock`.
- Push constants get `@binding(0) @group(G)`, G one past the highest group
  in the package (SFX206 when that is 4 or more). Their struct is std430
  with `@align`, which agrees with the reflected offsets; an array with a
  stride that is not a multiple of 16, or a nested struct not on a 16-byte
  offset, is SFX206 (`wgsl_push_array`, `wgsl_push_struct`).
- SFX206 on WGSL: combined samplers (checked before any code is generated:
  slangc crashes on one in a `ParameterBlock`), arrays of resources
  (`wgsl_resource_array`: WGSL has no `binding_array` in WebGPU), and matrix
  vertex inputs (`wgsl_matrix_input`). A fixture can say `// targets:
  spirv,metal` to be cooked without WGSL (`compute.slang` keeps its texture
  array that way).
- Min and Max blend operations store factors One: Vulkan and Metal ignore
  them there, WebGPU requires One.
- `diagnostic(off, derivative_uniformity);` heads every WGSL stage.
- `sfxc --extract <dir> <pkg>` writes each stage's code to a file.

Proof: golden JSON with the WGSL records; error fixtures for each rule; and
`tests/webgpu/`, a page built from the cooked fixtures that, in a browser's
WebGPU, compiles every WGSL module, creates every pass's pipeline with bind
group layouts made only from the package, and draws `scene.slang` with the
same draws as the Vulkan and Metal tests. In Chromium (Dawn, Metal back end)
all 30 checks pass and all 4096 pixels match the reference. The page is run
by hand; a headless browser in CI is for M6.

### 10.6 M4 step 2 as built

vsd-render (branch `sfx-effects`, on its main after PR 1) cooks `vsd.slang` with
sfxc and builds every pipeline through `sfx::vk::Effect`. `ShaderCatalog`,
`ExtractTechniques.cmake`, the `[[vk::binding]]` numbers and the blend, depth,
cull and write-mask code in `createPipelines` are gone; descriptor writes name
their binding (`bindingOf("frame.shadowCube")`). Three sets: `frame`,
`material`, and `shadowPass` (the shadow passes' matrices).

What it changed here:

- The push constant range is package-wide, like the set layouts. Vulkan's
  "compatible for set N" compares push ranges too, so with per-pass ranges a
  switch between a pass that reads the push block and one that does not
  (the shadow pass and the scene pass) disturbed bound sets.
- A pipeline declares only the vertex bindings its pass's attributes read.
- `sfxc -O<n>` (default 1, as before) and `-matrix-layout-column-major`.
  The second is not cosmetic: in Slang 2026.17 `column_major float4x4 m[48]`
  in a uniform block comes out ColMajor in SPIR-V while a single
  `column_major float4x4` comes out RowMajor (Slang's swapped naming), so
  per-member keywords transposed the shadow matrices. The global mode gives
  both the same layout, as slangc's flag did in vsd-render's old build.

Proof: the demo's 20 deterministic `--frames/--screenshot` captures (shadows
multiview and not, depth prepass, MSAA 1 and 4, frosted and refraction,
transparency, textures, material variants, depth of field and its debug view,
eight lights, the glTF helmet) are byte-identical before and after, and the
Khronos validation layer reports nothing in strict mode. With package-wide set
layouts the fragment stage sees 18 sampled images; the renderer refuses a
device below that instead of failing later (Apple and desktop GPUs are well
above it; Vulkan only guarantees 16).

### 10.7 M4 step 3 as built

vulkan-shadow-demo's web build (branch `web-sfx`) cooks `vsd.slang` with sfxc
(`--target wgsl -DVSD_WEB -DVSD_NO_MULTIVIEW`, a host sfxc built on the way by
an ExternalProject) and makes every pipeline and bind group through
`sfx::wgpu::Effect`. Its WGSL renumbering regexes, its per-entry slangc loop,
its `PipelineDesc` and the blend, write-mask, depth and culling code are gone.

`sfx_wgpu` (new, `SFX_BUILD_WGPU`, off by default):

- Layouts are per pass and hold only the bindings the pass's code reads.
  One ParameterBlock's whole group would go over WebGPU's per-stage limits
  (16 sampled textures) where each pass is well inside them. A group below
  the highest one a pass reads is an empty layout, and needs an empty bind
  group set; `bindGroup()` makes one.
- The push block is a uniform buffer at its WGSL group with a dynamic offset:
  one bind group over a buffer of blocks, the offset picks a draw's.
- Entries come from `BindingRec::wgslType`, parsed by `sfx::parseWgslType`
  (core, no WebGPU dependency, unit tested). A multisampled float texture is
  UnfilterableFloat; `setSampleType()` says so for a non-filterable one
  (a Depth32Float view read with `textureLoad`).
- `renderPipeline()` matches vertex attributes by name or semantic, as
  `sfx::vk` does, declares vertex buffers up to the highest one read, gives
  colour targets past the pass's own a write mask of zero, and caches by
  pass, state, formats and attributes.

A cooker fix it needed: slangc's WGSL puts the wrong `@location`s on a nested
vertex-input struct that follows a gap in locations (the instance matrix
columns after a skipped normal in the shadow pass: `col1` lands on the free
location 1). Reflection and SPIR-V are right. The cooker now rewrites the
vertex entry point's locations to the reflected ones, and fails the cook if
the counts disagree.

Proof: 14 web captures (MSAA 1 and 4, frosted with and without refraction,
transparency, textures, materials, variants, depth of field with MSAA 1 and 4,
frosted, its debug view, eight lights, the glTF helmet) in headless Chrome
are byte-identical to the regex build's. The native build is untouched.

One package for both builds would need `__target_switch` in place of the
`VSD_WEB` define and a per-pass target restriction; two cooks of one file are
simpler for now.

### 10.8 M5 plan

M5 is hot reload in this repo and fxforge on slang-effects, in three steps.
It starts once fxforge's PR 9 (vsd-render as the viewport backend) is merged,
since that PR adds the shadow pipelines and the blit the port has to cover.

What fxforge has today (main plus PR 9): `Renderer3D::makePipeline` builds
every pipeline by hand from four GLSL pairs (`line`, `mesh`, `particle`,
`particle_mesh`) compiled to SPIR-V headers by `glslangValidator`: a line
pipeline, a ground depth pass, mesh opaque and depth-only, 7 blend modes
times mesh, particle and mesh particle, a solid mesh-particle pipeline, and
with PR 9 two shadow casters (multiview and not, chosen by a separate vertex
shader) and the vsd backend's blit. Blend, depth, culling and write masks are
a `switch` over `BlendMode` plus the magic values -1 (opaque) and -2 (depth
only). Push constants are C++ structs (`MeshPush`, `ParticlePush`, 128
bytes). There is no shader hot reload.

1. **Hot reload in slang-effects.** A new library `sfx_reload` (needs
   `sfx_cook`, so Slang; `SFX_BUILD_RELOAD`, on with the cooker) with one
   class:
   ```cpp
   sfx::Reloader r(cookOptions);         // cooks once, synchronously
   const sfx::Package& p = r.package();  // the last good one (as built: a pointer, §10.9)
   if (auto change = r.poll()) {         // main thread, once a frame
       // change->package: new, or nullopt and change->errors on failure
   }
   ```
   It watches the source and every file in `CookResult::dependencies` by
   modification time (polled from a worker thread, no new dependency, no
   platform watcher API), recooks on the worker, and hands the result over in
   `poll()`. A failed cook keeps the last good package and reports its
   diagnostics once per change. `generation()` counts good packages.
   Applications rebuild their `sfx::vk::Effect` (after waiting for the GPU)
   from the new package; `Effect` needs no reload code of its own.
   Proof: a unit test (no GPU) that cooks a temporary `.slang`, edits a blend
   attribute and an imported module, sees a new package with the new state,
   then writes a syntax error and gets diagnostics and the old package.
2. **fxforge on a package.** The four shader pairs and PR 9's shadow shaders
   become one `fx.slang` with techniques `line`, `mesh`, `particle`,
   `particleMesh`, `meshShadow`, `particleMeshShadow` and `blit`; multiview is
   a second cook with a define, as in vsd-render. `BlendMode`, opaque and
   depth-only become a table of `StateOverride`s on the one pass each
   technique has, and `Renderer3D`'s pipelines come from `sfx::vk::Effect`
   with its render pass and subpass. `MeshPush` and `ParticlePush` stay C++
   structs; at load the renderer checks their size against the package's push
   block. sfxc cooks at build time (vsd-render pinned at 7bbd69c or later
   already brings slang-effects in); `glslangValidator`, the SPIR-V headers
   and `makePipeline`'s state code go.
   Proof: fxforge's `--frames/--screenshot` captures of the sample effects
   (every blend mode, mesh and particle shading modes, mesh particles, the
   classic and vsd backends, shadows multiview and not) byte-identical before
   and after, or diffed and explained where Slang's code differs from
   glslang's; its tests pass; the validation layer reports nothing; and the
   port deletes more lines than it adds.
3. **Hot reload in the editor.** Development builds (`FXFORGE_HOT_RELOAD`,
   on by default, off for a release build so it never links Slang) cook
   `fx.slang` in process through `sfx::Reloader`. On a new package the editor
   waits for the GPU, rebuilds the effect and pipelines, and draws on; on a
   failure it keeps the old pipelines and shows the diagnostics in the
   editor. `--shader-dir <dir>` points it at a copy of the shaders.
   Proof: an edit-reload test in the `--input` harness: start on a temporary
   copy of `fx.slang`, change a colour in the particle fragment shader, the
   next capture differs where particles are; write a syntax error, the
   capture is unchanged and the error text is on screen.

Out of M5: the inspector drawn from `UI*` annotations. fxforge's parameters
are effect-track fields in C++ (`fx::Track`, saved in its effect files), not
shader parameters, so there is nothing for annotations to describe yet.
Metal and WebGPU builds of fxforge are not planned either.

### 10.9 M5 step 1 as built

`sfx_reload` (`include/sfx/reload.h`, `src/reload/reload.cpp`; option
`SFX_BUILD_RELOAD`, on, only built with the cooker) is one class, a little
different from the plan's sketch:

```cpp
sfx::Reloader r(cookOptions);             // cooks once, synchronously
if (!r.package()) report(r.errors());     // null until a cook succeeds
if (auto change = r.poll()) {             // caller's thread, once a frame
    if (change->ok) rebuild(*r.package()); // generation() went up
    else report(change->errors);           // package() is the old one
}
```

- `package()` is a pointer, null while no cook has succeeded (a broken source
  at startup still makes a reloader that recovers on the next good save). It
  stays valid until the next `poll()`/`wait()` that returns ok.
- `wait(timeout)` blocks for the next finished cook; tests and harnesses use
  it instead of sleeping.
- `options.source` is ignored: a reloader always reads `options.path`.
- Files are compared by modification time and size, polled every `interval`
  (100 ms by default) on a worker thread with `std::filesystem` only. A change
  is cooked once the files have stayed the same for one interval, so an
  editor saving in several writes is cooked once. A missing source (an editor
  replacing it) is waited for; a missing import is a change, so deleting a
  module and its import still cooks. Coarse file times (HFS+, FAT, network
  shares) can hide a same-size edit within one tick.
- The watch list is the source plus `CookResult::dependencies`, canonicalized.
  A cook that fails in an import lists nothing, so after a failure the old
  list stays and every `.slang` file next to the source and in `includeDirs`
  is watched too: fixing a broken import is seen, even one that was broken
  at startup.
- A file that joins the list is stamped after the cook; if it was modified
  after the cook began it is left unstamped, so a save during the cook is not
  lost.
- If cooks finish faster than `poll()` is called, only the latest is handed
  over.
- `sfx::cook()` now takes a process-wide mutex: Slang's global session is
  shared and not thread-safe, and the reloader cooks off the caller's thread.

Proof: `tests/test_reload.cpp` (in `sfx_tests`, no GPU) cooks a temporary
`main.slang` that imports `tint.slang`, then changes `[Blend(Opaque)]` to
`Alpha` (new package, blending on), grows the imported struct (the block goes
from 16 to 32 bytes), writes a syntax error (errors, generation unchanged,
the old package still there, reported once), and restores both files (a good
package again). A second case starts from a broken source and recovers; a
third starts with a broken import and recovers when only the module is fixed,
then deletes the module and its import. They passed 8 runs in a row on macOS.

### 10.10 M5 steps 2–3 as built

Step 2 is fxforge PR 13 (merged as fc1923a), step 3 is fxforge PR 16 (merged
as ad48134). Where they differ from the plan:

- **Two packages, not one.** The vsd backend's blit is `blit.slang`, cooked
  on its own, because its set 0 differs from the rest. Everything else is
  `fx.slang`.
- **Multiview casters are techniques.** `meshShadowMV` and
  `particleMeshShadowMV` sit next to `meshShadow` and `particleMeshShadow`.
  The second cook, `fx_single` (`-DFX_NO_MULTIVIEW`), leaves the multiview
  techniques out, for devices without multiview. `FXFORGE_NO_MULTIVIEW=1`
  forces that path on any machine.
- **One push block for two structs.** A package has one push block, so
  `MeshPush` and `ParticlePush` share its 128 bytes, and the shaders read
  either layout from it. The renderer checks at load that both fit.
- **Packages are embedded.** CMake runs sfxc at build time and turns each
  package into a C header (`cmake/EmbedFile.cmake`). fxforge declares
  slang-effects before vsd-render, so both use fxforge's pin.
- **Reload keeps the start-up layouts.** Descriptor sets were allocated with
  the first package's set layouts, so a reload only remakes pipelines. A new
  package whose merged bindings or push range differ is refused with a
  message telling the user to restart. So is one that cannot make a pipeline.
  The old pipelines draw on in both cases.
- **When the editor cooks.** Interactive runs cook the first time on a worker
  thread, so start-up doesn't wait. Timed runs (`--frames`, `--screenshot`,
  `--headless`) use the embedded packages unless `--shader-dir` is given, and
  scripted runs take a change only at a `reload` step. The editor polls
  `sfx::Reloader` once a frame, before recording anything.
- **Windows.** fxforge's Windows CI cooked with whichever `slang-compiler.dll`
  Windows found first, most likely the Vulkan SDK's. slang-effects PR 1
  (7824fc2) added `sfx_copy_slang_runtime(<target>)`, which copies the pinned
  SDK's DLLs and standard module next to an executable, plus `sfxc --version`
  and a test that the loaded Slang is the one the cooker was built against.
  fxforge PR 18 pins 7824fc2 and calls the helper for its editor.

Proof, step 2: the five samples, each also forced into all seven blend modes,
on both backends, with multiview on and off: 100 captures compared with the
GLSL build. 87 are byte-identical and 13 differ in one or two pixels by 1/255
(both builds are deterministic, so this is Slang and glslang rounding
differently). No validation messages in 20 runs. The port deleted more lines
than it added (+983 / −1,024).

Proof, step 3: the `shader_reload` ctest (with `-DFXFORGE_RENDER_TESTS=ON`)
starts the editor headless on a copy of `fx.slang`, turns the sprite colour
red and reloads (about 2,650 pixels in the middle of the viewport change),
then writes a syntax error (the middle is unchanged and the error is listed
in the viewport). Checked by hand on macOS with validation on, both backends,
multiview on and off. CI doesn't run the render tests, so `shader_reload`
runs only locally.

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
| Metal binding model (argument buffers vs direct) differs from Vulkan sets | M3 uses Slang's tier 2 argument buffers for ParameterBlocks (one per block, like a descriptor set) and direct slots for everything else; needs Metal 3 GPUs |
| Scope grows into an RHI | Non-goals in §3; helpers stay optional and thin; review every new type against them |
| Slang compile time hurts hot reload | Reload per module in a worker; measure in M5 |
| Nobody migrates | §9's "done" rule: stop if the first two migrations don't delete code |

## 13. Decisions

Settled 2026-12-02:

1. **Name: slang-effects**, kept knowingly. The README says it is not an
   official Slang project. Code names stay `sfx::`, `sfxc`, `.sfxpkg`.
2. **License: MIT OR Apache-2.0**, as with fxforge, verdant and vsd-render.
3. **Pass declaration: attributes on entry points**, as built. State sits
   next to the code it affects, one function can join several passes, and
   SFX105 catches stages of a pass that disagree. A struct-per-pass form is
   not planned.
4. **API: C++ only for v1.** The package is plain fixed-size records, so a C
   API (or other language readers) can come later without a format change.
5. **Compute passes are in v1**: built in M2 (Vulkan) and M3 (Metal).

Still open:

6. Does gamegui's OpenGL backend stay on hand-written GLSL? Decided when the
   gamegui migration is scheduled (§9).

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

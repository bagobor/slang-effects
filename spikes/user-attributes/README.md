# Spike: Slang user attributes reach reflection

Question: can a Slang file carry pass and render-state declarations as user
attributes, and can a tool read them back through Slang's in-process API?

Answer, with Slang 2026.17 on macOS arm64 (2026-12-02): **yes**.

```
c++ -std=c++17 probe.cpp -I$SLANG/include -L$SLANG/lib -lslang-compiler \
    -Wl,-rpath,$SLANG/lib -o probe && ./probe
```

Output:

```
entry points defined: 2
  vsMain: 1 attrs
    [Pass] str=lit str=base int=0
  psMain: 3 attrs
    [Pass] str=lit str=base int=0
    [Blend] int=2
    [Depth] int=1 int=0
  param material kind=11
    field glow offset=0 attrs=1
    [UIRange] float=0 float=4 str=Glow
    field tint offset=16 attrs=0
  spirv[0] 368 bytes
  spirv[1] 672 bytes
```

- Function attributes: string, int and enum arguments (an enum arrives as its
  integer value).
- Field attributes inside a `ParameterBlock` struct, with the field's offset.
- Code generation is unaffected. The same source compiled to SPIR-V, Metal
  and WGSL (target swapped in `TargetDesc`: 564/499 bytes of Metal, 258/417
  bytes of WGSL).
- A misspelt attribute (`[Blnd(...)]`) gives `warning[E31000]: unknown
  attribute` with a file and line. The cooker must treat E31000 as an error.

`imported/` repeats the probe with the attributes declared in a separate
module (`sfx.slang`, `public` structs) that the shader imports, and adds an
attribute on a struct. Same results, plus:

```
  struct LitPass: 1 attrs
    [PassState] str=lit int=1
```

A function may repeat an attribute: with `[Pass("lit", "base", 0)]` and
`[Pass("shadow", "main", 0)]` on the same entry point, both come back in order.

(The struct was found with `ProgramLayout::findTypeByName`; the probe also declares a dummy
`ConstantBuffer<LitPass>`, not yet checked whether that is needed).

vulkan-shadow-demo's `cmake/ExtractTechniques.cmake` says these attributes do
not reach `slangc`'s SPIR-V or reflection JSON, which is why it extracts
`[[technique]]` with a regex. That was not re-checked here. Either way, the
in-process API has them, so the regex is no longer needed.

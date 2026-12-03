// sfx package: the cooked form of one Slang module.
//
// A package is one little-endian blob. Every section is an array of
// fixed-size records of 32-bit values; strings are {offset, size} into a
// string pool. Nothing needs fixing up after load, so a package can be read
// straight from a file buffer or a memory map. Package::fromMemory validates
// every range, index and enum before handing out records, because a package
// file is untrusted input.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfx {

inline constexpr uint32_t kMagic = 0x50584653;  // "SFXP"
inline constexpr uint32_t kVersion = 3;
inline constexpr uint32_t kMaxColorTargets = 8;
// Highest descriptor set number + 1 a package may use (Vulkan devices give
// at least 4 and at most a few dozen; the reader refuses anything above).
inline constexpr uint32_t kMaxDescriptorSets = 32;
inline constexpr uint32_t kNone = 0xFFFFFFFFu;

// ------------------------------------------------------------------ enums
// Values are stored in packages; append only.

enum class Target : uint32_t { SpirV = 0, Metal = 1, Wgsl = 2 };
inline constexpr uint32_t kTargetCount = 3;
inline constexpr uint32_t targetBit(Target t) { return 1u << static_cast<uint32_t>(t); }
inline constexpr size_t targetIndex(Target t) { return static_cast<size_t>(t); }
// Metal's buffer argument table has 31 entries (0..30).
inline constexpr uint32_t kMetalBufferSlots = 31;
inline constexpr uint32_t kMetalTextureSlots = 128;
inline constexpr uint32_t kMetalSamplerSlots = 16;
// WebGPU's default maxBindGroups.
inline constexpr uint32_t kWgslGroups = 4;

enum class Stage : uint32_t { Vertex = 0, Fragment = 1, Compute = 2 };
inline constexpr uint32_t kStageCount = 3;
inline constexpr uint32_t stageBit(Stage s) { return 1u << static_cast<uint32_t>(s); }

enum class BlendFactor : uint32_t {
    Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor,
    SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha,
};
enum class BlendOp : uint32_t { Add, Subtract, ReverseSubtract, Min, Max };
enum class CompareOp : uint32_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class CullMode : uint32_t { None, Front, Back };
enum class FrontFace : uint32_t { CounterClockwise, Clockwise };
enum class Topology : uint32_t { TriangleList, TriangleStrip, LineList, LineStrip, PointList };

enum class BlendPreset : uint32_t { Opaque, Alpha, Premultiplied, Additive, Multiply };

enum class ScalarType : uint32_t {
    None, Struct, Bool, Int32, UInt32, Float32, Float16, Int16, UInt16, Int64, UInt64, Float64,
};

enum class BindingKind : uint32_t {
    UniformBuffer,          // ConstantBuffer<T>, or a ParameterBlock's own uniforms
    SampledTexture,         // Texture*
    StorageTexture,         // RWTexture*
    Sampler,                // SamplerState
    CombinedTextureSampler, // Sampler2D etc.
    StorageBuffer,          // RWStructuredBuffer, RWByteAddressBuffer
    ReadOnlyStorageBuffer,  // StructuredBuffer, ByteAddressBuffer
};

// Size of the Metal argument table a binding of this kind sits in.
inline constexpr uint32_t metalSlots(BindingKind k) {
    switch (k) {
    case BindingKind::Sampler: return kMetalSamplerSlots;
    case BindingKind::SampledTexture:
    case BindingKind::StorageTexture:
    case BindingKind::CombinedTextureSampler: return kMetalTextureSlots;
    default: return kMetalBufferSlots;
    }
}

enum class BlockKind : uint32_t { ParameterBlock, ConstantBuffer, PushConstant };

enum class AnnotationKind : uint32_t { UIRange, UIName, UIColor, UIHidden, UIGroup };

// Bits of State::setMask: which state the source stated explicitly. A
// StateOverride only replaces fields; the mask lets tools show which
// values came from the shader and which are defaults.
namespace stateBits {
inline constexpr uint32_t Blend0 = 1u << 0;       // + target index, 8 bits
inline constexpr uint32_t ColorWrite0 = 1u << 8;  // + target index, 8 bits
inline constexpr uint32_t Depth = 1u << 16;
inline constexpr uint32_t DepthBias = 1u << 17;
inline constexpr uint32_t Cull = 1u << 18;
inline constexpr uint32_t FrontFace = 1u << 19;
inline constexpr uint32_t Topology = 1u << 20;
}  // namespace stateBits

// ------------------------------------------------------------------ records

struct Str { uint32_t offset = 0, size = 0; };
struct Range { uint32_t offset = 0, count = 0; };

struct BlendTarget {
    uint32_t enable = 0;
    BlendFactor srcColor = BlendFactor::One, dstColor = BlendFactor::Zero;
    BlendOp colorOp = BlendOp::Add;
    BlendFactor srcAlpha = BlendFactor::One, dstAlpha = BlendFactor::Zero;
    BlendOp alphaOp = BlendOp::Add;
    uint32_t writeMask = 0xF;  // R=1 G=2 B=4 A=8
};

struct State {
    BlendTarget targets[kMaxColorTargets];
    uint32_t depthTest = 1;
    CompareOp depthCompare = CompareOp::Less;
    uint32_t depthWrite = 1;
    float depthBiasConstant = 0.f, depthBiasSlope = 0.f;
    CullMode cull = CullMode::Back;
    FrontFace frontFace = FrontFace::CounterClockwise;
    Topology topology = Topology::TriangleList;
    uint32_t setMask = 0;
};

// Blend state for a preset. Matches fxforge's BlendMode definitions.
BlendTarget blendPreset(BlendPreset preset);

// Replaces any subset of a pass's state when a pipeline is made: the package
// holds the shader's defaults, the application decides where a pass draws
// (a material system's blend mode, a shadow pass's bias). Unset fields keep
// the package's value.
struct StateOverride {
    std::optional<BlendTarget> targets[kMaxColorTargets];
    std::optional<bool> depthTest;
    std::optional<CompareOp> depthCompare;
    std::optional<bool> depthWrite;
    std::optional<float> depthBiasConstant, depthBiasSlope;
    std::optional<CullMode> cull;
    std::optional<FrontFace> frontFace;
    std::optional<Topology> topology;

    State apply(State s) const;
};

struct Header {
    uint32_t magic = kMagic;
    uint32_t version = kVersion;
    uint32_t targetMask = 0;   // bit per Target
    uint32_t fileSize = 0;
    Str source;                // name of the cooked module/file
    Range strings;             // bytes
    Range code;                // bytes
    Range techniques, passes, stages, vertexInputs, bindings, blocks, fields, annotations;
};

struct TechniqueRec {
    Str name;
    uint32_t passFirst = 0, passCount = 0;  // contiguous in passes
};

struct PassRec {
    Str name;
    uint32_t technique = 0;
    uint32_t stageFirst = 0, stageCount = 0;              // one per stage per target
    uint32_t vertexInputFirst = 0, vertexInputCount = 0;
    uint32_t bindingFirst = 0, bindingCount = 0;
    uint32_t pushConstantBlock = kNone;                   // index into blocks
    uint32_t pushConstantStages = 0;                      // stage bits
    uint32_t colorTargets = 0;                            // fragment outputs
    uint32_t threadGroup[3] = {0, 0, 0};                  // compute only
    State state;
};

struct StageRec {
    Stage stage = Stage::Vertex;
    Target target = Target::SpirV;
    Str entryPoint;     // name in the generated code
    Range code;         // bytes, into Header::code
};

struct VertexInputRec {
    Str name;           // dotted field path, e.g. "v.position"
    Str semantic;       // may be empty
    uint32_t semanticIndex = 0;
    uint32_t location = 0;
    ScalarType scalar = ScalarType::Float32;
    uint32_t components = 4;
};

// Where a parameter sits differs per target:
// - SPIR-V: descriptor set and binding.
// - Metal: a ParameterBlock is an argument buffer; its uniforms and its
//   resources' handles (MTLResourceID / GPU address, 8 bytes each) live in
//   it at metalOffset. Anything else has its own slot, metalIndex, in the
//   buffer, texture or sampler table its kind uses. A ParameterBlock's own
//   binding ("material") has metalIndex = the argument buffer's buffer slot.
// - WGSL: @group and @binding as generated, which can differ from SPIR-V's
//   set and binding.
struct BindingRec {
    Str name;           // "material.baseColor" for a block member
    uint32_t set = 0, binding = 0;
    BindingKind kind = BindingKind::UniformBuffer;
    uint32_t count = 1; // array size; 0 = unbounded
    uint32_t stageMask = 0;  // stages whose code uses it
    uint32_t block = kNone;  // owning block, if any
    uint32_t metalIndex = kNone;   // slot in the kind's argument table
    uint32_t metalOffset = kNone;  // byte offset in the block's argument buffer
    uint32_t wgslGroup = kNone, wgslBinding = kNone;
    // What a WebGPU bind group layout entry needs, as the WGSL declares it:
    // "uniform", "storage", "storage, read", "sampler", "sampler_comparison",
    // or a texture type ("texture_2d<f32>", "texture_depth_cube_array",
    // "texture_storage_2d<rgba8unorm, write>"). Empty if no stage uses it.
    Str wgslType;
};

struct BlockRec {
    Str name;           // variable name
    Str typeName;       // element struct name
    BlockKind kind = BlockKind::ParameterBlock;
    uint32_t set = kNone;      // ParameterBlock / ConstantBuffer
    uint32_t binding = kNone;  // its uniform buffer, kNone if it has no uniforms
    // Bytes per target: the uniform buffer (SPIR-V), or the whole argument
    // buffer including resource handles (Metal ParameterBlock). 0 for a
    // target the package was not cooked for.
    uint32_t size[kTargetCount] = {};
    uint32_t metalBuffer = kNone;  // buffer slot on Metal
    // WGSL uniform buffer. A push-constant block is a uniform buffer there,
    // at one group past the package's highest (fed with a dynamic offset).
    uint32_t wgslGroup = kNone, wgslBinding = kNone;
    uint32_t fieldFirst = 0, fieldCount = 0;
};

// Uniform layout rules differ per target (an array of float has a 16-byte
// stride in a Vulkan uniform buffer and 4 on Metal; float3 takes 12 or 16
// bytes), so every field records its place for each target.
struct FieldLayout {
    uint32_t offset = 0, size = 0, arrayStride = 0;
};

struct FieldRec {
    Str name;           // dotted path inside the block
    ScalarType scalar = ScalarType::Float32;
    uint32_t rows = 1, cols = 1;
    uint32_t arrayCount = 0;  // 0 = not an array
    FieldLayout layout[kTargetCount];
    uint32_t annotationFirst = 0, annotationCount = 0;

    const FieldLayout& at(Target t) const { return layout[targetIndex(t)]; }
};

struct AnnotationRec {
    AnnotationKind kind = AnnotationKind::UIName;
    Str text;
    float a = 0.f, b = 0.f;
};

// ------------------------------------------------------------------ reader

class Package {
public:
    // Copies the bytes. Returns nullopt and sets *error when the data is not a
    // valid package.
    static std::optional<Package> fromMemory(std::span<const std::byte> data, std::string* error = nullptr);
    static std::optional<Package> load(const std::string& path, std::string* error = nullptr);

    const Header& header() const { return *reinterpret_cast<const Header*>(base()); }
    std::span<const std::byte> bytes() const { return {base(), size_}; }

    std::string_view str(Str s) const;
    std::span<const std::byte> code(const StageRec& s) const;
    std::span<const uint32_t> spirv(const StageRec& s) const;  // empty unless SpirV

    std::span<const TechniqueRec> techniques() const { return section<TechniqueRec>(header().techniques); }
    std::span<const PassRec> passes() const { return section<PassRec>(header().passes); }
    std::span<const StageRec> stages() const { return section<StageRec>(header().stages); }
    std::span<const VertexInputRec> vertexInputs() const { return section<VertexInputRec>(header().vertexInputs); }
    std::span<const BindingRec> bindings() const { return section<BindingRec>(header().bindings); }
    std::span<const BlockRec> blocks() const { return section<BlockRec>(header().blocks); }
    std::span<const FieldRec> fields() const { return section<FieldRec>(header().fields); }
    std::span<const AnnotationRec> annotations() const { return section<AnnotationRec>(header().annotations); }

    // Per-record views.
    std::span<const PassRec> passes(const TechniqueRec& t) const { return passes().subspan(t.passFirst, t.passCount); }
    std::span<const StageRec> stages(const PassRec& p) const { return stages().subspan(p.stageFirst, p.stageCount); }
    std::span<const VertexInputRec> vertexInputs(const PassRec& p) const {
        return vertexInputs().subspan(p.vertexInputFirst, p.vertexInputCount);
    }
    std::span<const BindingRec> bindings(const PassRec& p) const { return bindings().subspan(p.bindingFirst, p.bindingCount); }
    std::span<const FieldRec> fields(const BlockRec& b) const { return fields().subspan(b.fieldFirst, b.fieldCount); }
    std::span<const AnnotationRec> annotations(const FieldRec& f) const {
        return annotations().subspan(f.annotationFirst, f.annotationCount);
    }

    const TechniqueRec* findTechnique(std::string_view name) const;
    const PassRec* findPass(std::string_view technique, std::string_view pass = "main") const;
    const StageRec* findStage(const PassRec& p, Stage stage, Target target) const;
    const BlockRec* findBlock(std::string_view name) const;
    // A pass's binding by name: "frame" (a block's uniform buffer) or
    // "material.baseColor" (a resource inside a block).
    const BindingRec* findBinding(const PassRec& p, std::string_view name) const;

private:
    template <class T>
    std::span<const T> section(Range r) const {
        return {reinterpret_cast<const T*>(base() + r.offset), r.count};
    }
    const std::byte* base() const { return reinterpret_cast<const std::byte*>(storage_.data()); }

    // uint32_t storage keeps every record 4-byte aligned.
    std::vector<uint32_t> storage_;
    size_t size_ = 0;
};

// ------------------------------------------------------------------ builder

// Assembles a package. Used by the cooker; also handy in tests.
class PackageBuilder {
public:
    Str string(std::string_view s);
    std::string_view str(Str s) const { return std::string_view(strings_).substr(s.offset, s.size); }
    Range code(std::span<const std::byte> bytes);  // 4-byte aligned

    std::vector<TechniqueRec> techniques;
    std::vector<PassRec> passes;
    std::vector<StageRec> stages;
    std::vector<VertexInputRec> vertexInputs;
    std::vector<BindingRec> bindings;
    std::vector<BlockRec> blocks;
    std::vector<FieldRec> fields;
    std::vector<AnnotationRec> annotations;
    uint32_t targetMask = 0;
    Str source;

    std::vector<std::byte> finish() const;

private:
    std::string strings_;
    std::vector<std::byte> code_;
};

// ------------------------------------------------------------------ JSON

struct JsonOptions {
    // Code sizes and hashes change with the Slang version; golden tests leave
    // them out.
    bool includeCode = false;
};

std::string toJson(const Package& pkg, const JsonOptions& options = {});

// Names used in the JSON dump and diagnostics.
const char* toString(Target);
const char* toString(Stage);
const char* toString(BlendFactor);
const char* toString(BlendOp);
const char* toString(CompareOp);
const char* toString(CullMode);
const char* toString(FrontFace);
const char* toString(Topology);
const char* toString(ScalarType);
const char* toString(BindingKind);
const char* toString(BlockKind);
const char* toString(AnnotationKind);

}  // namespace sfx

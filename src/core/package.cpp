#include "sfx/package.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace sfx {

BlendTarget blendPreset(BlendPreset preset) {
    BlendTarget t;
    using F = BlendFactor;
    // Alpha channel defaults to One / OneMinusSrcAlpha, as in fxforge.
    auto set = [&](F sc, F dc, F sa, F da) {
        t.enable = 1;
        t.srcColor = sc; t.dstColor = dc; t.colorOp = BlendOp::Add;
        t.srcAlpha = sa; t.dstAlpha = da; t.alphaOp = BlendOp::Add;
    };
    switch (preset) {
    case BlendPreset::Opaque: break;
    case BlendPreset::Alpha: set(F::SrcAlpha, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha); break;
    case BlendPreset::Premultiplied: set(F::One, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha); break;
    case BlendPreset::Additive: set(F::SrcAlpha, F::One, F::One, F::One); break;
    case BlendPreset::Multiply: set(F::DstColor, F::Zero, F::Zero, F::One); break;
    }
    return t;
}

// ------------------------------------------------------------------ names

#define SFX_NAMES(Type, ...)                                                        \
    const char* toString(Type v) {                                                  \
        static const char* const names[] = {__VA_ARGS__};                           \
        auto i = static_cast<uint32_t>(v);                                          \
        return i < std::size(names) ? names[i] : "?";                               \
    }                                                                               \
    static constexpr uint32_t count##Type() {                                       \
        const char* const names[] = {__VA_ARGS__};                                  \
        return static_cast<uint32_t>(std::size(names));                             \
    }

SFX_NAMES(Target, "spirv", "metal", "wgsl")
SFX_NAMES(Stage, "vertex", "fragment", "compute")
SFX_NAMES(BlendFactor, "Zero", "One", "SrcColor", "OneMinusSrcColor", "DstColor", "OneMinusDstColor",
          "SrcAlpha", "OneMinusSrcAlpha", "DstAlpha", "OneMinusDstAlpha")
SFX_NAMES(BlendOp, "Add", "Subtract", "ReverseSubtract", "Min", "Max")
SFX_NAMES(CompareOp, "Never", "Less", "Equal", "LessEqual", "Greater", "NotEqual", "GreaterEqual", "Always")
SFX_NAMES(CullMode, "None", "Front", "Back")
SFX_NAMES(FrontFace, "CounterClockwise", "Clockwise")
SFX_NAMES(Topology, "TriangleList", "TriangleStrip", "LineList", "LineStrip", "PointList")
SFX_NAMES(ScalarType, "none", "struct", "bool", "int32", "uint32", "float32", "float16", "int16", "uint16",
          "int64", "uint64", "float64")
SFX_NAMES(BindingKind, "UniformBuffer", "SampledTexture", "StorageTexture", "Sampler",
          "CombinedTextureSampler", "StorageBuffer", "ReadOnlyStorageBuffer")
SFX_NAMES(BlockKind, "ParameterBlock", "ConstantBuffer", "PushConstant")
SFX_NAMES(AnnotationKind, "UIRange", "UIName", "UIColor", "UIHidden", "UIGroup")
#undef SFX_NAMES

static_assert(countTarget() == kTargetCount);
static_assert(countStage() == kStageCount);

// ------------------------------------------------------------------ validation

namespace {

struct Validator {
    const std::byte* base;
    size_t size;
    const Header& h;
    std::string err;

    bool fail(std::string msg) {
        if (err.empty()) err = std::move(msg);
        return false;
    }

    // A section of `count` records of `recSize` bytes, 4-byte aligned, inside
    // the file and outside the header.
    bool section(Range r, size_t recSize, const char* what) {
        if (r.offset % 4 != 0) return fail(std::string(what) + ": misaligned");
        if (r.count != 0 && r.offset < sizeof(Header)) return fail(std::string(what) + ": overlaps header");
        uint64_t end = uint64_t(r.offset) + uint64_t(r.count) * recSize;
        if (end > size) return fail(std::string(what) + ": out of bounds");
        return true;
    }
    bool str(Str s, const char* what) {
        if (uint64_t(s.offset) + s.size > h.strings.count) return fail(std::string(what) + ": bad string");
        return true;
    }
    bool sub(uint32_t first, uint32_t count, uint32_t total, const char* what) {
        if (uint64_t(first) + count > total) return fail(std::string(what) + ": bad range");
        return true;
    }
    template <class E>
    bool en(E v, uint32_t count, const char* what) {
        if (static_cast<uint32_t>(v) >= count) return fail(std::string(what) + ": bad enum");
        return true;
    }
    bool index(uint32_t i, uint32_t total, const char* what, bool noneOk = false) {
        if (noneOk && i == kNone) return true;
        if (i >= total) return fail(std::string(what) + ": bad index");
        return true;
    }
};

template <class T>
std::span<const T> view(const std::byte* base, Range r) {
    return {reinterpret_cast<const T*>(base + r.offset), r.count};
}

bool validate(const std::byte* base, size_t size, std::string& error) {
    if (size < sizeof(Header)) {
        error = "too small for a package header";
        return false;
    }
    const Header& h = *reinterpret_cast<const Header*>(base);
    if (h.magic != kMagic) {
        error = "not an sfx package (bad magic)";
        return false;
    }
    if (h.version != kVersion) {
        error = "unsupported package version " + std::to_string(h.version);
        return false;
    }
    if (h.fileSize != size) {
        error = "size mismatch (truncated file?)";
        return false;
    }
    Validator v{base, size, h, {}};
    bool ok = v.section(h.strings, 1, "strings") && v.section(h.code, 1, "code") &&
              v.section(h.techniques, sizeof(TechniqueRec), "techniques") &&
              v.section(h.passes, sizeof(PassRec), "passes") && v.section(h.stages, sizeof(StageRec), "stages") &&
              v.section(h.vertexInputs, sizeof(VertexInputRec), "vertexInputs") &&
              v.section(h.bindings, sizeof(BindingRec), "bindings") &&
              v.section(h.blocks, sizeof(BlockRec), "blocks") && v.section(h.fields, sizeof(FieldRec), "fields") &&
              v.section(h.annotations, sizeof(AnnotationRec), "annotations") && v.str(h.source, "source");
    if (ok && (h.targetMask >> kTargetCount) != 0) ok = v.fail("bad target mask");
    if (!ok) {
        error = v.err;
        return false;
    }

    const uint32_t nPass = h.passes.count, nStage = h.stages.count, nVi = h.vertexInputs.count,
                   nBind = h.bindings.count, nBlock = h.blocks.count, nField = h.fields.count,
                   nAnn = h.annotations.count, nTech = h.techniques.count;

    for (const auto& t : view<TechniqueRec>(base, h.techniques))
        ok = ok && v.str(t.name, "technique") && v.sub(t.passFirst, t.passCount, nPass, "technique passes");
    for (const auto& p : view<PassRec>(base, h.passes)) {
        ok = ok && v.str(p.name, "pass") && v.index(p.technique, nTech, "pass technique") &&
             v.sub(p.stageFirst, p.stageCount, nStage, "pass stages") &&
             v.sub(p.vertexInputFirst, p.vertexInputCount, nVi, "pass vertex inputs") &&
             v.sub(p.bindingFirst, p.bindingCount, nBind, "pass bindings") &&
             v.index(p.pushConstantBlock, nBlock, "pass push constants", true) &&
             (p.pushConstantStages >> kStageCount) == 0 && p.colorTargets <= kMaxColorTargets;
        const State& s = p.state;
        for (const auto& b : s.targets)
            ok = ok && v.en(b.srcColor, countBlendFactor(), "blend") && v.en(b.dstColor, countBlendFactor(), "blend") &&
                 v.en(b.srcAlpha, countBlendFactor(), "blend") && v.en(b.dstAlpha, countBlendFactor(), "blend") &&
                 v.en(b.colorOp, countBlendOp(), "blend") && v.en(b.alphaOp, countBlendOp(), "blend") &&
                 b.enable <= 1 && b.writeMask <= 0xF;
        ok = ok && v.en(s.depthCompare, countCompareOp(), "depth") && v.en(s.cull, countCullMode(), "cull") &&
             v.en(s.frontFace, countFrontFace(), "front face") && v.en(s.topology, countTopology(), "topology") &&
             s.depthTest <= 1 && s.depthWrite <= 1 && std::isfinite(s.depthBiasConstant) &&
             std::isfinite(s.depthBiasSlope);
        if (!ok) break;
    }
    for (const auto& s : view<StageRec>(base, h.stages)) {
        ok = ok && v.en(s.stage, kStageCount, "stage") && v.en(s.target, kTargetCount, "stage target") &&
             v.str(s.entryPoint, "entry point") && v.sub(s.code.offset, s.code.count, h.code.count, "stage code");
        if (ok && s.target == Target::SpirV && (s.code.offset % 4 != 0 || s.code.count % 4 != 0))
            ok = v.fail("SPIR-V code misaligned");
    }
    for (const auto& vi : view<VertexInputRec>(base, h.vertexInputs))
        ok = ok && v.str(vi.name, "vertex input") && v.str(vi.semantic, "vertex input semantic") &&
             v.en(vi.scalar, countScalarType(), "vertex input type") && vi.components >= 1 && vi.components <= 4;
    const auto blocks = view<BlockRec>(base, h.blocks);
    const auto fields = view<FieldRec>(base, h.fields);
    for (const auto& b : view<BindingRec>(base, h.bindings)) {
        ok = ok && v.str(b.name, "binding") && v.str(b.wgslType, "binding WGSL type") && v.en(b.kind, countBindingKind(), "binding kind") &&
             v.index(b.block, nBlock, "binding block", true) && (b.stageMask >> kStageCount) == 0 &&
             (b.set < kMaxDescriptorSets || v.fail("binding set number out of range"));
        if (!ok) break;
        // Metal: a handle inside the owning block's argument buffer, or a slot.
        if (b.metalOffset != kNone) {
            uint64_t end = uint64_t(b.metalOffset) + uint64_t(b.count ? b.count : 1) * 8;
            if (b.block == kNone || end > blocks[b.block].size[targetIndex(Target::Metal)])
                ok = v.fail("binding Metal offset out of range (" + std::to_string(end) + " > " +
                              std::to_string(b.block == kNone ? 0 : blocks[b.block].size[targetIndex(Target::Metal)]) + ")");
        }
        if (b.metalIndex != kNone && b.metalIndex >= metalSlots(b.kind))
            ok = v.fail("binding Metal slot out of range");
        if ((h.targetMask & targetBit(Target::Wgsl)) && (b.wgslGroup >= kWgslGroups || b.wgslBinding == kNone))
            ok = v.fail("binding WGSL group out of range");
    }
    for (const auto& b : blocks) {
        ok = ok && v.str(b.name, "block") && v.str(b.typeName, "block type") &&
             v.en(b.kind, countBlockKind(), "block kind") && v.sub(b.fieldFirst, b.fieldCount, nField, "block fields") &&
             (b.metalBuffer == kNone || b.metalBuffer < kMetalBufferSlots || v.fail("block Metal buffer out of range")) &&
             (b.wgslGroup == kNone || b.wgslGroup < kWgslGroups || v.fail("block WGSL group out of range"));
        if (!ok) break;
        for (const auto& f : fields.subspan(b.fieldFirst, b.fieldCount))
            for (uint32_t t = 0; t < kTargetCount; ++t) {
                if (!(h.targetMask & (1u << t))) continue;
                const FieldLayout& l = f.layout[t];
                if (uint64_t(l.offset) + l.size > b.size[t]) ok = v.fail("field outside its block");
            }
    }
    for (const auto& f : view<FieldRec>(base, h.fields))
        ok = ok && v.str(f.name, "field") && v.en(f.scalar, countScalarType(), "field type") &&
             v.sub(f.annotationFirst, f.annotationCount, nAnn, "field annotations");
    for (const auto& a : view<AnnotationRec>(base, h.annotations))
        ok = ok && v.en(a.kind, countAnnotationKind(), "annotation") && v.str(a.text, "annotation text");
    if (!ok) {
        error = v.err.empty() ? "invalid record" : v.err;
        return false;
    }
    return true;
}

}  // namespace

std::optional<Package> Package::fromMemory(std::span<const std::byte> data, std::string* error) {
    Package p;
    p.storage_.resize((data.size() + 3) / 4);
    if (!data.empty()) std::memcpy(p.storage_.data(), data.data(), data.size());
    p.size_ = data.size();
    std::string err;
    if (!validate(p.base(), p.size_, err)) {
        if (error) *error = err;
        return std::nullopt;
    }
    return p;
}

std::optional<Package> Package::load(const std::string& path, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (error) *error = "cannot open " + path;
        return std::nullopt;
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return fromMemory(std::as_bytes(std::span(bytes)), error);
}

std::string_view Package::str(Str s) const {
    return {reinterpret_cast<const char*>(base() + header().strings.offset + s.offset), s.size};
}

std::span<const std::byte> Package::code(const StageRec& s) const {
    return {base() + header().code.offset + s.code.offset, s.code.count};
}

std::span<const uint32_t> Package::spirv(const StageRec& s) const {
    if (s.target != Target::SpirV) return {};
    auto c = code(s);
    return {reinterpret_cast<const uint32_t*>(c.data()), c.size() / 4};
}

const TechniqueRec* Package::findTechnique(std::string_view name) const {
    for (const auto& t : techniques())
        if (str(t.name) == name) return &t;
    return nullptr;
}

const PassRec* Package::findPass(std::string_view technique, std::string_view pass) const {
    const TechniqueRec* t = findTechnique(technique);
    if (!t) return nullptr;
    for (const auto& p : passes(*t))
        if (str(p.name) == pass) return &p;
    return nullptr;
}

const StageRec* Package::findStage(const PassRec& p, Stage stage, Target target) const {
    for (const auto& s : stages(p))
        if (s.stage == stage && s.target == target) return &s;
    return nullptr;
}

const BlockRec* Package::findBlock(std::string_view name) const {
    for (const auto& b : blocks())
        if (str(b.name) == name) return &b;
    return nullptr;
}

const BindingRec* Package::findBinding(const PassRec& p, std::string_view name) const {
    for (const auto& b : bindings(p))
        if (str(b.name) == name) return &b;
    return nullptr;
}

State StateOverride::apply(State s) const {
    for (uint32_t i = 0; i < kMaxColorTargets; ++i)
        if (targets[i]) s.targets[i] = *targets[i];
    if (depthTest) s.depthTest = *depthTest;
    if (depthCompare) s.depthCompare = *depthCompare;
    if (depthWrite) s.depthWrite = *depthWrite;
    if (depthBiasConstant) s.depthBiasConstant = *depthBiasConstant;
    if (depthBiasSlope) s.depthBiasSlope = *depthBiasSlope;
    if (cull) s.cull = *cull;
    if (frontFace) s.frontFace = *frontFace;
    if (topology) s.topology = *topology;
    return s;
}

}  // namespace sfx

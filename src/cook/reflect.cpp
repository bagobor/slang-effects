// Slang layout reflection -> package records.
#include "internal.h"

#include <cctype>

namespace sfx::detail {

using slang::ParameterCategory;
using SKind = slang::TypeReflection::Kind;

ScalarType scalarOf(slang::TypeReflection* t) {
    while (t && (t->getKind() == SKind::Vector || t->getKind() == SKind::Matrix || t->getKind() == SKind::Array))
        t = t->getElementType();
    if (!t) return ScalarType::None;
    if (t->getKind() == SKind::Struct) return ScalarType::Struct;
    using S = slang::TypeReflection::ScalarType;
    switch (t->getScalarType()) {
    case S::Bool: return ScalarType::Bool;
    case S::Int32: return ScalarType::Int32;
    case S::UInt32: return ScalarType::UInt32;
    case S::Float32: return ScalarType::Float32;
    case S::Float16: return ScalarType::Float16;
    case S::Int16: return ScalarType::Int16;
    case S::UInt16: return ScalarType::UInt16;
    case S::Int64: return ScalarType::Int64;
    case S::UInt64: return ScalarType::UInt64;
    case S::Float64: return ScalarType::Float64;
    default: return ScalarType::None;
    }
}

namespace {

uint32_t u32(size_t v) { return static_cast<uint32_t>(v); }

const char* nameOr(const char* n, const char* fallback) { return n && *n ? n : fallback; }

bool startsWithNoCase(const char* s, const char* prefix) {
    if (!s) return false;
    for (; *prefix; ++s, ++prefix)
        if (std::toupper(static_cast<unsigned char>(*s)) != *prefix) return false;
    return true;
}

}  // namespace

// ---------------------------------------------------------------- blocks

void Reflector::addAnnotations(slang::VariableReflection* v, FieldRec& f) {
    f.annotationFirst = u32(b_.annotations.size());
    if (!v) return;
    for (unsigned i = 0; i < v->getUserAttributeCount(); ++i) {
        slang::Attribute* a = v->getUserAttributeByIndex(i);
        std::string_view n = a->getName();
        AnnotationRec r;
        auto text = [&](unsigned arg) {
            size_t size = 0;
            const char* s = a->getArgumentValueString(arg, &size);
            return s ? b_.string(std::string_view(s, size)) : Str{};
        };
        auto num = [&](unsigned arg) {
            float fv = 0;
            int iv = 0;
            if (SLANG_SUCCEEDED(a->getArgumentValueFloat(arg, &fv))) return fv;
            if (SLANG_SUCCEEDED(a->getArgumentValueInt(arg, &iv))) return float(iv);
            return 0.f;
        };
        if (n == "UIRange") {
            r.kind = AnnotationKind::UIRange;
            r.a = num(0);
            r.b = num(1);
        } else if (n == "UIName") {
            r.kind = AnnotationKind::UIName;
            r.text = text(0);
        } else if (n == "UIColor") {
            r.kind = AnnotationKind::UIColor;
        } else if (n == "UIHidden") {
            r.kind = AnnotationKind::UIHidden;
        } else if (n == "UIGroup") {
            r.kind = AnnotationKind::UIGroup;
            r.text = text(0);
        } else {
            continue;
        }
        b_.annotations.push_back(r);
    }
    f.annotationCount = u32(b_.annotations.size()) - f.annotationFirst;
}

void Reflector::addFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base) {
    for (unsigned i = 0; i < t->getFieldCount(); ++i) {
        slang::VariableLayoutReflection* fv = t->getFieldByIndex(i);
        slang::TypeLayoutReflection* ft = fv->getTypeLayout();
        if (ft->getSize(ParameterCategory::Uniform) == 0) continue;  // resources: bindings, not fields
        std::string name = prefix + nameOr(fv->getName(), "?");
        uint32_t offset = base + u32(fv->getOffset(ParameterCategory::Uniform));

        if (ft->getKind() == SKind::Struct) {
            addFields(ft, name + ".", offset);
            continue;
        }
        FieldRec f;
        FieldLayout& l = f.layout[targetIndex(Target::SpirV)];
        l.offset = offset;
        l.size = u32(ft->getSize(ParameterCategory::Uniform));
        slang::TypeLayoutReflection* et = ft;
        if (ft->getKind() == SKind::Array) {
            f.arrayCount = u32(ft->getElementCount());
            l.arrayStride = u32(ft->getElementStride(SLANG_PARAMETER_CATEGORY_UNIFORM));
            et = ft->getElementTypeLayout();
        }
        f.scalar = scalarOf(et->getType());
        if (et->getKind() == SKind::Vector) {
            f.cols = u32(et->getType()->getElementCount());
        } else if (et->getKind() == SKind::Matrix) {
            f.rows = et->getRowCount();
            f.cols = et->getColumnCount();
        }
        f.name = b_.string(name);
        addAnnotations(fv->getVariable(), f);
        b_.fields.push_back(f);
    }
}

uint32_t Reflector::block(const std::string& name, slang::TypeLayoutReflection* element, BlockKind kind,
                          uint32_t set, uint32_t binding) {
    if (auto it = blockIndex_.find(name); it != blockIndex_.end()) return it->second;
    BlockRec r;
    r.name = b_.string(name);
    r.typeName = b_.string(nameOr(element->getName(), ""));
    r.kind = kind;
    r.set = set;
    r.binding = binding;
    r.size[targetIndex(Target::SpirV)] = u32(element->getSize(ParameterCategory::Uniform));
    r.fieldFirst = u32(b_.fields.size());
    if (element->getKind() == SKind::Struct) addFields(element, "", 0);
    r.fieldCount = u32(b_.fields.size()) - r.fieldFirst;
    uint32_t index = u32(b_.blocks.size());
    b_.blocks.push_back(r);
    blockIndex_[name] = index;
    return index;
}

// ---------------------------------------------------------------- resources

bool Reflector::resource(slang::TypeLayoutReflection* t, const std::string& name, uint32_t set, uint32_t binding,
                         uint32_t blockIdx, PassLayout& out) {
    BindingRec r;
    r.set = set;
    r.binding = binding;
    r.block = blockIdx;
    if (t->getKind() == SKind::Array) {
        r.count = u32(t->getElementCount());
        t = t->getElementTypeLayout();
    }
    switch (t->getKind()) {
    case SKind::ConstantBuffer: r.kind = BindingKind::UniformBuffer; break;
    case SKind::SamplerState: r.kind = BindingKind::Sampler; break;
    case SKind::ShaderStorageBuffer: r.kind = BindingKind::StorageBuffer; break;
    case SKind::Resource: {
        unsigned shape = t->getResourceShape();
        unsigned base = shape & SLANG_RESOURCE_BASE_SHAPE_MASK;
        bool readOnly = t->getResourceAccess() == SLANG_RESOURCE_ACCESS_READ;
        if (shape & SLANG_TEXTURE_COMBINED_FLAG) {
            r.kind = BindingKind::CombinedTextureSampler;
        } else if (base == SLANG_STRUCTURED_BUFFER || base == SLANG_BYTE_ADDRESS_BUFFER) {
            r.kind = readOnly ? BindingKind::ReadOnlyStorageBuffer : BindingKind::StorageBuffer;
        } else if (base >= SLANG_TEXTURE_1D && base <= SLANG_TEXTURE_CUBE) {
            r.kind = readOnly ? BindingKind::SampledTexture : BindingKind::StorageTexture;
        } else {
            ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                       "'" + name + "': resource type is not supported yet");
            return false;
        }
        break;
    }
    default:
        ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                   "'" + name + "': parameter type is not supported yet");
        return false;
    }
    r.name = b_.string(name);
    out.bindings.push_back(r);
    return true;
}

// Resource members of a block's element struct.
bool Reflector::resources(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t set, uint32_t base,
                          uint32_t blockIdx, PassLayout& out) {
    bool ok = true;
    for (unsigned i = 0; i < t->getFieldCount(); ++i) {
        slang::VariableLayoutReflection* fv = t->getFieldByIndex(i);
        slang::TypeLayoutReflection* ft = fv->getTypeLayout();
        if (ft->getSize(ParameterCategory::DescriptorTableSlot) == 0) continue;
        std::string name = prefix + nameOr(fv->getName(), "?");
        uint32_t binding = base + u32(fv->getOffset(ParameterCategory::DescriptorTableSlot));
        if (ft->getKind() == SKind::Struct)
            ok = resources(ft, name + ".", set, binding, blockIdx, out) && ok;
        else
            ok = resource(ft, name, set, binding, blockIdx, out) && ok;
    }
    return ok;
}

bool Reflector::globals(slang::ProgramLayout* layout, PassLayout& out) {
    bool ok = true;
    for (unsigned i = 0; i < layout->getParameterCount(); ++i) {
        slang::VariableLayoutReflection* v = layout->getParameterByIndex(i);
        slang::TypeLayoutReflection* t = v->getTypeLayout();
        std::string name = nameOr(v->getName(), "?");
        auto category = v->getCategory();

        if (t->getKind() == SKind::ParameterBlock) {
            uint32_t set = u32(v->getOffset(ParameterCategory::SubElementRegisterSpace));
            slang::VariableLayoutReflection* elementVar = t->getElementVarLayout();
            slang::TypeLayoutReflection* element = elementVar->getTypeLayout();
            bool hasUniforms = element->getSize(ParameterCategory::Uniform) > 0;
            uint32_t uboBinding =
                hasUniforms ? u32(t->getContainerVarLayout()->getOffset(ParameterCategory::DescriptorTableSlot)) : kNone;
            uint32_t bi = block(name, element, BlockKind::ParameterBlock, set, uboBinding);
            if (hasUniforms) {
                BindingRec r;
                r.name = b_.string(name);
                r.set = set;
                r.binding = uboBinding;
                r.kind = BindingKind::UniformBuffer;
                r.block = bi;
                out.bindings.push_back(r);
            }
            uint32_t base = u32(elementVar->getOffset(ParameterCategory::DescriptorTableSlot));
            ok = resources(element, name + ".", set, base, bi, out) && ok;
        } else if (category == ParameterCategory::PushConstantBuffer) {
            slang::TypeLayoutReflection* element = t->getElementTypeLayout();
            uint32_t bi = block(name, element, BlockKind::PushConstant, kNone, kNone);
            if (out.pushConstantBlock != kNone) {
                ctx_.error(err::MultiplePushConstants, ctx_.lineOf(name, false),
                           "'" + name + "': only one push-constant block is allowed per pass");
                ok = false;
            }
            out.pushConstantBlock = bi;
            const uint32_t pcSize = b_.blocks[bi].size[targetIndex(Target::SpirV)];
            if (pcSize > kMaxPushConstantBytes) {
                ctx_.error(err::PushConstantSize, ctx_.lineOf(name, false),
                           "'" + name + "': push constants are " + std::to_string(pcSize) +
                               " bytes; the limit is " + std::to_string(kMaxPushConstantBytes));
                ok = false;
            }
        } else if (t->getKind() == SKind::ConstantBuffer) {
            uint32_t set = u32(v->getBindingSpace(ParameterCategory::DescriptorTableSlot));
            uint32_t binding = u32(v->getOffset(ParameterCategory::DescriptorTableSlot));
            slang::TypeLayoutReflection* element = t->getElementTypeLayout();
            uint32_t bi = block(name, element, BlockKind::ConstantBuffer, set, binding);
            BindingRec r;
            r.name = b_.string(name);
            r.set = set;
            r.binding = binding;
            r.kind = BindingKind::UniformBuffer;
            r.block = bi;
            out.bindings.push_back(r);
        } else if (category == ParameterCategory::Uniform || t->getSize(ParameterCategory::Uniform) > 0) {
            ctx_.error(err::LooseUniform, ctx_.lineOf(name, false),
                       "'" + name +
                           "': global uniforms outside a block are not allowed; put them in a "
                           "ParameterBlock or ConstantBuffer");
            ok = false;
        } else {
            uint32_t set = u32(v->getBindingSpace(ParameterCategory::DescriptorTableSlot));
            uint32_t binding = u32(v->getOffset(ParameterCategory::DescriptorTableSlot));
            ok = resource(t, name, set, binding, kNone, out) && ok;
        }
    }
    return ok;
}

// ---------------------------------------------------------------- Metal

namespace {

bool isResourceKind(SKind k) {
    return k == SKind::Resource || k == SKind::SamplerState || k == SKind::ConstantBuffer ||
           k == SKind::ShaderStorageBuffer || k == SKind::ParameterBlock || k == SKind::TextureBuffer;
}

}  // namespace

// Walks a block's element struct in the Metal layout: uniform fields get
// their Metal offsets, resource members their handle offsets in the
// argument buffer (`inArgumentBuffer`; otherwise Slang gives them slots of
// their own, which the package does not describe yet).
bool Reflector::metalFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base,
                            const BlockRec& block, const std::string& blockName, bool inArgumentBuffer,
                            PassLayout& out, uint32_t& extent) {
    bool ok = true;
    for (unsigned i = 0; i < t->getFieldCount(); ++i) {
        slang::VariableLayoutReflection* fv = t->getFieldByIndex(i);
        slang::TypeLayoutReflection* ft = fv->getTypeLayout();
        std::string name = prefix + nameOr(fv->getName(), "?");
        uint32_t offset = base + u32(fv->getOffset(ParameterCategory::Uniform));
        if (ft->getKind() == SKind::Struct) {
            ok = metalFields(ft, name + ".", offset, block, blockName, inArgumentBuffer, out, extent) && ok;
            continue;
        }
        // The block's size is at least the end of its last member.
        if (inArgumentBuffer || !isResourceKind(ft->getKind()))
            extent = std::max(extent, offset + u32(ft->getSize(ParameterCategory::Uniform)));
        slang::TypeLayoutReflection* et = ft->getKind() == SKind::Array ? ft->getElementTypeLayout() : ft;
        if (isResourceKind(et->getKind())) {
            std::string full = blockName + "." + name;
            for (auto& r : out.bindings) {
                if (b_.str(r.name) != full) continue;
                if (!inArgumentBuffer) {
                    ctx_.error(err::Unsupported, ctx_.lineOf(nameOr(fv->getName(), "?"), false),
                               "'" + full + "': resources inside a ConstantBuffer are not supported on Metal; "
                               "use a ParameterBlock");
                    ok = false;
                } else {
                    r.metalOffset = offset;
                }
            }
            continue;
        }
        for (uint32_t k = 0; k < block.fieldCount; ++k) {
            FieldRec& f = b_.fields[block.fieldFirst + k];
            if (b_.str(f.name) != name) continue;
            FieldLayout& l = f.layout[targetIndex(Target::Metal)];
            l.offset = offset;
            l.size = u32(ft->getSize(ParameterCategory::Uniform));
            if (ft->getKind() == SKind::Array) l.arrayStride = u32(ft->getElementStride(SLANG_PARAMETER_CATEGORY_UNIFORM));
        }
    }
    return ok;
}

bool Reflector::metal(slang::ProgramLayout* layout, PassLayout& out) {
    bool ok = true;
    auto binding = [&](const std::string& name) -> BindingRec* {
        for (auto& r : out.bindings)
            if (b_.str(r.name) == name) return &r;
        return nullptr;
    };
    auto unsupported = [&](const std::string& name, const std::string& why) {
        ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                   "'" + name + "': " + why);
        ok = false;
    };
    for (const auto& r : out.bindings)
        if (r.kind == BindingKind::CombinedTextureSampler)
            unsupported(std::string(b_.str(r.name)),
                        "combined texture-samplers are not supported on Metal; use a Texture and a SamplerState");
    if (!ok) return false;

    for (unsigned i = 0; i < layout->getParameterCount(); ++i) {
        slang::VariableLayoutReflection* v = layout->getParameterByIndex(i);
        slang::TypeLayoutReflection* t = v->getTypeLayout();
        std::string name = nameOr(v->getName(), "?");
        auto bit = blockIndex_.find(name);

        if (bit != blockIndex_.end()) {
            BlockRec& blk = b_.blocks[bit->second];
            const bool argumentBuffer = t->getKind() == SKind::ParameterBlock;
            slang::TypeLayoutReflection* element = t->getElementTypeLayout();
            // The program layout gives argument buffer members as element
            // indices; byte offsets come from laying the type out as a tier 2
            // argument buffer.
            if (argumentBuffer) {
                element = layout->getTypeLayout(element->getType(), slang::LayoutRules::MetalArgumentBufferTier2);
                if (!element) {
                    ctx_.error(err::Internal, ctx_.lineOf(name, false), "'" + name + "': no Metal argument buffer layout");
                    ok = false;
                    continue;
                }
            }
            uint32_t slot = u32(v->getOffset(ParameterCategory::ConstantBuffer));
            if (slot >= kMetalBufferSlots) {
                unsupported(name, "Metal buffer slot " + std::to_string(slot) + " is out of range");
                continue;
            }
            uint32_t extent = 0;
            if (element->getKind() == SKind::Struct)
                ok = metalFields(element, "", 0, blk, name, argumentBuffer, out, extent) && ok;
            uint32_t size = std::max(u32(element->getSize(ParameterCategory::Uniform)), (extent + 15) & ~15u);
            if (blk.metalBuffer == kNone) {
                blk.metalBuffer = slot;
                blk.size[targetIndex(Target::Metal)] = size;
            } else if (blk.metalBuffer != slot) {
                ctx_.error(err::Internal, ctx_.lineOf(name, false),
                           "'" + name + "': Metal buffer slot differs between passes");
                ok = false;
            }
            if (BindingRec* r = binding(name)) r->metalIndex = slot;
            continue;
        }

        BindingRec* r = binding(name);
        if (!r) continue;  // the SPIR-V walk reported anything unsupported already
        if (t->getKind() == SKind::Array) {
            // Slang (2026.x) emits no [[texture(n)]] for array parameters.
            unsupported(name, "arrays of resources outside a ParameterBlock are not supported on Metal; "
                              "put them in a ParameterBlock");
            continue;
        }
        ParameterCategory c = r->kind == BindingKind::Sampler ? ParameterCategory::SamplerState
                            : (r->kind == BindingKind::SampledTexture || r->kind == BindingKind::StorageTexture)
                                ? ParameterCategory::ShaderResource
                                : ParameterCategory::ConstantBuffer;
        uint32_t slot = u32(v->getOffset(c));
        if (slot >= metalSlots(r->kind)) {
            unsupported(name, "Metal slot " + std::to_string(slot) + " is out of range");
            continue;
        }
        r->metalIndex = slot;
    }
    for (const auto& r : out.bindings) {
        std::string name(b_.str(r.name));
        if (r.metalIndex == kNone && r.metalOffset == kNone)
            unsupported(name, "no place in the Metal layout");
    }
    return ok;
}

// ---------------------------------------------------------------- WGSL

// Walks a block's element struct in the WGSL layout: uniform fields get their
// WGSL offsets, resource members their @binding (in `group`). A push-constant
// block becomes a uniform buffer on WGSL, so its std430 layout must also obey
// the uniform address space's rules (array strides and nested structs on 16).
bool Reflector::wgslFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base,
                           uint32_t bindingBase, const BlockRec& block, const std::string& blockName,
                           bool pushConstant, PassLayout& out) {
    bool ok = true;
    for (unsigned i = 0; i < t->getFieldCount(); ++i) {
        slang::VariableLayoutReflection* fv = t->getFieldByIndex(i);
        slang::TypeLayoutReflection* ft = fv->getTypeLayout();
        std::string name = prefix + nameOr(fv->getName(), "?");
        uint32_t offset = base + u32(fv->getOffset(ParameterCategory::Uniform));
        uint32_t at = bindingBase + u32(fv->getOffset(ParameterCategory::DescriptorTableSlot));
        auto notUniform = [&](const std::string& why) {
            ctx_.error(err::Unsupported, ctx_.lineOf(nameOr(fv->getName(), "?"), false),
                       "'" + blockName + "." + name + "': push constants are a uniform buffer on WGSL, and " + why);
            ok = false;
        };
        if (ft->getKind() == SKind::Struct) {
            if (pushConstant && offset % 16 != 0)
                notUniform("a struct member there must start on 16 bytes (it is at " + std::to_string(offset) + ")");
            ok = wgslFields(ft, name + ".", offset, at, block, blockName, pushConstant, out) && ok;
            continue;
        }
        slang::TypeLayoutReflection* et = ft->getKind() == SKind::Array ? ft->getElementTypeLayout() : ft;
        if (isResourceKind(et->getKind())) {
            std::string full = blockName + "." + name;
            for (auto& r : out.bindings)
                if (b_.str(r.name) == full) r.wgslBinding = at;
            continue;
        }
        if (ft->getSize(ParameterCategory::Uniform) == 0) continue;
        for (uint32_t k = 0; k < block.fieldCount; ++k) {
            FieldRec& f = b_.fields[block.fieldFirst + k];
            if (b_.str(f.name) != name) continue;
            FieldLayout& l = f.layout[targetIndex(Target::Wgsl)];
            l.offset = offset;
            l.size = u32(ft->getSize(ParameterCategory::Uniform));
            if (ft->getKind() == SKind::Array) {
                l.arrayStride = u32(ft->getElementStride(SLANG_PARAMETER_CATEGORY_UNIFORM));
                if (pushConstant && l.arrayStride % 16 != 0)
                    notUniform("an array there needs a stride of 16 (it is " + std::to_string(l.arrayStride) +
                               "); use float4 elements");
            }
        }
    }
    return ok;
}

bool Reflector::wgslCanGenerate(const PassLayout& in) {
    // Slang 2026.17's WGSL back end crashes on a combined sampler in a
    // ParameterBlock, so they are refused before any code is generated.
    bool ok = true;
    for (const auto& r : in.bindings)
        if (r.kind == BindingKind::CombinedTextureSampler) {
            std::string name(b_.str(r.name));
            ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                       "'" + name + "': combined texture-samplers are not supported on WGSL; use a Texture and a "
                                    "SamplerState");
            ok = false;
        } else if (r.count != 1) {
            // WGSL has no arrays of textures, samplers or buffers (only the
            // bindless binding_array extension, which WebGPU lacks).
            std::string name(b_.str(r.name));
            ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                       "'" + name + "': arrays of resources are not supported on WGSL; cook with --target spirv,metal "
                                    "or use separate parameters");
            ok = false;
        }
    return ok;
}

bool Reflector::wgsl(slang::ProgramLayout* layout, PassLayout& out) {
    bool ok = true;
    auto binding = [&](const std::string& name) -> BindingRec* {
        for (auto& r : out.bindings)
            if (b_.str(r.name) == name) return &r;
        return nullptr;
    };
    auto unsupported = [&](const std::string& name, const std::string& why) {
        ctx_.error(err::Unsupported, ctx_.lineOf(name.substr(name.rfind('.') + 1), false),
                   "'" + name + "': " + why);
        ok = false;
    };
    // `bindingBase`: where the element's resources start in `group`.
    auto blockLayout = [&](const std::string& name, slang::TypeLayoutReflection* element, uint32_t group,
                           uint32_t bufferBinding, uint32_t bindingBase, bool pushConstant) {
        const uint32_t bi = blockIndex_.at(name);
        BlockRec& blk = b_.blocks[bi];
        if (element->getKind() == SKind::Struct)
            ok = wgslFields(element, "", 0, bindingBase, blk, name, pushConstant, out) && ok;
        for (auto& r : out.bindings)
            if (r.block == bi && r.wgslBinding != kNone) r.wgslGroup = group;
        // A uniform buffer binding is a multiple of 16 bytes.
        uint32_t size = (u32(element->getSize(ParameterCategory::Uniform)) + 15) & ~15u;
        uint32_t& recorded = blk.size[targetIndex(Target::Wgsl)];
        if (recorded == 0) recorded = size;
        if (pushConstant || bufferBinding == kNone) return;
        if (blk.wgslGroup == kNone) {
            blk.wgslGroup = group;
            blk.wgslBinding = bufferBinding;
        } else if (blk.wgslGroup != group || blk.wgslBinding != bufferBinding) {
            ctx_.error(err::Internal, ctx_.lineOf(name, false), "'" + name + "': WGSL binding differs between passes");
            ok = false;
        }
        if (BindingRec* r = binding(name)) {
            r->wgslGroup = group;
            r->wgslBinding = bufferBinding;
        }
    };

    for (unsigned i = 0; i < layout->getParameterCount(); ++i) {
        slang::VariableLayoutReflection* v = layout->getParameterByIndex(i);
        slang::TypeLayoutReflection* t = v->getTypeLayout();
        std::string name = nameOr(v->getName(), "?");
        if (t->getKind() == SKind::ParameterBlock) {
            uint32_t group = u32(v->getOffset(ParameterCategory::SubElementRegisterSpace));
            slang::VariableLayoutReflection* elementVar = t->getElementVarLayout();
            slang::TypeLayoutReflection* element = elementVar->getTypeLayout();
            bool hasUniforms = element->getSize(ParameterCategory::Uniform) > 0;
            uint32_t ubo =
                hasUniforms ? u32(t->getContainerVarLayout()->getOffset(ParameterCategory::DescriptorTableSlot)) : kNone;
            uint32_t base = u32(elementVar->getOffset(ParameterCategory::DescriptorTableSlot));
            blockLayout(name, element, group, ubo, base, false);
        } else if (v->getCategory() == ParameterCategory::PushConstantBuffer) {
            blockLayout(name, t->getElementTypeLayout(), kNone, kNone, 0, true);
        } else if (t->getKind() == SKind::ConstantBuffer) {
            uint32_t group = u32(v->getBindingSpace(ParameterCategory::DescriptorTableSlot));
            uint32_t at = u32(v->getOffset(ParameterCategory::DescriptorTableSlot));
            blockLayout(name, t->getElementTypeLayout(), group, at, 0, false);
        } else if (BindingRec* r = binding(name)) {
            r->wgslGroup = u32(v->getBindingSpace(ParameterCategory::DescriptorTableSlot));
            r->wgslBinding = u32(v->getOffset(ParameterCategory::DescriptorTableSlot));
        }
    }
    for (const auto& r : out.bindings) {
        std::string name(b_.str(r.name));
        if (r.wgslGroup == kNone || r.wgslBinding == kNone)
            unsupported(name, "no place in the WGSL layout");
        else if (r.wgslGroup >= kWgslGroups && r.set < kMaxDescriptorSets)  // else reported for SPIR-V
            unsupported(name, "WGSL group " + std::to_string(r.wgslGroup) + " is out of range (WebGPU has " +
                                  std::to_string(kWgslGroups) + ")");
    }
    return ok;
}

// ---------------------------------------------------------------- entry points

bool Reflector::entryPointUniforms(slang::EntryPointReflection* ep, int line) {
    bool ok = true;
    for (unsigned i = 0; i < ep->getParameterCount(); ++i) {
        slang::VariableLayoutReflection* v = ep->getParameterByIndex(i);
        auto c = v->getCategory();
        if (c == ParameterCategory::Uniform || c == ParameterCategory::PushConstantBuffer ||
            c == ParameterCategory::DescriptorTableSlot || c == ParameterCategory::Mixed) {
            ctx_.error(err::EntryPointUniform, line,
                       std::string("'") + ep->getName() + "': uniform parameter '" + nameOr(v->getName(), "?") +
                           "' on an entry point; declare it as a global ParameterBlock, ConstantBuffer or "
                           "push-constant block");
            ok = false;
        }
    }
    return ok;
}

void Reflector::varyings(slang::VariableLayoutReflection* v, const std::string& prefix, uint32_t base,
                         std::vector<VertexInputRec>& out, std::vector<std::string>* matrices) {
    slang::TypeLayoutReflection* t = v->getTypeLayout();
    uint32_t location = base + u32(v->getOffset(ParameterCategory::VaryingInput));
    if (t->getKind() == SKind::Struct) {
        for (unsigned i = 0; i < t->getFieldCount(); ++i) {
            slang::VariableLayoutReflection* f = t->getFieldByIndex(i);
            varyings(f, prefix + nameOr(f->getName(), "?") + ".", location, out, matrices);
        }
        return;
    }
    if (t->getSize(ParameterCategory::VaryingInput) == 0) return;  // system values
    std::string name = prefix.substr(0, prefix.size() - 1);
    VertexInputRec r;
    r.name = b_.string(name);
    r.semantic = b_.string(nameOr(v->getSemanticName(), ""));
    r.semanticIndex = u32(v->getSemanticIndex());
    r.location = location;
    r.scalar = scalarOf(t->getType());
    if (t->getKind() == SKind::Matrix) {
        if (matrices) matrices->push_back(name);
        // One location per row, as Vulkan lays matrices out.
        for (unsigned row = 0; row < t->getRowCount(); ++row) {
            VertexInputRec m = r;
            m.location = location + row;
            m.semanticIndex = r.semanticIndex + row;
            m.components = t->getColumnCount();
            out.push_back(m);
        }
        return;
    }
    r.components = t->getKind() == SKind::Vector ? u32(t->getType()->getElementCount()) : 1;
    out.push_back(r);
}

void Reflector::vertexInputs(slang::EntryPointReflection* ep, std::vector<VertexInputRec>& out,
                             std::vector<std::string>* matrices) {
    for (unsigned i = 0; i < ep->getParameterCount(); ++i) {
        slang::VariableLayoutReflection* v = ep->getParameterByIndex(i);
        varyings(v, std::string(nameOr(v->getName(), "?")) + ".", 0, out, matrices);
    }
}

uint32_t Reflector::colorTargets(slang::EntryPointReflection* ep) {
    slang::VariableLayoutReflection* result = ep->getResultVarLayout();
    if (!result) return 0;
    uint32_t count = 0;
    auto visit = [&](slang::VariableLayoutReflection* v) {
        if (startsWithNoCase(v->getSemanticName(), "SV_TARGET"))
            count = std::max(count, u32(v->getSemanticIndex()) + 1);
    };
    slang::TypeLayoutReflection* t = result->getTypeLayout();
    if (t && t->getKind() == SKind::Struct) {
        for (unsigned i = 0; i < t->getFieldCount(); ++i) visit(t->getFieldByIndex(i));
    } else {
        visit(result);
    }
    return count;
}

}  // namespace sfx::detail

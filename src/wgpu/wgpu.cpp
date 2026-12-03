#include "sfx/wgpu.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace sfx::wgpu {

// ------------------------------------------------------------ conversions

::wgpu::ShaderStage stageFlags(uint32_t m) {
    ::wgpu::ShaderStage f = ::wgpu::ShaderStage::None;
    if (m & stageBit(Stage::Vertex)) f |= ::wgpu::ShaderStage::Vertex;
    if (m & stageBit(Stage::Fragment)) f |= ::wgpu::ShaderStage::Fragment;
    if (m & stageBit(Stage::Compute)) f |= ::wgpu::ShaderStage::Compute;
    return f;
}

::wgpu::BlendFactor blendFactor(BlendFactor f) {
    using W = ::wgpu::BlendFactor;
    switch (f) {
    case BlendFactor::Zero: return W::Zero;
    case BlendFactor::One: return W::One;
    case BlendFactor::SrcColor: return W::Src;
    case BlendFactor::OneMinusSrcColor: return W::OneMinusSrc;
    case BlendFactor::DstColor: return W::Dst;
    case BlendFactor::OneMinusDstColor: return W::OneMinusDst;
    case BlendFactor::SrcAlpha: return W::SrcAlpha;
    case BlendFactor::OneMinusSrcAlpha: return W::OneMinusSrcAlpha;
    case BlendFactor::DstAlpha: return W::DstAlpha;
    case BlendFactor::OneMinusDstAlpha: return W::OneMinusDstAlpha;
    }
    return W::One;
}

::wgpu::BlendOperation blendOp(BlendOp op) {
    using W = ::wgpu::BlendOperation;
    switch (op) {
    case BlendOp::Add: return W::Add;
    case BlendOp::Subtract: return W::Subtract;
    case BlendOp::ReverseSubtract: return W::ReverseSubtract;
    case BlendOp::Min: return W::Min;
    case BlendOp::Max: return W::Max;
    }
    return W::Add;
}

::wgpu::CompareFunction compareFunction(CompareOp op) {
    using W = ::wgpu::CompareFunction;
    switch (op) {
    case CompareOp::Never: return W::Never;
    case CompareOp::Less: return W::Less;
    case CompareOp::Equal: return W::Equal;
    case CompareOp::LessEqual: return W::LessEqual;
    case CompareOp::Greater: return W::Greater;
    case CompareOp::NotEqual: return W::NotEqual;
    case CompareOp::GreaterEqual: return W::GreaterEqual;
    case CompareOp::Always: return W::Always;
    }
    return W::Always;
}

::wgpu::CullMode cullMode(CullMode m) {
    switch (m) {
    case CullMode::None: return ::wgpu::CullMode::None;
    case CullMode::Front: return ::wgpu::CullMode::Front;
    case CullMode::Back: return ::wgpu::CullMode::Back;
    }
    return ::wgpu::CullMode::None;
}

::wgpu::FrontFace frontFace(FrontFace f) {
    return f == FrontFace::Clockwise ? ::wgpu::FrontFace::CW : ::wgpu::FrontFace::CCW;
}

::wgpu::PrimitiveTopology topology(Topology t) {
    using W = ::wgpu::PrimitiveTopology;
    switch (t) {
    case Topology::TriangleList: return W::TriangleList;
    case Topology::TriangleStrip: return W::TriangleStrip;
    case Topology::LineList: return W::LineList;
    case Topology::LineStrip: return W::LineStrip;
    case Topology::PointList: return W::PointList;
    }
    return W::TriangleList;
}

std::optional<::wgpu::VertexFormat> vertexFormat(ScalarType s, uint32_t n) {
    using W = ::wgpu::VertexFormat;
    static const W f32[] = {W::Float32, W::Float32x2, W::Float32x3, W::Float32x4};
    static const W i32[] = {W::Sint32, W::Sint32x2, W::Sint32x3, W::Sint32x4};
    static const W u32[] = {W::Uint32, W::Uint32x2, W::Uint32x3, W::Uint32x4};
    if (n < 1 || n > 4) return std::nullopt;
    switch (s) {
    case ScalarType::Float32: return f32[n - 1];
    case ScalarType::Int32: return i32[n - 1];
    case ScalarType::UInt32: return u32[n - 1];
    case ScalarType::Float16:
        // WebGPU has float16x2 and x4 only.
        if (n == 2) return W::Float16x2;
        if (n == 4) return W::Float16x4;
        return std::nullopt;
    default: return std::nullopt;
    }
}

namespace {

::wgpu::TextureViewDimension viewDimension(WgslDimension d) {
    using W = ::wgpu::TextureViewDimension;
    switch (d) {
    case WgslDimension::D1: return W::e1D;
    case WgslDimension::D2: return W::e2D;
    case WgslDimension::D2Array: return W::e2DArray;
    case WgslDimension::Cube: return W::Cube;
    case WgslDimension::CubeArray: return W::CubeArray;
    case WgslDimension::D3: return W::e3D;
    }
    return W::e2D;
}

// The WGSL texel format names WebGPU allows for storage textures.
std::optional<::wgpu::TextureFormat> storageFormat(std::string_view f) {
    using W = ::wgpu::TextureFormat;
    static const std::pair<std::string_view, W> table[] = {
        {"rgba8unorm", W::RGBA8Unorm}, {"rgba8snorm", W::RGBA8Snorm}, {"rgba8uint", W::RGBA8Uint},
        {"rgba8sint", W::RGBA8Sint},   {"rgba16uint", W::RGBA16Uint}, {"rgba16sint", W::RGBA16Sint},
        {"rgba16float", W::RGBA16Float}, {"r32uint", W::R32Uint},     {"r32sint", W::R32Sint},
        {"r32float", W::R32Float},     {"rg32uint", W::RG32Uint},     {"rg32sint", W::RG32Sint},
        {"rg32float", W::RG32Float},   {"rgba32uint", W::RGBA32Uint}, {"rgba32sint", W::RGBA32Sint},
        {"rgba32float", W::RGBA32Float}, {"bgra8unorm", W::BGRA8Unorm},
    };
    for (const auto& [name, format] : table)
        if (name == f) return format;
    return std::nullopt;
}

bool equalNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

template <class T>
void appendKey(std::string& key, const T& v) {
    key.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

}  // namespace

::wgpu::BindGroupLayoutEntry layoutEntry(const WgslType& t, ::wgpu::TextureSampleType floatSampleType) {
    ::wgpu::BindGroupLayoutEntry e{};
    switch (t.resource) {
    case WgslResource::UniformBuffer: e.buffer.type = ::wgpu::BufferBindingType::Uniform; break;
    case WgslResource::StorageBuffer: e.buffer.type = ::wgpu::BufferBindingType::Storage; break;
    case WgslResource::ReadOnlyStorageBuffer: e.buffer.type = ::wgpu::BufferBindingType::ReadOnlyStorage; break;
    case WgslResource::Sampler: e.sampler.type = ::wgpu::SamplerBindingType::Filtering; break;
    case WgslResource::ComparisonSampler: e.sampler.type = ::wgpu::SamplerBindingType::Comparison; break;
    case WgslResource::Texture:
        e.texture.viewDimension = viewDimension(t.dimension);
        e.texture.multisampled = t.multisampled;
        switch (t.sampleType) {
        case WgslSampleType::Float:
            // A multisampled texture is never filtered.
            e.texture.sampleType = t.multisampled ? ::wgpu::TextureSampleType::UnfilterableFloat : floatSampleType;
            break;
        case WgslSampleType::Sint: e.texture.sampleType = ::wgpu::TextureSampleType::Sint; break;
        case WgslSampleType::Uint: e.texture.sampleType = ::wgpu::TextureSampleType::Uint; break;
        case WgslSampleType::Depth: e.texture.sampleType = ::wgpu::TextureSampleType::Depth; break;
        }
        break;
    case WgslResource::StorageTexture:
        e.storageTexture.viewDimension = viewDimension(t.dimension);
        e.storageTexture.format = storageFormat(t.format).value_or(::wgpu::TextureFormat::Undefined);
        e.storageTexture.access = t.access == WgslAccess::Read    ? ::wgpu::StorageTextureAccess::ReadOnly
                                  : t.access == WgslAccess::Write ? ::wgpu::StorageTextureAccess::WriteOnly
                                                                  : ::wgpu::StorageTextureAccess::ReadWrite;
        break;
    }
    return e;
}

// ------------------------------------------------------------ Effect

Effect::Effect(::wgpu::Device device, Package package) : device_(std::move(device)), pkg_(std::move(package)) {}

std::string Effect::passName(const PassRec& pass) const {
    return std::string(pkg_.str(pkg_.techniques()[pass.technique].name)) + "/" + std::string(pkg_.str(pass.name));
}

void Effect::setSampleType(std::string_view binding, ::wgpu::TextureSampleType type) {
    sampleTypes_[std::string(binding)] = type;
}

const PassLayout* Effect::layout(const PassRec& pass) {
    const uint32_t index = passIndex(pass);
    if (auto it = layouts_.find(index); it != layouts_.end()) return &it->second;
    const std::string name = passName(pass);

    // Only what this pass's code reads: stageMask is per pass.
    std::vector<std::vector<::wgpu::BindGroupLayoutEntry>> groups;
    const auto add = [&](uint32_t group, ::wgpu::BindGroupLayoutEntry entry) -> bool {
        if (group >= kWgslGroups) {
            fail(name + ": WGSL group " + std::to_string(group) + " is past WebGPU's " +
                 std::to_string(kWgslGroups));
            return false;
        }
        if (groups.size() <= group) groups.resize(group + 1);
        groups[group].push_back(entry);
        return true;
    };
    for (const BindingRec& b : pkg_.bindings(pass)) {
        if (!b.stageMask) continue;
        const std::string_view bindingName = pkg_.str(b.name);
        if (b.wgslGroup == kNone || b.wgslType.size == 0) {
            fail(name + ": '" + std::string(bindingName) + "' has no WGSL binding; was the package cooked for WGSL?");
            return nullptr;
        }
        const std::optional<WgslType> type = parseWgslType(pkg_.str(b.wgslType));
        if (!type) {
            fail(name + ": no bind group layout entry for '" + std::string(bindingName) + "' (" +
                 std::string(pkg_.str(b.wgslType)) + ")");
            return nullptr;
        }
        auto hint = sampleTypes_.find(bindingName);
        ::wgpu::BindGroupLayoutEntry entry =
            layoutEntry(*type, hint != sampleTypes_.end() ? hint->second : ::wgpu::TextureSampleType::Float);
        entry.binding = b.wgslBinding;
        entry.visibility = stageFlags(b.stageMask);
        if (!add(b.wgslGroup, entry)) return nullptr;
    }

    PassLayout l;
    if (pass.pushConstantBlock != kNone && pass.pushConstantStages) {
        const BlockRec& block = pkg_.blocks()[pass.pushConstantBlock];
        if (block.wgslGroup == kNone) {
            fail(name + ": the push block has no WGSL binding");
            return nullptr;
        }
        ::wgpu::BindGroupLayoutEntry entry{};
        entry.binding = block.wgslBinding;
        entry.visibility = stageFlags(pass.pushConstantStages);
        entry.buffer.type = ::wgpu::BufferBindingType::Uniform;
        entry.buffer.hasDynamicOffset = true;
        entry.buffer.minBindingSize = block.size[targetIndex(Target::Wgsl)];
        if (!add(block.wgslGroup, entry)) return nullptr;
        l.pushGroup = block.wgslGroup;
        l.pushSize = block.size[targetIndex(Target::Wgsl)];
    }

    for (uint32_t g = 0; g < groups.size(); ++g) {
        const std::string label = name + " group " + std::to_string(g);
        ::wgpu::BindGroupLayoutDescriptor d{};
        d.label = std::string_view(label);
        d.entryCount = groups[g].size();
        d.entries = groups[g].data();
        l.groups.push_back(device_.CreateBindGroupLayout(&d));
    }
    ::wgpu::PipelineLayoutDescriptor d{};
    d.label = std::string_view(name);
    d.bindGroupLayoutCount = l.groups.size();
    d.bindGroupLayouts = l.groups.data();
    l.pipelineLayout = device_.CreatePipelineLayout(&d);
    return &layouts_.emplace(index, std::move(l)).first->second;
}

::wgpu::ShaderModule Effect::module(const StageRec& stage) {
    if (auto it = modules_.find(stage.code.offset); it != modules_.end()) return it->second;
    const std::span<const std::byte> code = pkg_.code(stage);
    std::string_view text(reinterpret_cast<const char*>(code.data()), code.size());
    // Code is padded to 4 bytes with zeros.
    while (!text.empty() && text.back() == '\0') text.remove_suffix(1);
    ::wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = text;
    const std::string label(pkg_.str(stage.entryPoint));
    ::wgpu::ShaderModuleDescriptor d{};
    d.nextInChain = &wgsl;
    d.label = std::string_view(label);
    ::wgpu::ShaderModule m = device_.CreateShaderModule(&d);
    modules_.emplace(stage.code.offset, m);
    return m;
}

::wgpu::RenderPipeline Effect::renderPipeline(const PassRec& pass, const PipelineDesc& desc) {
    const std::string name = passName(pass);
    const StageRec* vs = pkg_.findStage(pass, Stage::Vertex, Target::Wgsl);
    const StageRec* fs = pkg_.findStage(pass, Stage::Fragment, Target::Wgsl);
    if (!vs) {
        fail(name + ": not a graphics pass, or no WGSL");
        return nullptr;
    }
    if (desc.colorFormats.size() < pass.colorTargets) {
        fail(name + ": writes " + std::to_string(pass.colorTargets) + " color targets, desc has " +
             std::to_string(desc.colorFormats.size()));
        return nullptr;
    }
    if (desc.colorFormats.size() > kMaxColorTargets) {
        fail(name + ": more than 8 color formats");
        return nullptr;
    }

    // Vertex inputs, matched against the application's table.
    struct Attr {
        uint32_t buffer;
        ::wgpu::VertexAttribute attribute;
    };
    std::vector<Attr> attrs;
    for (const VertexInputRec& in : pkg_.vertexInputs(pass)) {
        const VertexAttribute* found = nullptr;
        for (const VertexAttribute& a : desc.vertexAttributes) {
            const bool bySemantic = in.semantic.size && equalNoCase(a.name, pkg_.str(in.semantic)) &&
                                    a.semanticIndex == in.semanticIndex;
            if (bySemantic || a.name == pkg_.str(in.name)) {
                found = &a;
                break;
            }
        }
        if (!found) {
            fail(name + ": no vertex attribute for input '" + std::string(pkg_.str(in.name)) + "'");
            return nullptr;
        }
        if (found->buffer >= desc.vertexBuffers.size()) {
            fail(name + ": input '" + std::string(pkg_.str(in.name)) + "' is in vertex buffer " +
                 std::to_string(found->buffer) + ", desc has " + std::to_string(desc.vertexBuffers.size()));
            return nullptr;
        }
        ::wgpu::VertexAttribute out{};
        if (static_cast<uint32_t>(found->format) != 0) {
            out.format = found->format;
        } else if (auto f = vertexFormat(in.scalar, in.components)) {
            out.format = *f;
        } else {
            fail(name + ": no default format for input '" + std::string(pkg_.str(in.name)) + "'");
            return nullptr;
        }
        out.offset = found->offset;
        out.shaderLocation = in.location;
        attrs.push_back({found->buffer, out});
    }
    // Buffers up to the highest one read; the others in between have no
    // attributes (a slot must still be bound for them).
    uint32_t bufferCount = 0;
    for (const Attr& a : attrs) bufferCount = std::max(bufferCount, a.buffer + 1);
    std::vector<std::vector<::wgpu::VertexAttribute>> perBuffer(bufferCount);
    for (const Attr& a : attrs) perBuffer[a.buffer].push_back(a.attribute);
    std::vector<::wgpu::VertexBufferLayout> buffers(bufferCount);
    for (uint32_t i = 0; i < bufferCount; ++i) {
        buffers[i].stepMode = desc.vertexBuffers[i].stepMode;
        buffers[i].arrayStride = desc.vertexBuffers[i].stride;
        buffers[i].attributeCount = perBuffer[i].size();
        buffers[i].attributes = perBuffer[i].data();
    }

    const State st = desc.override ? desc.override->apply(pass.state) : pass.state;

    std::string key;
    appendKey(key, passIndex(pass));
    appendKey(key, st);
    for (::wgpu::TextureFormat f : desc.colorFormats) appendKey(key, f);
    appendKey(key, desc.depthFormat);
    appendKey(key, desc.samples);
    for (const auto& b : desc.vertexBuffers) appendKey(key, b);
    key += '|';
    for (const Attr& a : attrs) {
        appendKey(key, a.buffer);
        appendKey(key, a.attribute.format);
        appendKey(key, a.attribute.offset);
        appendKey(key, a.attribute.shaderLocation);
    }
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;

    const PassLayout* pl = layout(pass);
    if (!pl) return nullptr;
    const ::wgpu::ShaderModule vsModule = module(*vs);
    const ::wgpu::ShaderModule fsModule = fs ? module(*fs) : nullptr;
    const std::string vsEntry(pkg_.str(vs->entryPoint));
    const std::string fsEntry = fs ? std::string(pkg_.str(fs->entryPoint)) : std::string();

    ::wgpu::BlendState blend[kMaxColorTargets]{};
    ::wgpu::ColorTargetState targets[kMaxColorTargets]{};
    for (uint32_t i = 0; i < desc.colorFormats.size(); ++i) {
        const BlendTarget& t = st.targets[i];
        targets[i].format = desc.colorFormats[i];
        // Attachments the shader does not write keep their contents.
        targets[i].writeMask =
            i < pass.colorTargets ? static_cast<::wgpu::ColorWriteMask>(t.writeMask & 0xF) : ::wgpu::ColorWriteMask::None;
        if (t.enable && i < pass.colorTargets) {
            blend[i].color = {blendOp(t.colorOp), blendFactor(t.srcColor), blendFactor(t.dstColor)};
            blend[i].alpha = {blendOp(t.alphaOp), blendFactor(t.srcAlpha), blendFactor(t.dstAlpha)};
            targets[i].blend = &blend[i];
        }
    }
    ::wgpu::FragmentState fragment{};
    fragment.module = fsModule;
    fragment.entryPoint = std::string_view(fsEntry);
    fragment.targetCount = desc.colorFormats.size();
    fragment.targets = targets;

    ::wgpu::DepthStencilState depth{};
    depth.format = desc.depthFormat;
    depth.depthWriteEnabled = st.depthTest && st.depthWrite;
    depth.depthCompare = st.depthTest ? compareFunction(st.depthCompare) : ::wgpu::CompareFunction::Always;
    depth.depthBias = static_cast<int32_t>(std::lround(st.depthBiasConstant));
    depth.depthBiasSlopeScale = st.depthBiasSlope;

    const std::string label = desc.label.empty() ? name : std::string(desc.label);
    ::wgpu::RenderPipelineDescriptor d{};
    d.label = std::string_view(label);
    d.layout = pl->pipelineLayout;
    d.vertex.module = vsModule;
    d.vertex.entryPoint = std::string_view(vsEntry);
    d.vertex.bufferCount = buffers.size();
    d.vertex.buffers = buffers.data();
    d.primitive.topology = topology(st.topology);
    d.primitive.cullMode = cullMode(st.cull);
    d.primitive.frontFace = frontFace(st.frontFace);
    d.depthStencil = desc.depthFormat != ::wgpu::TextureFormat::Undefined ? &depth : nullptr;
    d.multisample.count = desc.samples;
    d.fragment = fs ? &fragment : nullptr;

    ::wgpu::RenderPipeline p = device_.CreateRenderPipeline(&d);
    pipelines_.emplace(std::move(key), p);
    return p;
}

::wgpu::BindGroup Effect::bindGroup(const PassRec& pass, uint32_t group, std::span<const Resource> resources,
                                    std::string_view label) {
    const PassLayout* pl = layout(pass);
    if (!pl) return nullptr;
    const std::string name = passName(pass);
    if (group >= pl->groups.size()) {
        fail(name + ": has no group " + std::to_string(group));
        return nullptr;
    }

    const auto find = [&](std::string_view bindingName) -> const Resource* {
        for (const Resource& r : resources)
            if (r.name == bindingName) return &r;
        return nullptr;
    };
    std::vector<::wgpu::BindGroupEntry> entries;
    const auto add = [&](std::string_view bindingName, uint32_t binding, uint64_t size) -> bool {
        const Resource* r = find(bindingName);
        if (!r || (!r->buffer && !r->view && !r->sampler)) {
            fail(name + ": nothing given for '" + std::string(bindingName) + "' (group " + std::to_string(group) + ")");
            return false;
        }
        ::wgpu::BindGroupEntry e{};
        e.binding = binding;
        e.buffer = r->buffer;
        e.offset = r->offset;
        e.size = size ? size : r->size;
        e.textureView = r->view;
        e.sampler = r->sampler;
        entries.push_back(e);
        return true;
    };
    for (const BindingRec& b : pkg_.bindings(pass)) {
        if (!b.stageMask || b.wgslGroup != group) continue;
        if (!add(pkg_.str(b.name), b.wgslBinding, 0)) return nullptr;
    }
    if (group == pl->pushGroup) {
        const BlockRec& block = pkg_.blocks()[pass.pushConstantBlock];
        // A dynamic-offset binding covers one block; the offset moves it.
        if (!add(pkg_.str(block.name), block.wgslBinding, pl->pushSize)) return nullptr;
    }

    const std::string fallback = name + " group " + std::to_string(group);
    ::wgpu::BindGroupDescriptor d{};
    d.label = label.empty() ? std::string_view(fallback) : label;
    d.layout = pl->groups[group];
    d.entryCount = entries.size();
    d.entries = entries.data();
    return device_.CreateBindGroup(&d);
}

}  // namespace sfx::wgpu

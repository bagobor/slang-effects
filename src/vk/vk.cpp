#include "sfx/vk.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace sfx::vk {

// ------------------------------------------------------------ conversions

VkShaderStageFlags stageFlags(uint32_t m) {
    VkShaderStageFlags f = 0;
    if (m & stageBit(Stage::Vertex)) f |= VK_SHADER_STAGE_VERTEX_BIT;
    if (m & stageBit(Stage::Fragment)) f |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (m & stageBit(Stage::Compute)) f |= VK_SHADER_STAGE_COMPUTE_BIT;
    return f;
}

VkDescriptorType descriptorType(BindingKind k) {
    switch (k) {
    case BindingKind::UniformBuffer: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case BindingKind::SampledTexture: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    case BindingKind::StorageTexture: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    case BindingKind::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
    case BindingKind::CombinedTextureSampler: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    case BindingKind::StorageBuffer:
    case BindingKind::ReadOnlyStorageBuffer: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

VkBlendFactor blendFactor(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero: return VK_BLEND_FACTOR_ZERO;
    case BlendFactor::One: return VK_BLEND_FACTOR_ONE;
    case BlendFactor::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
    case BlendFactor::OneMinusSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BlendFactor::DstColor: return VK_BLEND_FACTOR_DST_COLOR;
    case BlendFactor::OneMinusDstColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case BlendFactor::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    }
    return VK_BLEND_FACTOR_ONE;
}

VkBlendOp blendOp(BlendOp op) {
    switch (op) {
    case BlendOp::Add: return VK_BLEND_OP_ADD;
    case BlendOp::Subtract: return VK_BLEND_OP_SUBTRACT;
    case BlendOp::ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case BlendOp::Min: return VK_BLEND_OP_MIN;
    case BlendOp::Max: return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

VkCompareOp compareOp(CompareOp op) {
    switch (op) {
    case CompareOp::Never: return VK_COMPARE_OP_NEVER;
    case CompareOp::Less: return VK_COMPARE_OP_LESS;
    case CompareOp::Equal: return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater: return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always: return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_ALWAYS;
}

VkCullModeFlags cullMode(CullMode m) {
    switch (m) {
    case CullMode::None: return VK_CULL_MODE_NONE;
    case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
    case CullMode::Back: return VK_CULL_MODE_BACK_BIT;
    }
    return VK_CULL_MODE_NONE;
}

VkFrontFace frontFace(FrontFace f) {
    return f == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
}

VkPrimitiveTopology topology(Topology t) {
    switch (t) {
    case Topology::TriangleList: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case Topology::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case Topology::LineList: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case Topology::LineStrip: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case Topology::PointList: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

VkFormat vertexFormat(ScalarType s, uint32_t n) {
    static const VkFormat f32[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT,
                                   VK_FORMAT_R32G32B32A32_SFLOAT};
    static const VkFormat i32[] = {VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT,
                                   VK_FORMAT_R32G32B32A32_SINT};
    static const VkFormat u32[] = {VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT,
                                   VK_FORMAT_R32G32B32A32_UINT};
    static const VkFormat f16[] = {VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT,
                                   VK_FORMAT_R16G16B16A16_SFLOAT};
    if (n < 1 || n > 4) return VK_FORMAT_UNDEFINED;
    switch (s) {
    case ScalarType::Float32: return f32[n - 1];
    case ScalarType::Int32: return i32[n - 1];
    case ScalarType::UInt32: return u32[n - 1];
    case ScalarType::Float16: return f16[n - 1];
    default: return VK_FORMAT_UNDEFINED;
    }
}

// ------------------------------------------------------------ helpers

namespace {

bool equalNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

template <class T>
void appendKey(std::string& key, const T& v) {
    key.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

constexpr uint32_t kAllStages = (1u << kStageCount) - 1;

}  // namespace

// ------------------------------------------------------------ Effect

Effect::Effect(VkDevice device, Package package, const VkAllocationCallbacks* allocator)
    : device_(device), pkg_(std::move(package)), alloc_(allocator) {}

Effect::~Effect() {
    for (auto& [k, p] : pipelines_) vkDestroyPipeline(device_, p, alloc_);
    for (auto& [k, l] : layouts_) vkDestroyPipelineLayout(device_, l.pipelineLayout, alloc_);
    for (auto& [k, m] : modules_) vkDestroyShaderModule(device_, m, alloc_);
    for (VkDescriptorSetLayout s : sets_) vkDestroyDescriptorSetLayout(device_, s, alloc_);
}

bool Effect::buildSetLayouts() {
    if (setsBuilt_) return setsOk_;
    setsBuilt_ = true;

    // (set, binding) -> merged binding over every pass.
    struct Merged {
        BindingKind kind;
        uint32_t count, stages;
        std::string_view name;
    };
    std::map<std::pair<uint32_t, uint32_t>, Merged> merged;
    for (const auto& p : pkg_.passes()) {
        for (const auto& b : pkg_.bindings(p)) {
            // The reader refuses these; a package built in memory may not
            // have been read. Bounds perSet below.
            if (b.set >= kMaxDescriptorSets) {
                fail("binding '" + std::string(pkg_.str(b.name)) + "' is in set " + std::to_string(b.set));
                return false;
            }
            if (b.count == 0) {
                fail("binding '" + std::string(pkg_.str(b.name)) + "' is an unbounded array; not supported yet");
                return false;
            }
            auto [it, fresh] = merged.try_emplace({b.set, b.binding}, Merged{b.kind, b.count, 0, pkg_.str(b.name)});
            Merged& m = it->second;
            if (!fresh && (m.kind != b.kind || m.count != b.count)) {
                fail("set " + std::to_string(b.set) + " binding " + std::to_string(b.binding) + " is '" +
                     std::string(m.name) + "' in one pass and '" + std::string(pkg_.str(b.name)) + "' in another");
                return false;
            }
            m.stages |= b.stageMask;
        }
    }

    uint32_t count = 0;
    for (auto& [key, m] : merged) count = std::max(count, key.first + 1);
    std::vector<std::vector<VkDescriptorSetLayoutBinding>> perSet(count);
    for (auto& [key, m] : merged) {
        VkDescriptorSetLayoutBinding lb{};
        lb.binding = key.second;
        lb.descriptorType = descriptorType(m.kind);
        lb.descriptorCount = m.count;
        // A global no pass's code reads still needs valid stage flags.
        lb.stageFlags = stageFlags(m.stages ? m.stages : kAllStages);
        perSet[key.first].push_back(lb);
    }
    sets_.assign(count, VK_NULL_HANDLE);
    for (uint32_t s = 0; s < count; ++s) {
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ci.bindingCount = uint32_t(perSet[s].size());
        ci.pBindings = perSet[s].data();
        if (VkResult r = vkCreateDescriptorSetLayout(device_, &ci, alloc_, &sets_[s]); r != VK_SUCCESS) {
            fail("vkCreateDescriptorSetLayout failed: " + std::to_string(r));
            return false;
        }
    }
    setsOk_ = true;
    return true;
}

uint32_t Effect::setCount() const { return uint32_t(sets_.size()); }

VkDescriptorSetLayout Effect::setLayout(uint32_t set) {
    if (!buildSetLayouts()) return VK_NULL_HANDLE;
    if (set >= sets_.size()) {
        fail("set " + std::to_string(set) + " is not used by this package");
        return VK_NULL_HANDLE;
    }
    return sets_[set];
}

const PassLayout* Effect::layout(const PassRec& pass) {
    uint32_t index = passIndex(pass);
    if (auto it = layouts_.find(index); it != layouts_.end()) return &it->second;
    if (!buildSetLayouts()) return nullptr;

    PassLayout l;
    l.setCount = uint32_t(sets_.size());
    // The push range is package-wide, like the set layouts: the stages any
    // pass reads it from. Every pass then has an identically defined layout,
    // so a pipeline switch never disturbs bound descriptor sets (Vulkan's
    // "compatible for set N" also compares push constant ranges). A package
    // has at most one push block (SFX205).
    uint32_t pushStages = 0;
    uint32_t pushBlock = kNone;
    for (const auto& p : pkg_.passes()) {
        if (p.pushConstantBlock == kNone) continue;
        uint32_t stages = p.pushConstantStages;
        if (!stages)  // not recorded: every stage of that pass
            for (const auto& s : pkg_.stages(p)) stages |= stageBit(s.stage);
        pushStages |= stages;
        pushBlock = p.pushConstantBlock;
    }
    VkPushConstantRange range{};
    if (pushBlock != kNone) {
        l.pushBlock = &pkg_.blocks()[pushBlock];
        l.pushSize = l.pushBlock->size[targetIndex(Target::SpirV)];
        l.pushStages = stageFlags(pushStages);
        range = {l.pushStages, 0, l.pushSize};
    }
    VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    ci.setLayoutCount = l.setCount;
    ci.pSetLayouts = sets_.data();
    ci.pushConstantRangeCount = l.pushSize ? 1 : 0;
    ci.pPushConstantRanges = &range;
    if (VkResult r = vkCreatePipelineLayout(device_, &ci, alloc_, &l.pipelineLayout); r != VK_SUCCESS) {
        fail("vkCreatePipelineLayout failed: " + std::to_string(r));
        return nullptr;
    }
    return &layouts_.emplace(index, l).first->second;
}

VkShaderModule Effect::module(const StageRec& stage) {
    if (auto it = modules_.find(stage.code.offset); it != modules_.end()) return it->second;
    auto code = pkg_.spirv(stage);
    if (code.empty()) {
        fail("stage has no SPIR-V code");
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = code.size_bytes();
    ci.pCode = code.data();
    VkShaderModule m = VK_NULL_HANDLE;
    if (VkResult r = vkCreateShaderModule(device_, &ci, alloc_, &m); r != VK_SUCCESS) {
        fail("vkCreateShaderModule failed: " + std::to_string(r));
        return VK_NULL_HANDLE;
    }
    modules_.emplace(stage.code.offset, m);
    return m;
}

VkPipeline Effect::graphicsPipeline(const PassRec& pass, const PipelineDesc& desc) {
    const std::string passName =
        std::string(pkg_.str(pkg_.techniques()[pass.technique].name)) + "/" + std::string(pkg_.str(pass.name));
    const StageRec* vs = pkg_.findStage(pass, Stage::Vertex, Target::SpirV);
    const StageRec* fs = pkg_.findStage(pass, Stage::Fragment, Target::SpirV);
    if (!vs) {
        fail(passName + ": not a graphics pass, or no SPIR-V");
        return VK_NULL_HANDLE;
    }
    if (desc.colorFormats.size() < pass.colorTargets) {
        fail(passName + ": writes " + std::to_string(pass.colorTargets) + " color targets, desc has " +
             std::to_string(desc.colorFormats.size()));
        return VK_NULL_HANDLE;
    }
    if (desc.colorFormats.size() > kMaxColorTargets) {
        fail(passName + ": more than 8 color formats");
        return VK_NULL_HANDLE;
    }

    // Vertex inputs, matched against the application's table.
    std::vector<VkVertexInputAttributeDescription> attrs;
    for (const auto& in : pkg_.vertexInputs(pass)) {
        const VertexAttribute* found = nullptr;
        for (const auto& a : desc.vertexAttributes) {
            bool bySemantic = in.semantic.size && equalNoCase(a.name, pkg_.str(in.semantic)) &&
                              a.semanticIndex == in.semanticIndex;
            if (bySemantic || a.name == pkg_.str(in.name)) {
                found = &a;
                break;
            }
        }
        if (!found) {
            std::string sem(pkg_.str(in.semantic));
            fail(passName + ": no vertex attribute for input '" + std::string(pkg_.str(in.name)) + "'" +
                 (sem.empty() ? "" : " (" + sem + std::to_string(in.semanticIndex) + ")"));
            return VK_NULL_HANDLE;
        }
        VkFormat f = found->format != VK_FORMAT_UNDEFINED ? found->format : vertexFormat(in.scalar, in.components);
        if (f == VK_FORMAT_UNDEFINED) {
            fail(passName + ": no default format for input '" + std::string(pkg_.str(in.name)) + "'");
            return VK_NULL_HANDLE;
        }
        attrs.push_back({in.location, found->binding, f, found->offset});
    }
    // Only the bindings this pass reads: a pipeline that declares one it never
    // reads leaves the caller wondering whether a buffer must be bound there.
    std::vector<VkVertexInputBindingDescription> binds;
    for (uint32_t i = 0; i < desc.vertexBindings.size(); ++i) {
        bool read = false;
        for (const auto& a : attrs) read = read || a.binding == i;
        if (read) binds.push_back({i, desc.vertexBindings[i].stride, desc.vertexBindings[i].rate});
    }

    State st = desc.override ? desc.override->apply(pass.state) : pass.state;

    // Cache key: everything below that shapes the pipeline.
    std::string key;
    appendKey(key, passIndex(pass));
    appendKey(key, st);
    for (VkFormat f : desc.colorFormats) appendKey(key, f);
    appendKey(key, desc.depthFormat);
    appendKey(key, desc.stencilFormat);
    appendKey(key, desc.renderPass);
    appendKey(key, desc.subpass);
    appendKey(key, desc.samples);
    for (const auto& b : binds) appendKey(key, b);
    key += '|';
    for (const auto& a : attrs) appendKey(key, a);
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;

    const PassLayout* pl = layout(pass);
    if (!pl) return VK_NULL_HANDLE;

    VkPipelineShaderStageCreateInfo stages[2]{};
    uint32_t stageCount = 0;
    std::string names[2];
    for (const StageRec* s : {vs, fs}) {
        if (!s) continue;
        VkShaderModule m = module(*s);
        if (!m) return VK_NULL_HANDLE;
        names[stageCount] = std::string(pkg_.str(s->entryPoint));
        auto& ci = stages[stageCount];
        ci.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage = s->stage == Stage::Vertex ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
        ci.module = m;
        ++stageCount;
    }
    for (uint32_t i = 0; i < stageCount; ++i) stages[i].pName = names[i].c_str();

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = uint32_t(binds.size());
    vi.pVertexBindingDescriptions = binds.data();
    vi.vertexAttributeDescriptionCount = uint32_t(attrs.size());
    vi.pVertexAttributeDescriptions = attrs.data();

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = topology(st.topology);

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = cullMode(st.cull);
    rs.frontFace = frontFace(st.frontFace);
    rs.depthBiasEnable = st.depthBiasConstant != 0.f || st.depthBiasSlope != 0.f;
    rs.depthBiasConstantFactor = st.depthBiasConstant;
    rs.depthBiasSlopeFactor = st.depthBiasSlope;
    rs.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = desc.samples;

    // With dynamic rendering the attachments are known; without a depth
    // attachment depth state is meaningless, so leave it off.
    bool hasDepth = desc.renderPass || desc.depthFormat != VK_FORMAT_UNDEFINED;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = hasDepth && st.depthTest;
    ds.depthWriteEnable = hasDepth && st.depthTest && st.depthWrite;
    ds.depthCompareOp = compareOp(st.depthCompare);

    VkPipelineColorBlendAttachmentState blend[kMaxColorTargets]{};
    for (uint32_t i = 0; i < desc.colorFormats.size(); ++i) {
        const BlendTarget& t = st.targets[i];
        auto& b = blend[i];
        b.blendEnable = t.enable ? VK_TRUE : VK_FALSE;
        b.srcColorBlendFactor = blendFactor(t.srcColor);
        b.dstColorBlendFactor = blendFactor(t.dstColor);
        b.colorBlendOp = blendOp(t.colorOp);
        b.srcAlphaBlendFactor = blendFactor(t.srcAlpha);
        b.dstAlphaBlendFactor = blendFactor(t.dstAlpha);
        b.alphaBlendOp = blendOp(t.alphaOp);
        // Attachments the shader does not write keep their contents.
        b.colorWriteMask = i < pass.colorTargets ? VkColorComponentFlags(t.writeMask & 0xF) : 0;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = uint32_t(desc.colorFormats.size());
    cb.pAttachments = blend;

    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;

    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = uint32_t(desc.colorFormats.size());
    rendering.pColorAttachmentFormats = desc.colorFormats.data();
    rendering.depthAttachmentFormat = desc.depthFormat;
    rendering.stencilAttachmentFormat = desc.stencilFormat;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.pNext = desc.renderPass ? nullptr : &rendering;
    ci.stageCount = stageCount;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = pl->pipelineLayout;
    ci.renderPass = desc.renderPass;
    ci.subpass = desc.subpass;

    VkPipeline p = VK_NULL_HANDLE;
    if (VkResult r = vkCreateGraphicsPipelines(device_, cache_, 1, &ci, alloc_, &p); r != VK_SUCCESS) {
        fail(passName + ": vkCreateGraphicsPipelines failed: " + std::to_string(r));
        return VK_NULL_HANDLE;
    }
    pipelines_.emplace(std::move(key), p);
    return p;
}

VkPipeline Effect::computePipeline(const PassRec& pass) {
    std::string key = "c";
    appendKey(key, passIndex(pass));
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;

    const StageRec* cs = pkg_.findStage(pass, Stage::Compute, Target::SpirV);
    if (!cs) {
        fail(std::string(pkg_.str(pass.name)) + ": not a compute pass, or no SPIR-V");
        return VK_NULL_HANDLE;
    }
    const PassLayout* pl = layout(pass);
    VkShaderModule m = pl ? module(*cs) : VK_NULL_HANDLE;
    if (!m) return VK_NULL_HANDLE;
    std::string entry(pkg_.str(cs->entryPoint));

    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = m;
    ci.stage.pName = entry.c_str();
    ci.layout = pl->pipelineLayout;
    VkPipeline p = VK_NULL_HANDLE;
    if (VkResult r = vkCreateComputePipelines(device_, cache_, 1, &ci, alloc_, &p); r != VK_SUCCESS) {
        fail(std::string(pkg_.str(pass.name)) + ": vkCreateComputePipelines failed: " + std::to_string(r));
        return VK_NULL_HANDLE;
    }
    pipelines_.emplace(std::move(key), p);
    return p;
}

}  // namespace sfx::vk

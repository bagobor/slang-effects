// sfx_vk: Vulkan objects for a package's passes.
//
// Makes descriptor set layouts, pipeline layouts, shader modules and
// pipelines; nothing else. Buffers, images, descriptor sets and command
// buffers stay the application's.
//
// Set layouts are per package, not per pass: every pass of a module sees
// the module's globals at the same set and binding, and each binding's stage
// flags are the union over all passes. The push constant range is the same
// for every pass too. A descriptor set made for one pass therefore binds with
// every other pass of the same package, and stays bound across a switch
// between their pipelines.
#pragma once

#include "sfx/package.h"

#include <vulkan/vulkan.h>

#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfx::vk {

// ------------------------------------------------------------ conversions

VkShaderStageFlags stageFlags(uint32_t stageMask);
VkDescriptorType descriptorType(BindingKind kind);
VkBlendFactor blendFactor(BlendFactor f);
VkBlendOp blendOp(BlendOp op);
VkCompareOp compareOp(CompareOp op);
VkCullModeFlags cullMode(CullMode m);
VkFrontFace frontFace(FrontFace f);
VkPrimitiveTopology topology(Topology t);
// The format a vertex input reads with no conversion: float3 -> R32G32B32_SFLOAT.
VkFormat vertexFormat(ScalarType scalar, uint32_t components);

// ------------------------------------------------------------ pipelines

// One attribute of the application's vertex layout. `name` matches a pass's
// input by semantic (case-insensitive, with semanticIndex) or by its field
// path ("v.position"). Attributes no pass reads are ignored, so one table
// can serve every pass that draws the same vertices.
struct VertexAttribute {
    std::string_view name;
    uint32_t semanticIndex = 0;
    uint32_t binding = 0;
    uint32_t offset = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;  // UNDEFINED: vertexFormat() of the input
};

struct VertexBinding {
    uint32_t stride = 0;
    VkVertexInputRate rate = VK_VERTEX_INPUT_RATE_VERTEX;
};

struct PipelineDesc {
    // Attachments. With renderPass null the pipeline is for dynamic rendering
    // (Vulkan 1.3 or VK_KHR_dynamic_rendering).
    std::span<const VkFormat> colorFormats;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat stencilFormat = VK_FORMAT_UNDEFINED;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    uint32_t subpass = 0;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;

    // Index i is binding i. The pipeline declares only the bindings its
    // pass's attributes read, so one list can serve every pass.
    std::span<const VertexBinding> vertexBindings;
    std::span<const VertexAttribute> vertexAttributes;

    const StateOverride* override = nullptr;
};

struct PassLayout {
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    uint32_t setCount = 0;                 // sets 0..setCount-1 in the layout
    VkShaderStageFlags pushStages = 0;     // pass these to vkCmdPushConstants (package-wide)
    uint32_t pushSize = 0;
    const BlockRec* pushBlock = nullptr;
};

// The Vulkan side of one package. Not thread-safe; owns every object it
// makes and destroys them with itself. Errors return null handles and set
// error().
class Effect {
public:
    Effect(VkDevice device, Package package, const VkAllocationCallbacks* allocator = nullptr);
    ~Effect();
    Effect(const Effect&) = delete;
    Effect& operator=(const Effect&) = delete;

    const Package& package() const { return pkg_; }
    VkDevice device() const { return device_; }
    const std::string& error() const { return error_; }

    // Optional VkPipelineCache used for every pipeline.
    void setPipelineCache(VkPipelineCache cache) { cache_ = cache; }

    // Layout of `set`, shared by all passes; an empty layout for a set number
    // no global uses. Null if the package's bindings cannot be expressed.
    VkDescriptorSetLayout setLayout(uint32_t set);
    uint32_t setCount() const;

    const PassLayout* layout(const PassRec& pass);

    // Pipelines are cached by pass, resolved state, attachments and vertex
    // layout: asking again with an equal desc returns the same handle.
    VkPipeline graphicsPipeline(const PassRec& pass, const PipelineDesc& desc);
    VkPipeline computePipeline(const PassRec& pass);

    // Convenience: by technique and pass name.
    const PassRec* pass(std::string_view technique, std::string_view pass = "main") const {
        return pkg_.findPass(technique, pass);
    }

private:
    VkShaderModule module(const StageRec& stage);
    bool buildSetLayouts();
    uint32_t passIndex(const PassRec& p) const { return uint32_t(&p - pkg_.passes().data()); }
    void fail(std::string msg) { error_ = std::move(msg); }

    VkDevice device_;
    Package pkg_;
    const VkAllocationCallbacks* alloc_;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    std::string error_;

    bool setsBuilt_ = false, setsOk_ = false;
    std::vector<VkDescriptorSetLayout> sets_;
    std::map<uint32_t, VkShaderModule> modules_;        // by code offset
    std::map<uint32_t, PassLayout> layouts_;            // by pass index
    std::map<std::string, VkPipeline> pipelines_;       // by key bytes
};

}  // namespace sfx::vk

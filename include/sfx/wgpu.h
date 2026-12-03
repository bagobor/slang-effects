#pragma once

// WebGPU objects for a package's passes: bind group layouts, pipeline
// layouts, shader modules, render pipelines, and bind groups filled by
// binding name. Written against webgpu_cpp.h as Dawn and Emscripten's
// emdawnwebgpu port provide it. Thin, like sfx::vk: the application keeps its
// buffers, textures, samplers, passes and draws.
//
// Layouts are per pass and hold only what the pass's code reads. A
// ParameterBlock's whole group would often go over WebGPU's per-stage limits
// (16 sampled textures, 16 samplers) where every pass on its own is well
// inside them; a bind group is therefore made for one pass and group, and a
// group the pass reads nothing from has an empty layout that still needs an
// (empty) bind group set.
//
// The push-constant block is a uniform buffer at PassLayout::pushGroup with a
// dynamic offset: one bind group over a buffer of blocks, and the offset
// passed to SetBindGroup picks the block for a draw.

#include "sfx/package.h"
#include "sfx/wgsl.h"

#include <webgpu/webgpu_cpp.h>

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfx::wgpu {

// ------------------------------------------------------------ conversions

::wgpu::ShaderStage stageFlags(uint32_t stageMask);
::wgpu::BlendFactor blendFactor(BlendFactor f);
::wgpu::BlendOperation blendOp(BlendOp op);
::wgpu::CompareFunction compareFunction(CompareOp op);
::wgpu::CullMode cullMode(CullMode m);
::wgpu::FrontFace frontFace(FrontFace f);
::wgpu::PrimitiveTopology topology(Topology t);
std::optional<::wgpu::VertexFormat> vertexFormat(ScalarType scalar, uint32_t components);
// The layout entry for a WGSL declaration, without binding and visibility.
// `floatSampleType` replaces Float for a float texture (UnfilterableFloat).
::wgpu::BindGroupLayoutEntry layoutEntry(const WgslType& type,
                                         ::wgpu::TextureSampleType floatSampleType = ::wgpu::TextureSampleType::Float);

// ------------------------------------------------------------ descriptions

// One vertex attribute the application provides, matched to a pass's input
// by name ("input.position") or by semantic and index, as in sfx::vk.
struct VertexAttribute {
    std::string_view name;
    uint32_t semanticIndex = 0;
    uint32_t buffer = 0;                 // vertex buffer slot
    uint64_t offset = 0;
    ::wgpu::VertexFormat format{};       // zero: vertexFormat() of the input
};

struct VertexBuffer {
    uint64_t stride = 0;
    ::wgpu::VertexStepMode stepMode = ::wgpu::VertexStepMode::Vertex;
};

// Where a pass draws. Blend, depth, culling, winding, topology and write
// masks come from the package (and `override`).
struct PipelineDesc {
    // One per colour attachment of the render pass; may be more than the
    // pass writes, and those get a write mask of zero.
    std::span<const ::wgpu::TextureFormat> colorFormats;
    ::wgpu::TextureFormat depthFormat = ::wgpu::TextureFormat::Undefined;  // none: no depth state
    uint32_t samples = 1;
    std::span<const VertexBuffer> vertexBuffers;
    std::span<const VertexAttribute> vertexAttributes;
    const StateOverride* override = nullptr;
    std::string_view label;              // empty: "technique/pass"
};

struct PassLayout {
    ::wgpu::PipelineLayout pipelineLayout;
    std::vector<::wgpu::BindGroupLayout> groups;  // 0..n-1, as the pipeline layout has them
    uint32_t pushGroup = kNone;                    // the push block's group, if the pass reads it
    uint32_t pushSize = 0;                         // its WGSL size: the bind group entry's size
};

// One bind group entry, named as the package names the binding:
// "frame.shadowCube", "material.uniforms", or a push block's name ("pc").
// Exactly one of buffer, view and sampler is set.
struct Resource {
    std::string_view name;
    ::wgpu::Buffer buffer;
    uint64_t offset = 0;
    uint64_t size = WGPU_WHOLE_SIZE;
    ::wgpu::TextureView view;
    ::wgpu::Sampler sampler;
};

// ------------------------------------------------------------ Effect

class Effect {
public:
    Effect(::wgpu::Device device, Package package);

    const Package& package() const { return pkg_; }
    const std::string& error() const { return error_; }

    const PassRec* pass(std::string_view technique, std::string_view pass = "main") const {
        return pkg_.findPass(technique, pass);
    }

    // A float texture binding read without a filtering sampler whose format
    // does not filter (a depth texture, R32F): its layout entry then says
    // UnfilterableFloat. Multisampled float textures always do. Set before
    // the first layout() of a pass that reads it.
    void setSampleType(std::string_view binding, ::wgpu::TextureSampleType type);

    // Null on failure; error() says why.
    const PassLayout* layout(const PassRec& pass);
    ::wgpu::RenderPipeline renderPipeline(const PassRec& pass, const PipelineDesc& desc);

    // A bind group for one of the pass's groups, from the resources named in
    // `resources`; names the group does not use are ignored, so one list can
    // serve every pass. A group the pass reads nothing from gets an empty
    // bind group. Null, with error() set, if a binding has no resource.
    ::wgpu::BindGroup bindGroup(const PassRec& pass, uint32_t group, std::span<const Resource> resources,
                                std::string_view label = {});

private:
    std::string passName(const PassRec& pass) const;
    uint32_t passIndex(const PassRec& p) const { return uint32_t(&p - pkg_.passes().data()); }
    ::wgpu::ShaderModule module(const StageRec& stage);
    void fail(std::string msg) { error_ = std::move(msg); }

    ::wgpu::Device device_;
    Package pkg_;
    std::string error_;
    std::map<std::string, ::wgpu::TextureSampleType, std::less<>> sampleTypes_;
    std::map<uint32_t, ::wgpu::ShaderModule> modules_;  // by code offset
    std::map<uint32_t, PassLayout> layouts_;            // by pass index
    std::map<std::string, ::wgpu::RenderPipeline> pipelines_;
};

}  // namespace sfx::wgpu

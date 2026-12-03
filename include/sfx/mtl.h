// sfx_mtl: Metal objects for a package's passes. Objective-C++ only.
//
// Makes libraries, render and compute pipeline states, and depth-stencil
// states, and binds a pass's parameters by name. Buffers, textures, samplers,
// command buffers and encoders stay the application's.
//
// How parameters reach a Metal shader (the package records each slot):
// - A ParameterBlock is an argument buffer at its own buffer slot. Fill it
//   with ParamWriter(pkg, block, Target::Metal): uniforms with set(),
//   resources with setTexture/setSampler/setBuffer below. Resources reached
//   through an argument buffer must be made resident with useResource on the
//   encoder, and samplers need supportArgumentBuffers = YES.
// - A ConstantBuffer or push-constant block is a plain buffer slot; small
//   ones can go through setBytes (see bindBytes).
// - A resource outside any block has its own texture, sampler or buffer slot.
// - Vertex buffer binding n is at buffer slot 30 - n (vertexBufferSlot), so
//   it never meets the parameters, which Slang numbers from 0 up.
//
// Clip space: Metal's normalized device y points up, Vulkan's down. The
// shaders are the same; flip y in the projection for one of the two.
#pragma once

#include "sfx/package.h"
#include "sfx/params.h"

#import <Metal/Metal.h>

#include <map>
#include <span>
#include <string>
#include <string_view>

namespace sfx::mtl {

// ------------------------------------------------------------ conversions

MTLBlendFactor blendFactor(BlendFactor f);
MTLBlendOperation blendOp(BlendOp op);
MTLCompareFunction compareOp(CompareOp op);
MTLCullMode cullMode(CullMode m);
MTLWinding frontFace(FrontFace f);
MTLPrimitiveType primitiveType(Topology t);
MTLPrimitiveTopologyClass topologyClass(Topology t);
// The format a vertex input reads with no conversion: float3 -> Float3.
MTLVertexFormat vertexFormat(ScalarType scalar, uint32_t components);

constexpr uint32_t vertexBufferSlot(uint32_t binding) { return kMetalBufferSlots - 1 - binding; }

// ------------------------------------------------------------ argument buffers

// 8-byte handles as a tier 2 argument buffer stores them.
uint64_t handle(id<MTLTexture> texture);
uint64_t handle(id<MTLSamplerState> sampler);
uint64_t handle(id<MTLBuffer> buffer, NSUInteger offset = 0);

// `name` is the member's name inside the block ("checker").
bool setTexture(ParamWriter& w, std::string_view name, id<MTLTexture> texture, uint32_t element = 0);
bool setSampler(ParamWriter& w, std::string_view name, id<MTLSamplerState> sampler, uint32_t element = 0);
bool setBuffer(ParamWriter& w, std::string_view name, id<MTLBuffer> buffer, NSUInteger offset = 0,
               uint32_t element = 0);

// ------------------------------------------------------------ pipelines

// One attribute of the application's vertex layout; matched to a pass's
// inputs as in sfx::vk (semantic + index, or field path).
struct VertexAttribute {
    std::string_view name;
    uint32_t semanticIndex = 0;
    uint32_t binding = 0;
    uint32_t offset = 0;
    MTLVertexFormat format = MTLVertexFormatInvalid;  // Invalid: vertexFormat() of the input
};

struct VertexBinding {
    uint32_t stride = 0;
    MTLVertexStepFunction step = MTLVertexStepFunctionPerVertex;
};

struct PipelineDesc {
    std::span<const MTLPixelFormat> colorFormats;
    MTLPixelFormat depthFormat = MTLPixelFormatInvalid;
    MTLPixelFormat stencilFormat = MTLPixelFormatInvalid;
    NSUInteger sampleCount = 1;

    std::span<const VertexBinding> vertexBindings;
    std::span<const VertexAttribute> vertexAttributes;

    const StateOverride* override = nullptr;
};

// Everything a draw needs from a pass: Metal splits it between the pipeline
// state, a depth-stencil state and encoder settings.
struct RenderPipeline {
    id<MTLRenderPipelineState> pipeline = nil;
    id<MTLDepthStencilState> depthStencil = nil;
    MTLCullMode cull = MTLCullModeNone;
    MTLWinding winding = MTLWindingCounterClockwise;
    float depthBias = 0.f, depthSlope = 0.f;
    MTLPrimitiveType primitive = MTLPrimitiveTypeTriangle;

    // Sets pipeline, depth-stencil state, cull mode, winding and depth bias.
    void apply(id<MTLRenderCommandEncoder> encoder) const;
};

// The Metal side of one package. Not thread-safe. Errors return null and set
// error().
class Effect {
public:
    Effect(id<MTLDevice> device, Package package);
    Effect(const Effect&) = delete;
    Effect& operator=(const Effect&) = delete;

    const Package& package() const { return pkg_; }
    id<MTLDevice> device() const { return device_; }
    const std::string& error() const { return error_; }

    // Cached by pass, resolved state, attachments and vertex layout.
    const RenderPipeline* renderPipeline(const PassRec& pass, const PipelineDesc& desc);
    id<MTLComputePipelineState> computePipeline(const PassRec& pass);
    MTLSize threadsPerThreadgroup(const PassRec& pass) const {
        return MTLSizeMake(pass.threadGroup[0], pass.threadGroup[1], pass.threadGroup[2]);
    }

    // Binds a pass parameter by name ("frame", "draw", "shadowMap") in every
    // stage of the pass that reads it. A ParameterBlock's name binds its
    // argument buffer. False, with error(), for a name the pass lacks or a
    // parameter of another kind.
    bool bindBuffer(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name, id<MTLBuffer> buffer,
                    NSUInteger offset = 0);
    bool bindBytes(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                   std::span<const std::byte> bytes);
    bool bindTexture(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name, id<MTLTexture> texture);
    bool bindSampler(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                     id<MTLSamplerState> sampler);

    bool bindBuffer(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name, id<MTLBuffer> buffer,
                    NSUInteger offset = 0);
    bool bindBytes(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                   std::span<const std::byte> bytes);
    bool bindTexture(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                     id<MTLTexture> texture);
    bool bindSampler(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                     id<MTLSamplerState> sampler);

    // Stages (MTLRenderStages) a pass reads `name` in; for useResource.
    MTLRenderStages renderStages(const PassRec& pass, std::string_view name) const;

private:
    struct Slot {
        uint32_t index = kNone;
        uint32_t stages = 0;  // stage bits
        BindingKind kind = BindingKind::UniformBuffer;
    };
    bool slot(const PassRec& pass, std::string_view name, bool buffer, BindingKind want, Slot& out);
    id<MTLFunction> function(const StageRec& stage);
    std::string passName(const PassRec& pass) const;
    uint32_t passIndex(const PassRec& p) const { return uint32_t(&p - pkg_.passes().data()); }
    void fail(std::string msg) { error_ = std::move(msg); }

    id<MTLDevice> device_;
    Package pkg_;
    std::string error_;

    std::map<uint32_t, id<MTLLibrary>> libraries_;            // by code offset
    std::map<std::string, RenderPipeline> renderPipelines_;    // by key bytes
    std::map<uint32_t, id<MTLComputePipelineState>> computePipelines_;  // by pass index
    std::map<uint32_t, id<MTLDepthStencilState>> depthStates_;          // by compare + write
};

}  // namespace sfx::mtl

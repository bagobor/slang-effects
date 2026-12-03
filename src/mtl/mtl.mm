#include "sfx/mtl.h"

#include <algorithm>
#include <cctype>

namespace sfx::mtl {

// ------------------------------------------------------------ conversions

MTLBlendFactor blendFactor(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero: return MTLBlendFactorZero;
    case BlendFactor::One: return MTLBlendFactorOne;
    case BlendFactor::SrcColor: return MTLBlendFactorSourceColor;
    case BlendFactor::OneMinusSrcColor: return MTLBlendFactorOneMinusSourceColor;
    case BlendFactor::DstColor: return MTLBlendFactorDestinationColor;
    case BlendFactor::OneMinusDstColor: return MTLBlendFactorOneMinusDestinationColor;
    case BlendFactor::SrcAlpha: return MTLBlendFactorSourceAlpha;
    case BlendFactor::OneMinusSrcAlpha: return MTLBlendFactorOneMinusSourceAlpha;
    case BlendFactor::DstAlpha: return MTLBlendFactorDestinationAlpha;
    case BlendFactor::OneMinusDstAlpha: return MTLBlendFactorOneMinusDestinationAlpha;
    }
    return MTLBlendFactorOne;
}

MTLBlendOperation blendOp(BlendOp op) {
    switch (op) {
    case BlendOp::Add: return MTLBlendOperationAdd;
    case BlendOp::Subtract: return MTLBlendOperationSubtract;
    case BlendOp::ReverseSubtract: return MTLBlendOperationReverseSubtract;
    case BlendOp::Min: return MTLBlendOperationMin;
    case BlendOp::Max: return MTLBlendOperationMax;
    }
    return MTLBlendOperationAdd;
}

MTLCompareFunction compareOp(CompareOp op) {
    switch (op) {
    case CompareOp::Never: return MTLCompareFunctionNever;
    case CompareOp::Less: return MTLCompareFunctionLess;
    case CompareOp::Equal: return MTLCompareFunctionEqual;
    case CompareOp::LessEqual: return MTLCompareFunctionLessEqual;
    case CompareOp::Greater: return MTLCompareFunctionGreater;
    case CompareOp::NotEqual: return MTLCompareFunctionNotEqual;
    case CompareOp::GreaterEqual: return MTLCompareFunctionGreaterEqual;
    case CompareOp::Always: return MTLCompareFunctionAlways;
    }
    return MTLCompareFunctionAlways;
}

MTLCullMode cullMode(CullMode m) {
    switch (m) {
    case CullMode::None: return MTLCullModeNone;
    case CullMode::Front: return MTLCullModeFront;
    case CullMode::Back: return MTLCullModeBack;
    }
    return MTLCullModeNone;
}

MTLWinding frontFace(FrontFace f) {
    return f == FrontFace::Clockwise ? MTLWindingClockwise : MTLWindingCounterClockwise;
}

MTLPrimitiveType primitiveType(Topology t) {
    switch (t) {
    case Topology::TriangleList: return MTLPrimitiveTypeTriangle;
    case Topology::TriangleStrip: return MTLPrimitiveTypeTriangleStrip;
    case Topology::LineList: return MTLPrimitiveTypeLine;
    case Topology::LineStrip: return MTLPrimitiveTypeLineStrip;
    case Topology::PointList: return MTLPrimitiveTypePoint;
    }
    return MTLPrimitiveTypeTriangle;
}

MTLPrimitiveTopologyClass topologyClass(Topology t) {
    switch (t) {
    case Topology::TriangleList:
    case Topology::TriangleStrip: return MTLPrimitiveTopologyClassTriangle;
    case Topology::LineList:
    case Topology::LineStrip: return MTLPrimitiveTopologyClassLine;
    case Topology::PointList: return MTLPrimitiveTopologyClassPoint;
    }
    return MTLPrimitiveTopologyClassUnspecified;
}

MTLVertexFormat vertexFormat(ScalarType s, uint32_t n) {
    static const MTLVertexFormat f32[] = {MTLVertexFormatFloat, MTLVertexFormatFloat2, MTLVertexFormatFloat3,
                                          MTLVertexFormatFloat4};
    static const MTLVertexFormat i32[] = {MTLVertexFormatInt, MTLVertexFormatInt2, MTLVertexFormatInt3,
                                          MTLVertexFormatInt4};
    static const MTLVertexFormat u32[] = {MTLVertexFormatUInt, MTLVertexFormatUInt2, MTLVertexFormatUInt3,
                                          MTLVertexFormatUInt4};
    static const MTLVertexFormat f16[] = {MTLVertexFormatHalf, MTLVertexFormatHalf2, MTLVertexFormatHalf3,
                                          MTLVertexFormatHalf4};
    if (n < 1 || n > 4) return MTLVertexFormatInvalid;
    switch (s) {
    case ScalarType::Float32: return f32[n - 1];
    case ScalarType::Int32: return i32[n - 1];
    case ScalarType::UInt32: return u32[n - 1];
    case ScalarType::Float16: return f16[n - 1];
    default: return MTLVertexFormatInvalid;
    }
}

// ------------------------------------------------------------ argument buffers

uint64_t handle(id<MTLTexture> texture) { return texture ? texture.gpuResourceID._impl : 0; }
uint64_t handle(id<MTLSamplerState> sampler) { return sampler ? sampler.gpuResourceID._impl : 0; }
uint64_t handle(id<MTLBuffer> buffer, NSUInteger offset) { return buffer ? buffer.gpuAddress + offset : 0; }

bool setTexture(ParamWriter& w, std::string_view name, id<MTLTexture> texture, uint32_t element) {
    return w.setHandle(name, handle(texture), element);
}
bool setSampler(ParamWriter& w, std::string_view name, id<MTLSamplerState> sampler, uint32_t element) {
    return w.setHandle(name, handle(sampler), element);
}
bool setBuffer(ParamWriter& w, std::string_view name, id<MTLBuffer> buffer, NSUInteger offset, uint32_t element) {
    return w.setHandle(name, handle(buffer, offset), element);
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

std::string describe(NSError* e) {
    const char* text = e ? e.localizedDescription.UTF8String : nullptr;
    return text ? std::string(text) : std::string("unknown error");
}

bool isBufferKind(BindingKind k) {
    return k == BindingKind::UniformBuffer || k == BindingKind::StorageBuffer ||
           k == BindingKind::ReadOnlyStorageBuffer;
}

}  // namespace

void RenderPipeline::apply(id<MTLRenderCommandEncoder> e) const {
    [e setRenderPipelineState:pipeline];
    if (depthStencil) [e setDepthStencilState:depthStencil];
    [e setCullMode:cull];
    [e setFrontFacingWinding:winding];
    [e setDepthBias:depthBias slopeScale:depthSlope clamp:0.f];
}

// ------------------------------------------------------------ Effect

Effect::Effect(id<MTLDevice> device, Package package) : device_(device), pkg_(std::move(package)) {}

std::string Effect::passName(const PassRec& pass) const {
    return std::string(pkg_.str(pkg_.techniques()[pass.technique].name)) + "/" + std::string(pkg_.str(pass.name));
}

id<MTLFunction> Effect::function(const StageRec& stage) {
    id<MTLLibrary> lib = nil;
    if (auto it = libraries_.find(stage.code.offset); it != libraries_.end()) {
        lib = it->second;
    } else {
        auto code = pkg_.code(stage);
        NSString* src = [[NSString alloc] initWithBytes:code.data() length:code.size() encoding:NSUTF8StringEncoding];
        if (!src) {
            fail("stage code is not UTF-8 text");
            return nil;
        }
        MTLCompileOptions* opts = [MTLCompileOptions new];
        opts.languageVersion = MTLLanguageVersion3_0;
        NSError* err = nil;
        lib = [device_ newLibraryWithSource:src options:opts error:&err];
        if (!lib) {
            fail("Metal library: " + describe(err));
            return nil;
        }
        libraries_.emplace(stage.code.offset, lib);
    }
    std::string entry(pkg_.str(stage.entryPoint));
    id<MTLFunction> f = [lib newFunctionWithName:[NSString stringWithUTF8String:entry.c_str()]];
    if (!f) fail("Metal library has no function '" + entry + "'");
    return f;
}

const RenderPipeline* Effect::renderPipeline(const PassRec& pass, const PipelineDesc& desc) {
    const std::string name = passName(pass);
    const StageRec* vs = pkg_.findStage(pass, Stage::Vertex, Target::Metal);
    const StageRec* fs = pkg_.findStage(pass, Stage::Fragment, Target::Metal);
    if (!vs) {
        fail(name + ": not a graphics pass, or no Metal code");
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
    if (desc.vertexBindings.size() > kMetalBufferSlots) {
        fail(name + ": too many vertex bindings");
        return nullptr;
    }

    // Vertex buffers take the top buffer slots; the pass's parameters must
    // stay below them.
    uint32_t topParam = 0;
    bool anyParam = false;
    for (const auto& b : pkg_.bindings(pass)) {
        uint32_t slot = kNone;
        if (b.block != kNone && pkg_.blocks()[b.block].metalBuffer != kNone)
            slot = pkg_.blocks()[b.block].metalBuffer;
        else if (b.metalIndex != kNone && isBufferKind(b.kind))
            slot = b.metalIndex;
        if (slot != kNone) {
            topParam = std::max(topParam, slot);
            anyParam = true;
        }
    }
    if (pass.pushConstantBlock != kNone && pkg_.blocks()[pass.pushConstantBlock].metalBuffer != kNone) {
        topParam = std::max(topParam, pkg_.blocks()[pass.pushConstantBlock].metalBuffer);
        anyParam = true;
    }
    if (!desc.vertexBindings.empty() && anyParam &&
        vertexBufferSlot(uint32_t(desc.vertexBindings.size() - 1)) <= topParam) {
        fail(name + ": vertex buffer slots meet parameter buffer slot " + std::to_string(topParam));
        return nullptr;
    }

    // Vertex inputs, matched against the application's table. The input's
    // location is its attribute index.
    MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
    std::string attrKey;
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
            fail(name + ": no vertex attribute for input '" + std::string(pkg_.str(in.name)) + "'" +
                 (sem.empty() ? "" : " (" + sem + std::to_string(in.semanticIndex) + ")"));
            return nullptr;
        }
        if (found->binding >= desc.vertexBindings.size()) {
            fail(name + ": input '" + std::string(pkg_.str(in.name)) + "' uses vertex binding " +
                 std::to_string(found->binding) + ", desc has " + std::to_string(desc.vertexBindings.size()));
            return nullptr;
        }
        MTLVertexFormat f =
            found->format != MTLVertexFormatInvalid ? found->format : vertexFormat(in.scalar, in.components);
        if (f == MTLVertexFormatInvalid) {
            fail(name + ": no default format for input '" + std::string(pkg_.str(in.name)) + "'");
            return nullptr;
        }
        MTLVertexAttributeDescriptor* ad = vd.attributes[in.location];
        ad.format = f;
        ad.offset = found->offset;
        ad.bufferIndex = vertexBufferSlot(found->binding);
        appendKey(attrKey, in.location);
        appendKey(attrKey, f);
        appendKey(attrKey, found->offset);
        appendKey(attrKey, found->binding);
    }
    for (uint32_t i = 0; i < desc.vertexBindings.size(); ++i) {
        MTLVertexBufferLayoutDescriptor* ld = vd.layouts[vertexBufferSlot(i)];
        ld.stride = desc.vertexBindings[i].stride;
        ld.stepFunction = desc.vertexBindings[i].step;
        ld.stepRate = 1;
    }

    State st = desc.override ? desc.override->apply(pass.state) : pass.state;

    std::string key;
    appendKey(key, passIndex(pass));
    appendKey(key, st);
    for (MTLPixelFormat f : desc.colorFormats) appendKey(key, f);
    appendKey(key, desc.depthFormat);
    appendKey(key, desc.stencilFormat);
    appendKey(key, desc.sampleCount);
    for (const auto& b : desc.vertexBindings) appendKey(key, b);
    key += '|';
    key += attrKey;
    if (auto it = renderPipelines_.find(key); it != renderPipelines_.end()) return &it->second;

    id<MTLFunction> vf = function(*vs);
    if (!vf) return nullptr;
    id<MTLFunction> ff = nil;
    if (fs && !(ff = function(*fs))) return nullptr;

    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = vf;
    pd.fragmentFunction = ff;
    pd.vertexDescriptor = vd;
    pd.rasterSampleCount = desc.sampleCount;
    pd.inputPrimitiveTopology = topologyClass(st.topology);
    pd.depthAttachmentPixelFormat = desc.depthFormat;
    pd.stencilAttachmentPixelFormat = desc.stencilFormat;
    for (uint32_t i = 0; i < desc.colorFormats.size(); ++i) {
        const BlendTarget& t = st.targets[i];
        MTLRenderPipelineColorAttachmentDescriptor* c = pd.colorAttachments[i];
        c.pixelFormat = desc.colorFormats[i];
        c.blendingEnabled = t.enable ? YES : NO;
        c.sourceRGBBlendFactor = blendFactor(t.srcColor);
        c.destinationRGBBlendFactor = blendFactor(t.dstColor);
        c.rgbBlendOperation = blendOp(t.colorOp);
        c.sourceAlphaBlendFactor = blendFactor(t.srcAlpha);
        c.destinationAlphaBlendFactor = blendFactor(t.dstAlpha);
        c.alphaBlendOperation = blendOp(t.alphaOp);
        // Attachments the shader does not write keep their contents.
        MTLColorWriteMask m = MTLColorWriteMaskNone;
        if (i < pass.colorTargets) {
            if (t.writeMask & 1) m |= MTLColorWriteMaskRed;
            if (t.writeMask & 2) m |= MTLColorWriteMaskGreen;
            if (t.writeMask & 4) m |= MTLColorWriteMaskBlue;
            if (t.writeMask & 8) m |= MTLColorWriteMaskAlpha;
        }
        c.writeMask = m;
    }
    NSError* err = nil;
    id<MTLRenderPipelineState> ps = [device_ newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!ps) {
        fail(name + ": render pipeline: " + describe(err));
        return nullptr;
    }

    RenderPipeline rp;
    rp.pipeline = ps;
    rp.cull = cullMode(st.cull);
    rp.winding = frontFace(st.frontFace);
    rp.depthBias = st.depthBiasConstant;
    rp.depthSlope = st.depthBiasSlope;
    rp.primitive = primitiveType(st.topology);
    if (desc.depthFormat != MTLPixelFormatInvalid) {
        bool test = st.depthTest != 0;
        MTLCompareFunction cmp = test ? compareOp(st.depthCompare) : MTLCompareFunctionAlways;
        bool write = test && st.depthWrite;
        uint32_t dk = uint32_t(cmp) | (write ? 0x100u : 0u);
        auto it = depthStates_.find(dk);
        if (it == depthStates_.end()) {
            MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
            dd.depthCompareFunction = cmp;
            dd.depthWriteEnabled = write ? YES : NO;
            it = depthStates_.emplace(dk, [device_ newDepthStencilStateWithDescriptor:dd]).first;
        }
        rp.depthStencil = it->second;
    }
    return &renderPipelines_.emplace(std::move(key), rp).first->second;
}

id<MTLComputePipelineState> Effect::computePipeline(const PassRec& pass) {
    uint32_t index = passIndex(pass);
    if (auto it = computePipelines_.find(index); it != computePipelines_.end()) return it->second;
    const StageRec* cs = pkg_.findStage(pass, Stage::Compute, Target::Metal);
    if (!cs) {
        fail(passName(pass) + ": not a compute pass, or no Metal code");
        return nil;
    }
    id<MTLFunction> f = function(*cs);
    if (!f) return nil;
    NSError* err = nil;
    id<MTLComputePipelineState> ps = [device_ newComputePipelineStateWithFunction:f error:&err];
    if (!ps) {
        fail(passName(pass) + ": compute pipeline: " + describe(err));
        return nil;
    }
    NSUInteger threads = NSUInteger(pass.threadGroup[0]) * pass.threadGroup[1] * pass.threadGroup[2];
    if (threads > ps.maxTotalThreadsPerThreadgroup) {
        fail(passName(pass) + ": thread group of " + std::to_string(threads) + " is above the device's " +
             std::to_string(ps.maxTotalThreadsPerThreadgroup));
        return nil;
    }
    computePipelines_.emplace(index, ps);
    return ps;
}

// ------------------------------------------------------------ binding

bool Effect::slot(const PassRec& pass, std::string_view name, bool buffer, BindingKind want, Slot& out) {
    const std::string pn = passName(pass);
    out = {};
    if (buffer) {
        // A block by name: its buffer slot, in the stages reading any part.
        for (uint32_t bi = 0; bi < pkg_.blocks().size(); ++bi) {
            const BlockRec& blk = pkg_.blocks()[bi];
            if (pkg_.str(blk.name) != name) continue;
            uint32_t stages = 0;
            for (const auto& b : pkg_.bindings(pass))
                if (b.block == bi) stages |= b.stageMask;
            if (pass.pushConstantBlock == bi) {
                uint32_t all = 0;
                for (const auto& s : pkg_.stages(pass)) all |= stageBit(s.stage);
                stages |= pass.pushConstantStages ? pass.pushConstantStages : all;
            }
            if (!stages) {
                fail(pn + ": does not read block '" + std::string(name) + "'");
                return false;
            }
            if (blk.metalBuffer == kNone) {
                fail(pn + ": block '" + std::string(name) + "' has no Metal buffer slot");
                return false;
            }
            out.index = blk.metalBuffer;
            out.stages = stages;
            out.kind = BindingKind::UniformBuffer;
            return true;
        }
    }
    const BindingRec* b = pkg_.findBinding(pass, name);
    if (!b) {
        fail(pn + ": no parameter '" + std::string(name) + "'");
        return false;
    }
    if (b->metalIndex == kNone) {
        fail(pn + ": '" + std::string(name) + "' is inside an argument buffer; set it with a ParamWriter");
        return false;
    }
    bool ok = buffer ? isBufferKind(b->kind) : b->kind == want ||
              (want == BindingKind::SampledTexture && b->kind == BindingKind::StorageTexture);
    if (!ok) {
        fail(pn + ": '" + std::string(name) + "' is a " + toString(b->kind));
        return false;
    }
    out.index = b->metalIndex;
    out.stages = b->stageMask;
    out.kind = b->kind;
    return true;
}

MTLRenderStages Effect::renderStages(const PassRec& pass, std::string_view name) const {
    uint32_t stages = 0;
    for (uint32_t bi = 0; bi < pkg_.blocks().size(); ++bi)
        if (pkg_.str(pkg_.blocks()[bi].name) == name)
            for (const auto& b : pkg_.bindings(pass))
                if (b.block == bi) stages |= b.stageMask;
    if (const BindingRec* b = pkg_.findBinding(pass, name)) stages |= b->stageMask;
    MTLRenderStages r = 0;
    if (stages & stageBit(Stage::Vertex)) r |= MTLRenderStageVertex;
    if (stages & stageBit(Stage::Fragment)) r |= MTLRenderStageFragment;
    return r;
}

namespace {
constexpr uint32_t kVS = stageBit(Stage::Vertex), kFS = stageBit(Stage::Fragment);
}

bool Effect::bindBuffer(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                        id<MTLBuffer> buffer, NSUInteger offset) {
    Slot s;
    if (!slot(pass, name, true, BindingKind::UniformBuffer, s)) return false;
    if (s.stages & kVS) [e setVertexBuffer:buffer offset:offset atIndex:s.index];
    if (s.stages & kFS) [e setFragmentBuffer:buffer offset:offset atIndex:s.index];
    return true;
}

bool Effect::bindBytes(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                       std::span<const std::byte> bytes) {
    Slot s;
    if (!slot(pass, name, true, BindingKind::UniformBuffer, s)) return false;
    if (s.stages & kVS) [e setVertexBytes:bytes.data() length:bytes.size() atIndex:s.index];
    if (s.stages & kFS) [e setFragmentBytes:bytes.data() length:bytes.size() atIndex:s.index];
    return true;
}

bool Effect::bindTexture(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                         id<MTLTexture> texture) {
    Slot s;
    if (!slot(pass, name, false, BindingKind::SampledTexture, s)) return false;
    if (s.stages & kVS) [e setVertexTexture:texture atIndex:s.index];
    if (s.stages & kFS) [e setFragmentTexture:texture atIndex:s.index];
    return true;
}

bool Effect::bindSampler(id<MTLRenderCommandEncoder> e, const PassRec& pass, std::string_view name,
                         id<MTLSamplerState> sampler) {
    Slot s;
    if (!slot(pass, name, false, BindingKind::Sampler, s)) return false;
    if (s.stages & kVS) [e setVertexSamplerState:sampler atIndex:s.index];
    if (s.stages & kFS) [e setFragmentSamplerState:sampler atIndex:s.index];
    return true;
}

bool Effect::bindBuffer(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                        id<MTLBuffer> buffer, NSUInteger offset) {
    Slot s;
    if (!slot(pass, name, true, BindingKind::UniformBuffer, s)) return false;
    [e setBuffer:buffer offset:offset atIndex:s.index];
    return true;
}

bool Effect::bindBytes(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                       std::span<const std::byte> bytes) {
    Slot s;
    if (!slot(pass, name, true, BindingKind::UniformBuffer, s)) return false;
    [e setBytes:bytes.data() length:bytes.size() atIndex:s.index];
    return true;
}

bool Effect::bindTexture(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                         id<MTLTexture> texture) {
    Slot s;
    if (!slot(pass, name, false, BindingKind::SampledTexture, s)) return false;
    [e setTexture:texture atIndex:s.index];
    return true;
}

bool Effect::bindSampler(id<MTLComputeCommandEncoder> e, const PassRec& pass, std::string_view name,
                         id<MTLSamplerState> sampler) {
    Slot s;
    if (!slot(pass, name, false, BindingKind::Sampler, s)) return false;
    [e setSamplerState:sampler atIndex:s.index];
    return true;
}

}  // namespace sfx::mtl

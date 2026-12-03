// Headless Metal tests for sfx_mtl: draws tests/render/scene.slang into an
// offscreen texture and checks it against the same reference as the Vulkan
// test, runs tests/render/fill.slang, and compiles every fixture's MSL.
// ctest runs it with MTL_DEBUG_LAYER=1, so API misuse fails the run.
//
// Without a Metal device the tests pass with a message, unless
// SFX_REQUIRE_GPU is set.
#include <doctest/doctest.h>

#include "sfx/cook.h"
#include "sfx/mtl.h"
#include "sfx/params.h"
#include "render/scene_reference.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace sfx_test;
namespace fs = std::filesystem;

namespace {

id<MTLDevice> device() {
    static id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    if (!d) {
        if (std::getenv("SFX_REQUIRE_GPU")) FAIL("no Metal device and SFX_REQUIRE_GPU is set");
        MESSAGE("no Metal device; skipping");
    }
    return d;
}

sfx::Package loadPackage(const char* name) {
    std::string err;
    auto pkg = sfx::Package::load(std::string(SFX_RENDER_PKG_DIR) + "/" + name, &err);
    INFO(err);
    REQUIRE(pkg);
    return std::move(*pkg);
}

void finish(id<MTLCommandBuffer> cb) {
    [cb commit];
    [cb waitUntilCompleted];
    std::string why = cb.error ? cb.error.localizedDescription.UTF8String : "";
    REQUIRE_MESSAGE(cb.status == MTLCommandBufferStatusCompleted, why);
}

}  // namespace

TEST_CASE("Metal: scene renders as expected") {
    id<MTLDevice> dev = device();
    if (!dev) return;
    MESSAGE("device: " << std::string(dev.name.UTF8String) << ", MTL_DEBUG_LAYER "
                       << (std::getenv("MTL_DEBUG_LAYER") ? std::getenv("MTL_DEBUG_LAYER") : "unset"));
    REQUIRE([dev supportsFamily:MTLGPUFamilyMetal3]);

    sfx::mtl::Effect fx(dev, loadPackage("scene.sfxpkg"));
    const sfx::Package& pkg = fx.package();
    REQUIRE((pkg.header().targetMask & sfx::targetBit(sfx::Target::Metal)) != 0);
    const sfx::PassRec* opaque = pkg.findPass("scene", "opaque");
    const sfx::PassRec* additive = pkg.findPass("scene", "additive");
    REQUIRE(opaque);
    REQUIRE(additive);

    id<MTLCommandQueue> queue = [dev newCommandQueue];

    const MTLPixelFormat colorFormat = MTLPixelFormatRGBA8Unorm, depthFormat = MTLPixelFormatDepth32Float;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:colorFormat
                                                                                  width:kSize
                                                                                 height:kSize
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModePrivate;
    id<MTLTexture> color = [dev newTextureWithDescriptor:td];
    td.pixelFormat = depthFormat;
    id<MTLTexture> depth = [dev newTextureWithDescriptor:td];

    MTLTextureDescriptor* cd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                  width:2
                                                                                 height:2
                                                                              mipmapped:NO];
    cd.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> checker = [dev newTextureWithDescriptor:cd];
    const uint8_t texels[16] = {255, 255, 255, 255, 128, 128, 128, 255, 128, 128, 128, 255, 255, 255, 255, 255};
    [checker replaceRegion:MTLRegionMake2D(0, 0, 2, 2) mipmapLevel:0 withBytes:texels bytesPerRow:8];

    MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
    sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    sd.supportArgumentBuffers = YES;  // the sampler lives in an argument buffer
    id<MTLSamplerState> sampler = [dev newSamplerStateWithDescriptor:sd];

    const Vertex quad[6] = {{{0, 0}, {0, 0}, {1, 1, 1}}, {{1, 0}, {1, 0}, {1, 1, 1}}, {{1, 1}, {1, 1}, {1, 1, 1}},
                            {{0, 0}, {0, 0}, {1, 1, 1}}, {{1, 1}, {1, 1}, {1, 1, 1}}, {{0, 1}, {0, 1}, {1, 1, 1}}};
    id<MTLBuffer> vertices = [dev newBufferWithBytes:quad length:sizeof quad options:MTLResourceStorageModeShared];

    // Argument buffers, by name. Metal's clip space has y up, Vulkan's down:
    // the same scene needs row 1 of toClip negated.
    sfx::ParamWriter frame(pkg, *pkg.findBlock("frame"), sfx::Target::Metal);
    REQUIRE_MESSAGE(frame.set("toClip", {2, 0, 0, -1, 0, -2, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1}), frame.error());
    sfx::ParamWriter material(pkg, *pkg.findBlock("material"), sfx::Target::Metal);
    REQUIRE_MESSAGE(material.set("tint", {1, 1, 1, 1}), material.error());
    REQUIRE_MESSAGE(sfx::mtl::setTexture(material, "checker", checker), material.error());
    REQUIRE_MESSAGE(sfx::mtl::setSampler(material, "pointSampler", sampler), material.error());
    CHECK_FALSE(sfx::mtl::setTexture(material, "nope", checker));
    id<MTLBuffer> frameArgs = [dev newBufferWithBytes:frame.bytes().data()
                                               length:frame.bytes().size()
                                              options:MTLResourceStorageModeShared];
    id<MTLBuffer> materialArgs = [dev newBufferWithBytes:material.bytes().data()
                                                  length:material.bytes().size()
                                                 options:MTLResourceStorageModeShared];

    const sfx::mtl::VertexBinding vb[] = {{sizeof(Vertex)}};
    const sfx::mtl::VertexAttribute va[] = {{"POSITION", 0, 0, offsetof(Vertex, position)},
                                            {"TEXCOORD", 0, 0, offsetof(Vertex, uv)},
                                            {"color", 0, 0, offsetof(Vertex, color)},
                                            {"NORMAL", 0, 0, 0}};  // unused by the passes: ignored
    sfx::mtl::PipelineDesc desc;
    desc.colorFormats = std::span(&colorFormat, 1);
    desc.depthFormat = depthFormat;
    desc.vertexBindings = vb;
    desc.vertexAttributes = va;
    const sfx::mtl::RenderPipeline* opaquePipe = fx.renderPipeline(*opaque, desc);
    REQUIRE_MESSAGE(opaquePipe, fx.error());
    const sfx::mtl::RenderPipeline* additivePipe = fx.renderPipeline(*additive, desc);
    REQUIRE_MESSAGE(additivePipe, fx.error());
    sfx::StateOverride noDepth;
    noDepth.depthTest = false;
    sfx::mtl::PipelineDesc overlayDesc = desc;
    overlayDesc.override = &noDepth;
    const sfx::mtl::RenderPipeline* overlayPipe = fx.renderPipeline(*additive, overlayDesc);
    REQUIRE_MESSAGE(overlayPipe, fx.error());
    CHECK(bool(overlayPipe->pipeline != additivePipe->pipeline));
    CHECK(fx.renderPipeline(*additive, desc) == additivePipe);  // cached

    const sfx::BlockRec* drawBlock = &pkg.blocks()[opaque->pushConstantBlock];
    struct DrawCall {
        const sfx::mtl::RenderPipeline* pipe;
        float rect[4], color[4], depth;
    };
    const DrawCall draws[] = {
        {opaquePipe, {0, 0, 0.5f, 1}, {1, 0, 0, 1}, 0.5f},
        {opaquePipe, {0, 0, 1, 1}, {0, 1, 0, 1}, 0.7f},
        {additivePipe, {0, 0, 1, 1}, {0, 0, 0.5f, 1}, 0.6f},
        {overlayPipe, {0, 0, 1, 0.25f}, {0, 0, 0.25f, 1}, 0.9f},
    };
    std::vector<std::vector<std::byte>> pushes;
    for (const auto& d : draws) {
        sfx::ParamWriter w(pkg, *drawBlock, sfx::Target::Metal);
        REQUIRE(w.set("rect", std::span<const float>(d.rect)));
        REQUIRE(w.set("color", std::span<const float>(d.color)));
        REQUIRE(w.set("depth", d.depth));
        pushes.emplace_back(w.bytes().begin(), w.bytes().end());
    }

    id<MTLBuffer> readback = [dev newBufferWithLength:kSize * kSize * 4 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = color;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    rp.depthAttachment.texture = depth;
    rp.depthAttachment.loadAction = MTLLoadActionClear;
    rp.depthAttachment.storeAction = MTLStoreActionDontCare;
    rp.depthAttachment.clearDepth = 1.0;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setVertexBuffer:vertices offset:0 atIndex:sfx::mtl::vertexBufferSlot(0)];
    REQUIRE_MESSAGE(fx.bindBuffer(e, *opaque, "frame", frameArgs), fx.error());
    REQUIRE_MESSAGE(fx.bindBuffer(e, *opaque, "material", materialArgs), fx.error());
    CHECK(bool(fx.renderStages(*opaque, "material") == MTLRenderStageFragment));
    [e useResource:checker usage:MTLResourceUsageRead stages:fx.renderStages(*opaque, "material")];
    CHECK_FALSE(fx.bindTexture(e, *opaque, "material.checker", checker));  // in the argument buffer
    CHECK(fx.error().find("argument buffer") != std::string::npos);
    CHECK_FALSE(fx.bindBuffer(e, *opaque, "nope", frameArgs));
    for (size_t i = 0; i < std::size(draws); ++i) {
        draws[i].pipe->apply(e);
        REQUIRE_MESSAGE(fx.bindBytes(e, *opaque, "draw", pushes[i]), fx.error());
        [e drawPrimitives:draws[i].pipe->primitive vertexStart:0 vertexCount:6];
    }
    [e endEncoding];
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    [blit copyFromTexture:color
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(kSize, kSize, 1)
                        toBuffer:readback
               destinationOffset:0
          destinationBytesPerRow:kSize * 4
        destinationBytesPerImage:kSize * kSize * 4];
    [blit endEncoding];
    finish(cb);

    const auto* got = static_cast<const uint8_t*>(readback.contents);
    std::vector<uint8_t> want;
    std::string firstBad;
    int bad = diffScene(got, want, firstBad);
    writePpm("render_scene_mtl.ppm", got, kSize, kSize);
    INFO("wrote render_scene_mtl.ppm in " << fs::current_path().string());
    CHECK_MESSAGE(bad == 0, bad << " pixels differ; first " << firstBad);
}

TEST_CASE("Metal: compute pass fills a buffer") {
    id<MTLDevice> dev = device();
    if (!dev) return;
    sfx::mtl::Effect fx(dev, loadPackage("fill.sfxpkg"));
    const sfx::Package& pkg = fx.package();
    const sfx::PassRec* pass = pkg.findPass("fill");
    REQUIRE(pass);
    CHECK_FALSE(fx.renderPipeline(*pass, {}));  // not a graphics pass
    id<MTLComputePipelineState> pipe = fx.computePipeline(*pass);
    REQUIRE_MESSAGE(bool(pipe != nil), fx.error());
    CHECK(bool(fx.computePipeline(*pass) == pipe));

    id<MTLBuffer> values = [dev newBufferWithLength:64 * 4 options:MTLResourceStorageModeShared];
    std::memset(values.contents, 0xFF, 64 * 4);
    sfx::ParamWriter fill(pkg, *pkg.findBlock("fill"), sfx::Target::Metal);
    REQUIRE_MESSAGE(sfx::mtl::setBuffer(fill, "values", values), fill.error());
    id<MTLBuffer> fillArgs = [dev newBufferWithBytes:fill.bytes().data()
                                              length:fill.bytes().size()
                                             options:MTLResourceStorageModeShared];
    sfx::ParamWriter step(pkg, pkg.blocks()[pass->pushConstantBlock], sfx::Target::Metal);
    REQUIRE(step.set("add", 7u));

    id<MTLCommandQueue> queue = [dev newCommandQueue];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    [e setComputePipelineState:pipe];
    REQUIRE_MESSAGE(fx.bindBuffer(e, *pass, "fill", fillArgs), fx.error());
    REQUIRE_MESSAGE(fx.bindBytes(e, *pass, "step", step.bytes()), fx.error());
    [e useResource:values usage:MTLResourceUsageWrite];
    [e dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:fx.threadsPerThreadgroup(*pass)];
    [e endEncoding];
    finish(cb);

    const auto* v = static_cast<const uint32_t*>(values.contents);
    int wrong = 0;
    for (uint32_t i = 0; i < 64; ++i) wrong += v[i] != i * i + 7;
    CHECK(wrong == 0);
}

TEST_CASE("Metal: every fixture's MSL compiles") {
    id<MTLDevice> dev = device();
    if (!dev) return;
    int compiled = 0;
    for (const auto& entry : fs::directory_iterator(fs::path(SFX_TEST_DIR) / "fixtures")) {
        if (entry.path().extension() != ".slang") continue;
        sfx::CookOptions o;
        o.path = entry.path().string();
        o.targets = sfx::targetBit(sfx::Target::SpirV) | sfx::targetBit(sfx::Target::Metal);  // MSL is checked here
        sfx::CookResult r = sfx::cook(o);
        INFO(entry.path().filename().string());
        std::string errors;
        for (const auto& d : r.errors) errors += sfx::format(d) + "\n";
        REQUIRE_MESSAGE(r.errors.empty(), errors);
        auto pkg = sfx::Package::fromMemory(r.package);
        REQUIRE(pkg);
        if (!(pkg->header().targetMask & sfx::targetBit(sfx::Target::Metal))) {
            MESSAGE(entry.path().filename().string() << ": cooked without Metal");
            continue;
        }
        sfx::mtl::Effect fx(dev, std::move(*pkg));
        for (const auto& pass : fx.package().passes()) {
            const std::string name =
                std::string(fx.package().str(fx.package().techniques()[pass.technique].name)) + "/" +
                std::string(fx.package().str(pass.name));
            INFO(name);
            if (fx.package().findStage(pass, sfx::Stage::Compute, sfx::Target::Metal)) {
                CHECK_MESSAGE(bool(fx.computePipeline(pass) != nil), fx.error());
                ++compiled;
                continue;
            }
            // A pipeline with every input fed from one float4-per-input buffer.
            std::vector<sfx::mtl::VertexAttribute> attrs;
            std::vector<std::string> names;
            for (const auto& in : fx.package().vertexInputs(pass)) names.emplace_back(fx.package().str(in.name));
            uint32_t offset = 0;
            for (const auto& n : names) {
                attrs.push_back({n, 0, 0, offset});
                offset += 16;
            }
            const sfx::mtl::VertexBinding vb[] = {{offset ? offset : 16}};
            std::vector<MTLPixelFormat> formats(std::max<uint32_t>(pass.colorTargets, 1), MTLPixelFormatRGBA8Unorm);
            sfx::mtl::PipelineDesc desc;
            desc.colorFormats = formats;
            desc.depthFormat = MTLPixelFormatDepth32Float;
            desc.vertexBindings = vb;
            desc.vertexAttributes = attrs;
            CHECK_MESSAGE(fx.renderPipeline(pass, desc), fx.error());
            ++compiled;
        }
    }
    CHECK(compiled > 0);
}

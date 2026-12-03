// Package format tests that need no cooker: builder round trip, preset
// values, and the reader's handling of damaged input.
#include <doctest/doctest.h>

#include "sfx/package.h"

#include <cstring>

namespace {

std::vector<std::byte> smallPackage() {
    sfx::PackageBuilder b;
    b.source = b.string("hand.slang");
    b.targetMask = 1;

    sfx::BlockRec block;
    block.name = b.string("material");
    block.typeName = b.string("Material");
    block.set = 1;
    block.binding = 0;
    block.size[0] = 16;
    block.fieldFirst = 0;
    block.fieldCount = 1;
    b.blocks.push_back(block);

    sfx::FieldRec f;
    f.name = b.string("tint");
    f.cols = 4;
    f.layout[0].size = 16;
    f.annotationFirst = 0;
    f.annotationCount = 1;
    b.fields.push_back(f);
    sfx::AnnotationRec a;
    a.kind = sfx::AnnotationKind::UIColor;
    b.annotations.push_back(a);

    sfx::TechniqueRec t;
    t.name = b.string("lit");
    t.passFirst = 0;
    t.passCount = 1;
    b.techniques.push_back(t);

    sfx::PassRec p;
    p.name = b.string("main");
    p.stageFirst = 0;
    p.stageCount = 2;
    p.bindingFirst = 0;
    p.bindingCount = 1;
    p.vertexInputFirst = 0;
    p.vertexInputCount = 1;
    p.colorTargets = 1;
    p.state.targets[0] = sfx::blendPreset(sfx::BlendPreset::Alpha);
    p.state.setMask = sfx::stateBits::Blend0;
    b.passes.push_back(p);

    const uint32_t vs[] = {0x07230203u, 0x00010300u, 0, 1, 0};
    const uint32_t fs[] = {0x07230203u, 0x00010300u, 0, 2, 0};
    for (int i = 0; i < 2; ++i) {
        sfx::StageRec s;
        s.stage = i ? sfx::Stage::Fragment : sfx::Stage::Vertex;
        s.entryPoint = b.string(i ? "ps" : "vs");
        s.code = b.code(std::as_bytes(std::span(i ? fs : vs)));
        b.stages.push_back(s);
    }

    sfx::BindingRec bind;
    bind.name = b.string("material");
    bind.set = 1;
    bind.stageMask = sfx::stageBit(sfx::Stage::Fragment);
    bind.block = 0;
    b.bindings.push_back(bind);

    sfx::VertexInputRec vi;
    vi.name = b.string("v.position");
    vi.semantic = b.string("POSITION");
    vi.components = 3;
    b.vertexInputs.push_back(vi);
    return b.finish();
}

}  // namespace

TEST_CASE("builder output loads and reads back") {
    auto bytes = smallPackage();
    std::string err;
    auto pkg = sfx::Package::fromMemory(bytes, &err);
    INFO(err);
    REQUIRE(pkg);
    CHECK(pkg->header().fileSize == bytes.size());
    CHECK(pkg->str(pkg->header().source) == "hand.slang");

    const sfx::PassRec* p = pkg->findPass("lit");
    REQUIRE(p);
    CHECK(pkg->findPass("lit", "other") == nullptr);
    CHECK(pkg->findPass("unlit") == nullptr);
    CHECK(p->state.targets[0].enable == 1);

    const sfx::StageRec* fs = pkg->findStage(*p, sfx::Stage::Fragment, sfx::Target::SpirV);
    REQUIRE(fs);
    CHECK(pkg->str(fs->entryPoint) == "ps");
    REQUIRE(pkg->spirv(*fs).size() == 5);
    CHECK(pkg->spirv(*fs)[3] == 2);

    const sfx::BlockRec* m = pkg->findBlock("material");
    REQUIRE(m);
    REQUIRE(pkg->fields(*m).size() == 1);
    CHECK(pkg->str(pkg->fields(*m)[0].name) == "tint");
    REQUIRE(pkg->annotations(pkg->fields(*m)[0]).size() == 1);

    // Copies stay valid on their own.
    sfx::Package copy = *pkg;
    pkg.reset();
    CHECK(copy.str(copy.techniques()[0].name) == "lit");
    CHECK(sfx::toJson(copy).find("\"UIColor\"") != std::string::npos);
}

TEST_CASE("blend presets match fxforge") {
    using F = sfx::BlendFactor;
    auto check = [](sfx::BlendPreset p, uint32_t enable, F sc, F dc, F sa, F da) {
        sfx::BlendTarget t = sfx::blendPreset(p);
        CHECK(t.enable == enable);
        if (!enable) return;
        CHECK(int(t.srcColor) == int(sc));
        CHECK(int(t.dstColor) == int(dc));
        CHECK(int(t.srcAlpha) == int(sa));
        CHECK(int(t.dstAlpha) == int(da));
        CHECK(int(t.colorOp) == int(sfx::BlendOp::Add));
        CHECK(int(t.alphaOp) == int(sfx::BlendOp::Add));
        CHECK(t.writeMask == 0xF);
    };
    check(sfx::BlendPreset::Opaque, 0, F::One, F::Zero, F::One, F::Zero);
    check(sfx::BlendPreset::Alpha, 1, F::SrcAlpha, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha);
    check(sfx::BlendPreset::Premultiplied, 1, F::One, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha);
    check(sfx::BlendPreset::Additive, 1, F::SrcAlpha, F::One, F::One, F::One);
    check(sfx::BlendPreset::Multiply, 1, F::DstColor, F::Zero, F::Zero, F::One);
}

TEST_CASE("reader rejects bad headers") {
    auto bytes = smallPackage();
    std::string err;

    CHECK_FALSE(sfx::Package::fromMemory({}, &err));
    CHECK_FALSE(err.empty());

    auto bad = bytes;
    bad[0] = std::byte{'X'};
    CHECK_FALSE(sfx::Package::fromMemory(bad, &err));
    CHECK(err.find("magic") != std::string::npos);

    bad = bytes;
    uint32_t v = 99;
    std::memcpy(bad.data() + 4, &v, 4);
    CHECK_FALSE(sfx::Package::fromMemory(bad, &err));
    CHECK(err.find("version") != std::string::npos);
}

TEST_CASE("reader rejects every truncation") {
    auto bytes = smallPackage();
    for (size_t n = 0; n < bytes.size(); ++n) {
        CAPTURE(n);
        CHECK_FALSE(sfx::Package::fromMemory(std::span(bytes.data(), n)));
    }
}

TEST_CASE("reader survives damaged records") {
    // Flip each byte in turn. Whatever loads must be safe to walk entirely:
    // run under the sanitizers (SFX_SANITIZE=ON) to make this test bite.
    auto bytes = smallPackage();
    size_t loaded = 0;
    for (size_t i = 0; i < bytes.size(); ++i) {
        for (uint8_t x : {uint8_t(0x01), uint8_t(0x80), uint8_t(0xFF)}) {
            auto bad = bytes;
            bad[i] ^= std::byte{x};
            auto pkg = sfx::Package::fromMemory(bad);
            if (!pkg) continue;
            ++loaded;
            sfx::JsonOptions o;
            o.includeCode = true;
            std::string json = sfx::toJson(*pkg, o);
            CHECK(!json.empty());
            for (const auto& p : pkg->passes())
                for (const auto& s : pkg->stages(p)) (void)pkg->code(s);
        }
    }
    // Some flips land in values (strings, floats, offsets inside code) and
    // still give a valid package.
    CHECK(loaded > 0);
}

TEST_CASE("StateOverride replaces only the fields it sets") {
    sfx::State s;
    s.targets[0] = sfx::blendPreset(sfx::BlendPreset::Alpha);
    s.cull = sfx::CullMode::None;
    s.depthBiasConstant = 2.f;
    s.setMask = sfx::stateBits::Blend0 | sfx::stateBits::Cull;

    sfx::StateOverride none;
    sfx::State same = none.apply(s);
    CHECK(std::memcmp(&same, &s, sizeof s) == 0);

    sfx::StateOverride o;
    o.targets[1] = sfx::blendPreset(sfx::BlendPreset::Additive);
    o.depthTest = false;
    o.depthCompare = sfx::CompareOp::Always;
    o.depthBiasSlope = 1.5f;
    o.topology = sfx::Topology::LineList;
    sfx::State t = o.apply(s);
    CHECK(t.targets[0].enable == 1);
    CHECK(int(t.targets[0].dstColor) == int(sfx::BlendFactor::OneMinusSrcAlpha));
    CHECK(int(t.targets[1].dstColor) == int(sfx::BlendFactor::One));
    CHECK(t.depthTest == 0);
    CHECK(t.depthWrite == 1);
    CHECK(int(t.depthCompare) == int(sfx::CompareOp::Always));
    CHECK(t.depthBiasConstant == 2.f);
    CHECK(t.depthBiasSlope == 1.5f);
    CHECK(int(t.cull) == int(sfx::CullMode::None));
    CHECK(int(t.topology) == int(sfx::Topology::LineList));
    CHECK(t.setMask == s.setMask);  // the mask still describes the shader's choices
}

TEST_CASE("reader refuses descriptor set numbers out of range") {
    // A huge set number would make sfx_vk size its per-set table from
    // set + 1, which wraps at 0xFFFFFFFF.
    for (uint32_t set : {sfx::kMaxDescriptorSets, 0xFFFFFFFFu}) {
        CAPTURE(set);
        auto bytes = smallPackage();
        auto pkg = sfx::Package::fromMemory(bytes);
        REQUIRE(pkg);
        const auto offset = pkg->header().bindings.offset + offsetof(sfx::BindingRec, set);
        std::memcpy(bytes.data() + offset, &set, 4);
        std::string err;
        CHECK_FALSE(sfx::Package::fromMemory(bytes, &err));
        CHECK(err.find("set number") != std::string::npos);
    }
}

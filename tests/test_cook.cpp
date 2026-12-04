// Cooker tests.
//
// tests/fixtures/*.slang must cook, and their JSON dump (without code) must
// match tests/golden/<name>.json. Run with SFX_UPDATE_GOLDEN=1 to rewrite the
// golden files, then review the diff.
//
// tests/errors/*.slang must fail with the codes in their
// `// expect-error: SFXnnn [line N]` comments.
#include <doctest/doctest.h>

#include "sfx/cook.h"
#include "sfx/package.h"
#include "sfx/params.h"

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace {

const fs::path kTests = SFX_TEST_DIR;

std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::vector<fs::path> slangFiles(const fs::path& dir) {
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".slang") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    return files;
}

std::string allErrors(const sfx::CookResult& r) {
    std::string s;
    for (const auto& e : r.errors) s += sfx::format(e) + "\n";
    return s;
}

sfx::CookResult cookFile(const fs::path& p) {
    sfx::CookOptions o;
    // Relative path keeps absolute paths out of diagnostics and the package.
    o.path = fs::relative(p, kTests).string();
    o.source = readText(p);
    o.includeDirs.push_back(p.parent_path().string());
    // `// targets: spirv,metal` limits a fixture to those targets.
    static const std::regex targetsRe(R"(//\s*targets:\s*([a-z,]+))");
    std::smatch m;
    if (std::regex_search(o.source, m, targetsRe)) {
        std::string list = m[1].str();
        o.targets = sfx::targetBit(sfx::Target::SpirV);
        if (list.find("metal") != std::string::npos) o.targets |= sfx::targetBit(sfx::Target::Metal);
        if (list.find("wgsl") != std::string::npos) o.targets |= sfx::targetBit(sfx::Target::Wgsl);
    }
    return sfx::cook(o);
}

}  // namespace

TEST_CASE("fixtures cook and match their golden JSON") {
    const bool update = std::getenv("SFX_UPDATE_GOLDEN") != nullptr;
    auto files = slangFiles(kTests / "fixtures");
    REQUIRE(!files.empty());
    for (const auto& f : files) {
        CAPTURE(f.filename().string());
        sfx::CookResult r = cookFile(f);
        INFO(allErrors(r));
        REQUIRE(r.ok);

        std::string err;
        auto pkg = sfx::Package::fromMemory(r.package, &err);
        INFO(err);
        REQUIRE(pkg);

        // Every stage is cooked for every target: SPIR-V words, MSL and WGSL
        // text, each containing the entry point the package names.
        const uint32_t mask = pkg->header().targetMask;
        CHECK(mask == (readText(f).find("// targets:") == std::string::npos ? 0x7u : 0x3u));
        for (const auto& p : pkg->passes())
            for (const auto& s : pkg->stages(p))
                for (auto t : {sfx::Target::SpirV, sfx::Target::Metal, sfx::Target::Wgsl})
                    CHECK((pkg->findStage(p, s.stage, t) != nullptr) == bool(mask & sfx::targetBit(t)));
        for (const auto& s : pkg->stages()) {
            auto code = pkg->code(s);
            std::string_view text(reinterpret_cast<const char*>(code.data()), code.size());
            if (s.target == sfx::Target::Metal) {
                CHECK(text.find("#include <metal_stdlib>") != std::string_view::npos);
                CHECK(text.find(std::string(pkg->str(s.entryPoint)) + "(") != std::string_view::npos);
                continue;
            }
            if (s.target == sfx::Target::Wgsl) {
                CHECK(text.find("fn " + std::string(pkg->str(s.entryPoint)) + "(") != std::string_view::npos);
                continue;
            }
            auto words = pkg->spirv(s);
            REQUIRE(words.size() > 5);
            CHECK(words[0] == 0x07230203u);
            CHECK(text.find(pkg->str(s.entryPoint)) != std::string_view::npos);
        }

        std::string json = sfx::toJson(*pkg);
        fs::path golden = kTests / "golden" / (f.stem().string() + ".json");
        if (update) {
            std::ofstream(golden, std::ios::binary) << json;
            MESSAGE("updated " << golden.string());
        } else {
            REQUIRE_MESSAGE(fs::exists(golden), "no golden file; run with SFX_UPDATE_GOLDEN=1");
            CHECK(json == readText(golden));
        }
    }
}

TEST_CASE("error fixtures fail with the expected codes and lines") {
    static const std::regex expectRe(R"(//\s*expect-error:\s*(SFX\d+)(?:\s+line\s+(\d+))?)");
    auto files = slangFiles(kTests / "errors");
    REQUIRE(!files.empty());
    for (const auto& f : files) {
        CAPTURE(f.filename().string());
        std::string text = readText(f);
        std::vector<std::pair<std::string, int>> expected;
        for (std::sregex_iterator it(text.begin(), text.end(), expectRe), end; it != end; ++it)
            expected.emplace_back((*it)[1].str(), (*it)[2].matched ? std::stoi((*it)[2].str()) : -1);
        REQUIRE_MESSAGE(!expected.empty(), "fixture has no expect-error comment");

        sfx::CookResult r = cookFile(f);
        INFO(allErrors(r));
        CHECK_FALSE(r.ok);
        CHECK(r.package.empty());
        for (const auto& [code, line] : expected) {
            CAPTURE(code);
            CAPTURE(line);
            bool found = std::any_of(r.errors.begin(), r.errors.end(), [&](const sfx::Diagnostic& d) {
                return d.code == code && (line < 0 || d.line == line);
            });
            CHECK(found);
        }
        // Each fixture reports its own problem and nothing else.
        for (const auto& d : r.errors) {
            bool listed = std::any_of(expected.begin(), expected.end(), [&](auto& e) { return e.first == d.code; });
            CHECK_MESSAGE(listed, "unexpected " << sfx::format(d));
        }
    }
}

TEST_CASE("every cooker error code has an error fixture") {
    // Codes that a fixture cannot reach: a missing file is tested below, and
    // SFX900 means a bug in the cooker.
    std::string all;
    for (const auto& f : slangFiles(kTests / "errors")) all += readText(f);
    std::string internal = readText(kTests / ".." / "src" / "cook" / "internal.h");
    static const std::regex codeRe(R"re("(SFX\d+)")re");
    for (std::sregex_iterator it(internal.begin(), internal.end(), codeRe), end; it != end; ++it) {
        std::string code = (*it)[1].str();
        if (code == "SFX000" || code == "SFX900") continue;
        CAPTURE(code);
        CHECK(all.find("expect-error: " + code) != std::string::npos);
    }
}

TEST_CASE("missing source file is SFX000") {
    sfx::CookOptions o;
    o.path = (kTests / "no_such_file.slang").string();
    sfx::CookResult r = sfx::cook(o);
    REQUIRE_FALSE(r.ok);
    REQUIRE(r.errors.size() == 1);
    CHECK(r.errors[0].code == "SFX000");
}

TEST_CASE("cooking is deterministic and records dependencies") {
    fs::path f = kTests / "fixtures" / "basic.slang";
    sfx::CookResult a = cookFile(f), b = cookFile(f);
    REQUIRE(a.ok);
    REQUIRE(b.ok);
    CHECK(a.package == b.package);
    bool hasSfx = std::any_of(a.dependencies.begin(), a.dependencies.end(),
                              [](const std::string& d) { return fs::path(d).filename() == "sfx.slang"; });
    CHECK(hasSfx);
}

TEST_CASE("cooking from a file path reads the file") {
    sfx::CookOptions o;
    o.path = (kTests / "fixtures" / "shadow_bias.slang").string();
    sfx::CookResult r = sfx::cook(o);
    INFO(allErrors(r));
    REQUIRE(r.ok);
    auto pkg = sfx::Package::fromMemory(r.package);
    REQUIRE(pkg);
    const sfx::PassRec* p = pkg->findPass("shadow", "depth");
    REQUIRE(p);
    CHECK(int(p->state.cull) == int(sfx::CullMode::Front));
    CHECK(p->state.depthBiasConstant == doctest::Approx(1.25));
    CHECK(pkg->findStage(*p, sfx::Stage::Vertex, sfx::Target::SpirV) != nullptr);
    CHECK(pkg->findStage(*p, sfx::Stage::Fragment, sfx::Target::SpirV) == nullptr);
}

TEST_CASE("a shared entry point's code is stored once") {
    sfx::CookResult r = cookFile(kTests / "fixtures" / "targets.slang");
    REQUIRE(r.ok);
    auto pkg = sfx::Package::fromMemory(r.package);
    REQUIRE(pkg);
    for (auto target : {sfx::Target::SpirV, sfx::Target::Metal}) {
        std::vector<uint32_t> vertexOffsets;
        for (const auto& s : pkg->stages())
            if (s.stage == sfx::Stage::Vertex && s.target == target) vertexOffsets.push_back(s.code.offset);
        REQUIRE(vertexOffsets.size() == 6);
        CHECK(std::all_of(vertexOffsets.begin(), vertexOffsets.end(), [&](uint32_t o) { return o == vertexOffsets[0]; }));
    }
}

TEST_CASE("ParamWriter follows the cooked layout") {
    // Uniform-buffer rules pad float3x3 rows and float array elements to 16
    // bytes; the writer must place values where the shader reads them.
    sfx::CookOptions o;
    o.path = "params.slang";
    o.source = R"(
import sfx;
struct Params { float3x3 basis; float weights[3]; int count; uint flags; bool on; float2 offset; };
ParameterBlock<Params> params;
RWStructuredBuffer<float4> result;
[shader("compute")] [Pass("p")] [numthreads(1, 1, 1)]
void cs() {
    result[0] = float4(mul(params.basis, float3(params.weights[2], params.offset)),
                       float(params.count + params.flags) + float(params.on));
}
)";
    sfx::CookResult r = sfx::cook(o);
    INFO(allErrors(r));
    REQUIRE(r.ok);
    auto pkg = sfx::Package::fromMemory(r.package);
    REQUIRE(pkg);
    const sfx::BlockRec* block = pkg->findBlock("params");
    REQUIRE(block);
    sfx::ParamWriter w(*pkg, *block);
    REQUIRE(w.bytes().size() == block->size[0]);

    auto floatAt = [&](uint32_t offset) {
        float f;
        std::memcpy(&f, w.bytes().data() + offset, 4);
        return f;
    };
    auto offsetOf = [&](const char* name) {
        const sfx::FieldRec* f = w.field(name);
        REQUIRE_MESSAGE(f, name);
        return f->at(sfx::Target::SpirV).offset;
    };

    CHECK(w.set("basis", {1, 2, 3, 4, 5, 6, 7, 8, 9}));
    const uint32_t basis = offsetOf("basis");
    CHECK(floatAt(basis + 0) == 1);
    CHECK(floatAt(basis + 8) == 3);
    CHECK(floatAt(basis + 16) == 4);  // second row starts on a 16-byte boundary
    CHECK(floatAt(basis + 32) == 7);
    CHECK(floatAt(basis + 40) == 9);
    CHECK(floatAt(basis + 12) == 0);  // padding untouched

    CHECK(w.set("weights", 0.5f, 2));
    CHECK(floatAt(offsetOf("weights") + 2 * w.field("weights")->at(sfx::Target::SpirV).arrayStride) == 0.5f);
    CHECK(w.field("weights")->at(sfx::Target::SpirV).arrayStride == 16);

    CHECK(w.set("count", int32_t(-3)));
    CHECK(w.set("flags", 7u));
    CHECK(w.set("on", true));
    CHECK(w.set("offset", {0.25f, 0.75f}));
    CHECK(floatAt(offsetOf("offset") + 4) == 0.75f);

    // Misuse is reported, not written.
    auto before = std::vector<std::byte>(w.bytes().begin(), w.bytes().end());
    CHECK_FALSE(w.set("missing", 1.f));
    CHECK(w.error().find("no field 'missing'") != std::string::npos);
    CHECK_FALSE(w.set("count", 1.f));
    CHECK(w.error().find("int32") != std::string::npos);
    CHECK_FALSE(w.set("offset", {1.f, 2.f, 3.f}));
    CHECK(w.error().find("takes 2 values") != std::string::npos);
    CHECK_FALSE(w.set("weights", 1.f, 3));
    CHECK(w.error().find("3 elements") != std::string::npos);
    CHECK_FALSE(w.setHandle("result", 1));
    CHECK(w.error().find("only written on Metal") != std::string::npos);
    CHECK(std::equal(before.begin(), before.end(), w.bytes().begin()));

    // Metal lays the same block out differently: float arrays are packed and
    // the block is an argument buffer.
    sfx::ParamWriter m(*pkg, *block, sfx::Target::Metal);
    REQUIRE(m.bytes().size() == block->size[sfx::targetIndex(sfx::Target::Metal)]);
    const sfx::FieldLayout& mw = m.field("weights")->at(sfx::Target::Metal);
    CHECK(mw.arrayStride == 4);
    CHECK(m.set("weights", 0.5f, 2));
    float got = 0;
    std::memcpy(&got, m.bytes().data() + mw.offset + 8, 4);
    CHECK(got == 0.5f);
    CHECK(m.set("basis", {1, 2, 3, 4, 5, 6, 7, 8, 9}));
    std::memcpy(&got, m.bytes().data() + m.field("basis")->at(sfx::Target::Metal).offset + 16, 4);
    CHECK(got == 4);  // float3x3 rows are 16 bytes on Metal too
    CHECK_FALSE(m.setHandle("missing", 1));
    CHECK(m.error().find("no resource") != std::string::npos);
}

// Slang's WGSL numbers the fields of a struct nested in a vertex input at an
// explicit [[vk::location]] wrongly (the columns of vulkan-shadow-demo's
// instance transform: the second lands on the free location 1); the cooker puts
// back the locations reflection reports, which are also SPIR-V's.
TEST_CASE("WGSL vertex inputs keep the reflected locations") {
    sfx::CookOptions o;
    o.path = "nested_input.slang";
    o.source = R"(
import sfx;
struct Xform { float4 c0; float4 c1; float4 c2; };
struct VIn {
    [[vk::location(0)]] float3 position;  // 1 is left free, as in a shadow pass
    [[vk::location(2)]] Xform xf;         // 2..4, one per column
    [[vk::location(6)]] float4 color;
};
struct VOut { float4 pos : SV_Position; float4 tint; };
[shader("vertex")] [Pass("t", "main")]
VOut vs(VIn v) {
    VOut r;
    r.pos = v.xf.c0 * v.position.x + v.xf.c1 * v.position.y + v.xf.c2;
    r.tint = v.color;
    return r;
}
[shader("fragment")] [Pass("t", "main")]
float4 fs(VOut i) : SV_Target { return i.tint; }
)";
    o.targets = sfx::targetBit(sfx::Target::SpirV) | sfx::targetBit(sfx::Target::Wgsl);
    sfx::CookResult r = sfx::cook(o);
    INFO(allErrors(r));
    REQUIRE(r.ok);
    auto pkg = sfx::Package::fromMemory(r.package);
    REQUIRE(pkg);
    const sfx::PassRec* pass = pkg->findPass("t");
    REQUIRE(pass);
    const sfx::StageRec* vs = pkg->findStage(*pass, sfx::Stage::Vertex, sfx::Target::Wgsl);
    REQUIRE(vs);
    auto code = pkg->code(*vs);
    const std::string text(reinterpret_cast<const char*>(code.data()), code.size());
    INFO(text);

    std::map<std::string, uint32_t> wgsl;
    static const std::regex field(R"(@location\((\d+)\) (\w+)_\d+ :)");
    for (std::sregex_iterator it(text.begin(), text.end(), field), end; it != end; ++it)
        wgsl[(*it)[2].str()] = uint32_t(std::stoul((*it)[1].str()));
    std::set<uint32_t> seen;
    for (const auto& in : pkg->vertexInputs(*pass)) {
        std::string name(pkg->str(in.name));
        std::string leaf = name.substr(name.rfind('.') + 1);
        CAPTURE(name);
        REQUIRE(wgsl.count(leaf));
        CHECK(wgsl[leaf] == in.location);
        CHECK(seen.insert(in.location).second);
    }
    CHECK(seen == std::set<uint32_t>{0, 2, 3, 4, 6});
}

TEST_CASE("the Slang loaded at run time is the one the cooker was built against") {
    // On Windows a slang-compiler.dll on PATH (a Vulkan SDK has one) wins
    // unless sfx_copy_slang_runtime() put the SDK's next to the executable.
    std::string detail;
    INFO(detail);
    CHECK(sfx::slangVersionsMatch(&detail));
    MESSAGE(detail);
}

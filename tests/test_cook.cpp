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

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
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

        // Code is real SPIR-V with the entry point the package names.
        for (const auto& s : pkg->stages()) {
            auto words = pkg->spirv(s);
            REQUIRE(words.size() > 5);
            CHECK(words[0] == 0x07230203u);
            std::string_view bytes(reinterpret_cast<const char*>(words.data()), words.size() * 4);
            CHECK(bytes.find(pkg->str(s.entryPoint)) != std::string_view::npos);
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
    std::vector<uint32_t> vertexOffsets;
    for (const auto& s : pkg->stages())
        if (s.stage == sfx::Stage::Vertex) vertexOffsets.push_back(s.code.offset);
    REQUIRE(vertexOffsets.size() == 6);
    CHECK(std::all_of(vertexOffsets.begin(), vertexOffsets.end(), [&](uint32_t o) { return o == vertexOffsets[0]; }));
}

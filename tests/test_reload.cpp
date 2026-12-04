// sfx::Reloader: edits to a source and to a module it imports are recooked;
// a broken edit reports diagnostics and keeps the last good package. No GPU.
#include <doctest/doctest.h>

#include "sfx/reload.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

const char* kModule = R"(
module tint;
public struct Tint { public float4 color; };
)";

const char* kModuleGrown = R"(
module tint;
public struct Tint { public float4 color; public float4 extra; };
)";

std::string mainSource(const char* blend) {
    return std::string(R"(
import sfx;
import tint;

ParameterBlock<Tint> tint;

struct VOut { float4 pos : SV_Position; };

[shader("vertex")] [Pass("t")]
VOut vs(float3 p : POSITION) { VOut o; o.pos = float4(p, 1); return o; }

[shader("fragment")] [Pass("t")] [Blend(BlendPreset.)") + blend + R"()]
float4 fs(VOut i) : SV_Target { return tint.color; }
)";
}

// Writes `text` with a modification time later than any written before, so a
// change is seen whatever the file system's time resolution.
void writeFile(const fs::path& p, const std::string& text) {
    static auto stamp = fs::file_time_type::clock::now();
    stamp += 2s;
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    fs::last_write_time(p, stamp);
}

struct TempDir {
    fs::path path;
    TempDir() {
        std::random_device rd;
        path = fs::temp_directory_path() / ("sfx_reload_" + std::to_string(rd()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

uint32_t blockSize(const sfx::Package& pkg) {
    const sfx::BlockRec* b = pkg.findBlock("tint");
    REQUIRE(b);
    return b->size[0];  // SPIR-V
}

}  // namespace

TEST_CASE("reloader recooks edits and keeps the last good package") {
    TempDir dir;
    const fs::path main = dir.path / "main.slang";
    const fs::path module = dir.path / "tint.slang";
    writeFile(module, kModule);
    writeFile(main, mainSource("Opaque"));

    sfx::CookOptions o;
    o.path = main.string();
    o.includeDirs.push_back(dir.path.string());
    o.targets = 1;
    sfx::Reloader r(o, 20ms);

    REQUIRE(r.package());
    CHECK(r.errors().empty());
    CHECK(r.generation() == 1);
    const auto watched = r.watched();
    CHECK(std::any_of(watched.begin(), watched.end(),
                      [&](const std::string& f) { return fs::path(f).filename() == "tint.slang"; }));
    CHECK(r.package()->findPass("t")->state.targets[0].enable == 0);
    CHECK(blockSize(*r.package()) == 16);
    CHECK_FALSE(r.poll());

    SUBCASE("blend attribute, imported module, syntax error, fix") {
        writeFile(main, mainSource("Alpha"));
        auto c = r.wait(10s);
        REQUIRE(c);
        CHECK(c->ok);
        CHECK(r.generation() == 2);
        const sfx::BlendTarget& t = r.package()->findPass("t")->state.targets[0];
        CHECK(t.enable == 1);
        CHECK((t.srcColor == sfx::BlendFactor::SrcAlpha));

        writeFile(module, kModuleGrown);
        c = r.wait(10s);
        REQUIRE(c);
        CHECK(c->ok);
        CHECK(r.generation() == 3);
        CHECK(blockSize(*r.package()) == 32);

        writeFile(main, mainSource("Alpha") + "\nfloat4 broken(\n");
        c = r.wait(10s);
        REQUIRE(c);
        CHECK_FALSE(c->ok);
        CHECK_FALSE(c->errors.empty());
        CHECK(r.generation() == 3);
        REQUIRE(r.package());
        CHECK(blockSize(*r.package()) == 32);
        CHECK(r.package()->findPass("t")->state.targets[0].enable == 1);
        // Reported once per change.
        CHECK_FALSE(r.wait(200ms));

        // A failed cook keeps watching the module.
        writeFile(module, kModule);
        writeFile(main, mainSource("Opaque"));
        c = r.wait(10s);
        REQUIRE(c);
        CHECK(c->ok);
        CHECK(r.generation() == 4);
        CHECK(blockSize(*r.package()) == 16);
        CHECK(r.package()->findPass("t")->state.targets[0].enable == 0);
    }
}

TEST_CASE("reloader starts from a broken source") {
    TempDir dir;
    const fs::path main = dir.path / "main.slang";
    const fs::path module = dir.path / "tint.slang";
    writeFile(module, kModule);
    writeFile(main, "import sfx;\nfloat4 broken(\n");

    sfx::CookOptions o;
    o.path = main.string();
    o.includeDirs.push_back(dir.path.string());
    o.targets = 1;
    sfx::Reloader r(o, 20ms);
    CHECK_FALSE(r.package());
    CHECK_FALSE(r.errors().empty());
    CHECK(r.generation() == 0);

    writeFile(main, mainSource("Opaque"));
    auto c = r.wait(10s);
    REQUIRE(c);
    CHECK(c->ok);
    REQUIRE(r.package());
    CHECK(r.generation() == 1);
}

TEST_CASE("reloader sees a broken import fixed and a deleted import dropped") {
    TempDir dir;
    const fs::path main = dir.path / "main.slang";
    const fs::path module = dir.path / "tint.slang";
    writeFile(module, "module tint;\npublic struct Tint { public float4 color }\n");  // no ';'
    writeFile(main, mainSource("Opaque"));

    sfx::CookOptions o;
    o.path = main.string();
    o.includeDirs.push_back(dir.path.string());
    o.targets = 1;
    sfx::Reloader r(o, 20ms);
    CHECK_FALSE(r.package());
    CHECK_FALSE(r.errors().empty());

    // Only the module is fixed: the cook that failed in it never listed it.
    writeFile(module, kModule);
    auto c = r.wait(10s);
    REQUIRE(c);
    CHECK(c->ok);
    CHECK(r.generation() == 1);

    // The module goes, and the source stops importing it.
    fs::remove(module);
    writeFile(main, R"(
import sfx;
struct VOut { float4 pos : SV_Position; };
[shader("vertex")] [Pass("t")]
VOut vs(float3 p : POSITION) { VOut o; o.pos = float4(p, 1); return o; }
[shader("fragment")] [Pass("t")] [Blend(BlendPreset.Alpha)]
float4 fs(VOut i) : SV_Target { return float4(1, 0, 0, 1); }
)");
    c = r.wait(10s);
    REQUIRE(c);
    CHECK(c->ok);
    CHECK(r.generation() == 2);
    CHECK(r.package()->findPass("t")->state.targets[0].enable == 1);
}

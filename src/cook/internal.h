// Shared between the cooker's source files. Not installed.
#pragma once

#include "sfx/cook.h"
#include "sfx/package.h"

#include <slang.h>

#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sfx::detail {

// Error codes, one per cook-time check. tests/errors/ has a fixture for each.
namespace err {
inline constexpr const char* CannotRead = "SFX000";
inline constexpr const char* UnknownAttribute = "SFX001";       // Slang E31000
inline constexpr const char* Compile = "SFX002";                // any other Slang error
inline constexpr const char* NoPass = "SFX101";                 // entry point without [Pass]
inline constexpr const char* NoVertexStage = "SFX102";
inline constexpr const char* DuplicateStage = "SFX103";
inline constexpr const char* MixedCompute = "SFX104";
inline constexpr const char* StateConflict = "SFX105";
inline constexpr const char* DuplicateAttribute = "SFX106";
inline constexpr const char* StateOnCompute = "SFX107";
inline constexpr const char* BadTarget = "SFX108";              // blend/color write target not written
inline constexpr const char* BadArgument = "SFX111";
inline constexpr const char* EmptyName = "SFX112";
inline constexpr const char* NotEntryPoint = "SFX113";            // [Pass] without [shader(...)]
inline constexpr const char* NoPasses = "SFX114";                 // module defines no pass
inline constexpr const char* LooseUniform = "SFX201";
inline constexpr const char* EntryPointUniform = "SFX202";
inline constexpr const char* PushConstantSize = "SFX203";
inline constexpr const char* TooManySamplers = "SFX204";
inline constexpr const char* MultiplePushConstants = "SFX205";
inline constexpr const char* Unsupported = "SFX206";            // resource kind the package cannot describe
inline constexpr const char* Internal = "SFX900";
}  // namespace err

inline constexpr uint32_t kMaxPushConstantBytes = 128;
inline constexpr uint32_t kMaxSamplersPerStage = 16;

struct Context {
    std::string path;
    std::string source;
    std::vector<Diagnostic>* errors = nullptr;

    void error(const char* code, int line, std::string message) const {
        errors->push_back({code, path, line, std::move(message)});
    }
    bool failed() const { return !errors->empty(); }

    // Line of the first declaration-looking use of `name`: `name(` for
    // functions, `name;` / `name :` / `name[` for variables. 0 if not found.
    int lineOf(std::string_view name, bool function) const;
};

// ---------------------------------------------------------------- SPIR-V scan

struct SpirvUsage {
    bool valid = false;
    std::set<std::pair<uint32_t, uint32_t>> bindings;  // (set, binding)
    bool pushConstants = false;
};

SpirvUsage scanSpirv(std::span<const uint32_t> words);

// ---------------------------------------------------------------- WGSL scan

struct WgslUsage {
    bool valid = false;
    std::map<std::pair<uint32_t, uint32_t>, std::string> bindings;  // (group, binding) -> WGSL type
    size_t pushConstantLine = std::string_view::npos;  // offset of the bare var<uniform>
};

WgslUsage scanWgsl(std::string_view text);
// Gives the push constant @group(pushGroup) @binding(0), and turns off the
// derivative uniformity analysis SPIR-V and MSL do not have.
std::string patchWgsl(std::string_view text, const WgslUsage& usage, uint32_t pushGroup);
// Gives the vertex entry point's located inputs, in order, the locations
// reflection reports. Slang 2026.17 numbers the fields of a struct nested in
// a vertex input wrongly in WGSL (a float4 column lands on the location of an
// earlier input) while its reflection, and its SPIR-V, have them right. False
// if the entry point or its inputs cannot be read, or their count differs.
bool fixWgslVertexLocations(std::string& text, std::string_view entry, std::span<const VertexInputRec> inputs);

// ---------------------------------------------------------------- reflection

// Turns Slang layouts into package records. Blocks are shared by every pass
// of the package and added once; bindings are per pass.
class Reflector {
public:
    Reflector(PackageBuilder& b, const Context& ctx) : b_(b), ctx_(ctx) {}

    struct PassLayout {
        std::vector<BindingRec> bindings;
        uint32_t pushConstantBlock = kNone;
    };

    // Global parameters of a linked program.
    bool globals(slang::ProgramLayout* layout, PassLayout& out);

    // Adds the Metal side (slots, argument buffer offsets, Metal field
    // layouts) to what globals() found, from the same program's Metal layout.
    bool metal(slang::ProgramLayout* layout, PassLayout& out);

    // Adds the WGSL side (@group/@binding, WGSL field layouts and sizes)
    // from the same program's WGSL layout. A push-constant block gets its
    // group later, once the package's highest group is known.
    bool wgsl(slang::ProgramLayout* layout, PassLayout& out);
    // False (with errors) for what crashes Slang's WGSL code generation.
    bool wgslCanGenerate(const PassLayout& in);

    // Entry point checks and varyings.
    bool entryPointUniforms(slang::EntryPointReflection* ep, int line);
    // `matrices` (if given) collects inputs that are matrices.
    void vertexInputs(slang::EntryPointReflection* ep, std::vector<VertexInputRec>& out,
                      std::vector<std::string>* matrices = nullptr);
    uint32_t colorTargets(slang::EntryPointReflection* ep);

private:
    PackageBuilder& b_;
    const Context& ctx_;
    std::map<std::string, uint32_t> blockIndex_;

    uint32_t block(const std::string& name, slang::TypeLayoutReflection* element, BlockKind kind, uint32_t set,
                   uint32_t binding);
    void addFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base);
    bool metalFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base, const BlockRec& block,
                     const std::string& blockName, bool inArgumentBuffer, PassLayout& out, uint32_t& extent);
    void addAnnotations(slang::VariableReflection* v, FieldRec& f);
    bool resources(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t set, uint32_t base,
                   uint32_t blockIdx, PassLayout& out);
    bool resource(slang::TypeLayoutReflection* t, const std::string& name, uint32_t set, uint32_t binding,
                  uint32_t blockIdx, PassLayout& out);
    void varyings(slang::VariableLayoutReflection* v, const std::string& prefix, uint32_t base,
                  std::vector<VertexInputRec>& out, std::vector<std::string>* matrices);
    bool wgslFields(slang::TypeLayoutReflection* t, const std::string& prefix, uint32_t base, uint32_t bindingBase,
                    const BlockRec& block, const std::string& blockName, bool pushConstant, PassLayout& out);
};

ScalarType scalarOf(slang::TypeReflection* t);

}  // namespace sfx::detail

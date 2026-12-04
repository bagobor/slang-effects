// sfx_cook: Slang module -> sfx package. Links Slang; runtime code does not
// need this header.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sfx {

struct CookOptions {
    std::string path;            // source file; also the name in diagnostics
    std::string source;          // if not empty, compiled instead of reading `path`
    std::vector<std::string> includeDirs;  // module search paths (sfx.slang's dir is added)
    std::vector<std::pair<std::string, std::string>> defines;
    std::string sfxModuleDir;    // where `import sfx;` is found; empty = built-in default
    // Code targets, bits of sfx::Target (1 = SPIR-V, 2 = Metal, 4 = WGSL).
    // SPIR-V is always cooked: its layout is the one every other target is
    // matched to.
    uint32_t targets = 0x7;
    // Slang optimization level: 0 none, 1 default, 2 high, 3 maximal
    // (slangc's -O0..-O3).
    int optimization = 1;
    // Matrices in buffers are column-major unless a declaration says
    // otherwise (slangc's -matrix-layout-column-major); row-major by default,
    // as in Slang. Prefer this to per-member column_major: Slang gives an
    // array of matrices declared column_major the opposite layout in SPIR-V
    // from a single one (2026.17).
    bool columnMajor = false;
};

struct Diagnostic {
    std::string code;     // "SFX105", or "slang" for compiler errors
    std::string file;
    int line = 0;         // 1-based, 0 = unknown
    std::string message;
};

std::string format(const Diagnostic& d);

struct CookResult {
    bool ok = false;
    std::vector<std::byte> package;
    std::vector<Diagnostic> errors;
    std::vector<std::string> warnings;       // Slang warnings, as text
    std::vector<std::string> dependencies;   // files read, for depfiles
};

// Thread-safe: concurrent calls run one after another.
CookResult cook(const CookOptions& options);

// The Slang release the cooker was compiled against (its headers' tag, empty
// if they have none) and the build tag of the library loaded at run time.
// They differ when the loader finds another Slang first, as on Windows when
// slang-compiler.dll is not next to the executable and a Vulkan SDK on PATH
// has its own.
std::string slangHeaderVersion();
std::string slangLoadedVersion();
// False, with both versions in *detail, when the loaded Slang is not the
// one the headers name. True when the headers name none.
bool slangVersionsMatch(std::string* detail = nullptr);

}  // namespace sfx

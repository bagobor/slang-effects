// sfxc: command-line cooker.
//
//   sfxc [options] effect.slang
//   sfxc --dump effect.sfxpkg            print a package as JSON
//   sfxc --extract <dir> effect.sfxpkg   write each stage's code to <dir>
#include "sfx/cook.h"
#include "sfx/package.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

const char* kUsage = R"(usage: sfxc [options] <effect.slang>
       sfxc --dump <effect.sfxpkg>
       sfxc --extract <dir> <effect.sfxpkg>   code as <entry point>.spv/.metal/.wgsl

options:
  -o, --out <file>      package to write (default: <input>.sfxpkg)
  --json <file>         also write the package as JSON ('-' = stdout)
  --json-code           include code sizes and hashes in the JSON
  -I <dir>              add a module search path
  -D <name>[=<value>]   preprocessor define
  --depfile <file>      write a Make-style depfile of the files read
  --sfx-dir <dir>       where `import sfx;` is found (default: built in)
  -O<n>                 Slang optimization level 0-3 (default 1)
  -matrix-layout-column-major / -matrix-layout-row-major
                        default layout of matrices in buffers (default row-major)
  --target <list>       code targets, comma-separated: spirv, metal, wgsl
                        (default: all three; spirv is always cooked)
  --version             the Slang sfxc was built against and the one it loaded
  -h, --help
)";

bool writeFile(const std::string& path, const void* data, size_t size) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(static_cast<const char*>(data), std::streamsize(size));
    return bool(f);
}

std::string depEscape(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == ' ' || c == '#') r += '\\';
        if (c == '$') r += '$';
        r += c;
    }
    return r;
}

int fail(const std::string& msg) {
    std::fprintf(stderr, "sfxc: %s\n", msg.c_str());
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    sfx::CookOptions opts;
    std::string out, json, depfile, dump, extract;
    bool jsonCode = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "sfxc: %s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            std::fputs(kUsage, stdout);
            return 0;
        } else if (a == "--version") {
            std::string detail;
            const bool match = sfx::slangVersionsMatch(&detail);
            std::printf("sfxc: %s%s\n", detail.c_str(), match ? "" : " (MISMATCH)");
            return match ? 0 : 1;
        } else if (a == "-o" || a == "--out") {
            out = next();
        } else if (a == "--json") {
            json = next();
        } else if (a == "--json-code") {
            jsonCode = true;
        } else if (a == "-I") {
            opts.includeDirs.push_back(next());
        } else if (a.rfind("-I", 0) == 0) {
            opts.includeDirs.push_back(a.substr(2));
        } else if (a == "-D" || a.rfind("-D", 0) == 0) {
            std::string d = a == "-D" ? next() : a.substr(2);
            size_t eq = d.find('=');
            opts.defines.emplace_back(d.substr(0, eq), eq == std::string::npos ? "1" : d.substr(eq + 1));
        } else if (a.size() == 3 && a[0] == '-' && a[1] == 'O' && a[2] >= '0' && a[2] <= '3') {
            opts.optimization = a[2] - '0';
        } else if (a == "-matrix-layout-column-major") {
            opts.columnMajor = true;
        } else if (a == "-matrix-layout-row-major") {
            opts.columnMajor = false;
        } else if (a == "--depfile") {
            depfile = next();
        } else if (a == "--sfx-dir") {
            opts.sfxModuleDir = next();
        } else if (a == "--target") {
            // Comma-separated; SPIR-V is always included.
            std::string list = next();
            opts.targets = sfx::targetBit(sfx::Target::SpirV);
            for (size_t at = 0; at <= list.size();) {
                size_t comma = list.find(',', at);
                std::string t = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                if (t == "metal") opts.targets |= sfx::targetBit(sfx::Target::Metal);
                else if (t == "wgsl") opts.targets |= sfx::targetBit(sfx::Target::Wgsl);
                else if (t != "spirv") return fail("unknown target '" + t + "' (spirv, metal, wgsl)");
                if (comma == std::string::npos) break;
                at = comma + 1;
            }
        } else if (a == "--dump") {
            dump = next();
        } else if (a == "--extract") {
            extract = next();
        } else if (!a.empty() && a[0] == '-') {
            return fail("unknown option " + a + "\n" + kUsage);
        } else if (opts.path.empty()) {
            opts.path = a;
        } else {
            return fail("more than one input");
        }
    }

    sfx::JsonOptions jo;
    jo.includeCode = jsonCode;

    if (!dump.empty()) {
        std::string err;
        auto pkg = sfx::Package::load(dump, &err);
        if (!pkg) return fail(dump + ": " + err);
        std::cout << sfx::toJson(*pkg, jo);
        return 0;
    }
    if (!extract.empty()) {
        if (opts.path.empty()) return fail("--extract needs a package");
        std::string err;
        auto pkg = sfx::Package::load(opts.path, &err);
        if (!pkg) return fail(opts.path + ": " + err);
        std::error_code ec;
        std::filesystem::create_directories(extract, ec);
        for (const auto& s : pkg->stages()) {
            // The name becomes a file name: a package from elsewhere must not
            // reach outside <dir>, so only identifiers are accepted.
            std::string_view entry = pkg->str(s.entryPoint);
            bool identifier = !entry.empty() && !std::isdigit(static_cast<unsigned char>(entry[0]));
            for (char c : entry) identifier = identifier && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
            if (!identifier) return fail("entry point '" + std::string(entry) + "' is not an identifier");
            const char* ext = s.target == sfx::Target::SpirV ? ".spv" : s.target == sfx::Target::Metal ? ".metal" : ".wgsl";
            std::string path = (std::filesystem::path(extract) / (std::string(pkg->str(s.entryPoint)) + ext)).string();
            auto code = pkg->code(s);
            if (!writeFile(path, code.data(), code.size())) return fail("cannot write " + path);
        }
        return 0;
    }
    if (opts.path.empty()) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    if (out.empty()) out = std::filesystem::path(opts.path).replace_extension(".sfxpkg").string();

    // Another Slang cooks differently, or not at all: say so, but cook.
    if (std::string detail; !sfx::slangVersionsMatch(&detail))
        std::fprintf(stderr, "sfxc: warning: %s\n", detail.c_str());
    sfx::CookResult r = sfx::cook(opts);
    for (const auto& w : r.warnings) std::fprintf(stderr, "%s\n", w.c_str());
    for (const auto& e : r.errors) std::fprintf(stderr, "%s\n", sfx::format(e).c_str());
    if (!r.ok) return 1;

    if (!writeFile(out, r.package.data(), r.package.size())) return fail("cannot write " + out);

    if (!json.empty()) {
        std::string err;
        auto pkg = sfx::Package::fromMemory(r.package, &err);
        if (!pkg) return fail("internal: cooked package does not load: " + err);
        std::string text = sfx::toJson(*pkg, jo);
        if (json == "-")
            std::cout << text;
        else if (!writeFile(json, text.data(), text.size()))
            return fail("cannot write " + json);
    }

    if (!depfile.empty()) {
        std::string text = depEscape(out) + ":";
        for (const auto& d : r.dependencies) text += " \\\n  " + depEscape(d);
        text += "\n";
        if (!writeFile(depfile, text.data(), text.size())) return fail("cannot write " + depfile);
    }
    return 0;
}

// Reads the module-scope resource declarations of Slang's WGSL, and gives the
// push-constant variable the binding WebGPU needs.
//
// Slang writes each global on one line at column 0:
//     @binding(1) @group(0) var tex_0 : texture_2d<f32>;
//     var<uniform> draw_0 : Draw_std430_0;          <- a push constant
// Function-local variables are indented, so only column-0 lines are read.
#include "internal.h"

#include <cstdlib>

namespace sfx::detail {

namespace {

bool attribute(std::string_view line, std::string_view name, uint32_t& value) {
    size_t at = line.find(name);
    if (at == std::string_view::npos) return false;
    at += name.size();
    char* end = nullptr;
    std::string digits(line.substr(at, 12));
    unsigned long v = std::strtoul(digits.c_str(), &end, 10);
    if (end == digits.c_str() || *end != ')') return false;
    value = uint32_t(v);
    return true;
}

}  // namespace

WgslUsage scanWgsl(std::string_view text) {
    WgslUsage u;
    u.valid = true;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (line.rfind("var<uniform> ", 0) == 0) {
            // No attributes: the push constant.
            if (u.pushConstantLine != std::string_view::npos) u.valid = false;
            u.pushConstantLine = size_t(line.data() - text.data());
            continue;
        }
        if (line.rfind("@binding(", 0) != 0) continue;
        uint32_t binding = 0, group = 0;
        size_t colon = line.find(" : "), semicolon = line.rfind(';');
        if (!attribute(line, "@binding(", binding) || !attribute(line, "@group(", group) ||
            line.find(" var") == std::string_view::npos || colon == std::string_view::npos ||
            semicolon == std::string_view::npos || semicolon < colon) {
            u.valid = false;
            continue;
        }
        // "var<uniform> x : T" is a uniform buffer whatever T is.
        std::string_view decl = line.substr(line.find(" var"));
        std::string type(line.substr(colon + 3, semicolon - colon - 3));
        if (decl.rfind(" var<uniform>", 0) == 0) type = "uniform";
        else if (decl.rfind(" var<storage, read>", 0) == 0) type = "storage, read";
        else if (decl.rfind(" var<storage", 0) == 0) type = "storage";
        u.bindings[{group, binding}] = std::move(type);
    }
    return u;
}

std::string patchWgsl(std::string_view text, const WgslUsage& usage, uint32_t pushGroup) {
    std::string out = "diagnostic(off, derivative_uniformity);\n";
    if (usage.pushConstantLine == std::string_view::npos) {
        out += text;
        return out;
    }
    out += text.substr(0, usage.pushConstantLine);
    out += "@binding(0) @group(" + std::to_string(pushGroup) + ") ";
    out += text.substr(usage.pushConstantLine);
    return out;
}

}  // namespace sfx::detail

// Reads which descriptor bindings and push constants a SPIR-V module declares.
// Slang drops unused globals from each entry point's code, so this gives the
// stages that use each binding, and a cross-check of the reflected layout.
#include "internal.h"

#include <map>

namespace sfx::detail {

SpirvUsage scanSpirv(std::span<const uint32_t> words) {
    constexpr uint32_t kMagic = 0x07230203;
    constexpr uint32_t OpVariable = 59, OpDecorate = 71;
    constexpr uint32_t DecorationBinding = 33, DecorationDescriptorSet = 34;
    constexpr uint32_t StorageClassPushConstant = 9;

    SpirvUsage u;
    if (words.size() < 5 || words[0] != kMagic) return u;
    std::map<uint32_t, uint32_t> sets, bindings;
    size_t i = 5;
    while (i < words.size()) {
        uint32_t op = words[i] & 0xFFFF, len = words[i] >> 16;
        if (len == 0 || i + len > words.size()) return u;
        if (op == OpDecorate && len >= 4) {
            if (words[i + 2] == DecorationDescriptorSet) sets[words[i + 1]] = words[i + 3];
            if (words[i + 2] == DecorationBinding) bindings[words[i + 1]] = words[i + 3];
        } else if (op == OpVariable && len >= 4 && words[i + 3] == StorageClassPushConstant) {
            u.pushConstants = true;
        }
        i += len;
    }
    for (auto [id, binding] : bindings) {
        auto s = sets.find(id);
        u.bindings.insert({s == sets.end() ? 0u : s->second, binding});
    }
    u.valid = true;
    return u;
}

}  // namespace sfx::detail

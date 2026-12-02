#include "sfx/package.h"

#include <cstring>

namespace sfx {

Str PackageBuilder::string(std::string_view s) {
    // Reuse an identical earlier string; packages hold few, short strings.
    if (!s.empty()) {
        size_t at = strings_.find(s);
        if (at != std::string::npos) return {uint32_t(at), uint32_t(s.size())};
    }
    Str r{uint32_t(strings_.size()), uint32_t(s.size())};
    strings_.append(s);
    return r;
}

Range PackageBuilder::code(std::span<const std::byte> bytes) {
    while (code_.size() % 4) code_.push_back(std::byte{0});
    Range r{uint32_t(code_.size()), uint32_t(bytes.size())};
    code_.insert(code_.end(), bytes.begin(), bytes.end());
    return r;
}

namespace {
template <class T>
void put(std::vector<std::byte>& out, Range& r, const std::vector<T>& recs) {
    while (out.size() % 4) out.push_back(std::byte{0});
    r = {uint32_t(out.size()), uint32_t(recs.size())};
    const auto* p = reinterpret_cast<const std::byte*>(recs.data());
    out.insert(out.end(), p, p + recs.size() * sizeof(T));
}
}  // namespace

std::vector<std::byte> PackageBuilder::finish() const {
    Header h;
    h.targetMask = targetMask;
    h.source = source;
    std::vector<std::byte> out(sizeof(Header));
    put(out, h.techniques, techniques);
    put(out, h.passes, passes);
    put(out, h.stages, stages);
    put(out, h.vertexInputs, vertexInputs);
    put(out, h.bindings, bindings);
    put(out, h.blocks, blocks);
    put(out, h.fields, fields);
    put(out, h.annotations, annotations);
    put(out, h.code, code_);
    put(out, h.strings, std::vector<char>(strings_.begin(), strings_.end()));
    while (out.size() % 4) out.push_back(std::byte{0});
    h.fileSize = uint32_t(out.size());
    std::memcpy(out.data(), &h, sizeof(Header));
    return out;
}

}  // namespace sfx

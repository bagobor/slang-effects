#include "sfx/wgsl.h"

namespace sfx {

namespace {

std::optional<WgslDimension> dimension(std::string_view d) {
    if (d == "1d") return WgslDimension::D1;
    if (d == "2d") return WgslDimension::D2;
    if (d == "2d_array") return WgslDimension::D2Array;
    if (d == "cube") return WgslDimension::Cube;
    if (d == "cube_array") return WgslDimension::CubeArray;
    if (d == "3d") return WgslDimension::D3;
    return std::nullopt;
}

bool consume(std::string_view& s, std::string_view prefix) {
    if (s.substr(0, prefix.size()) != prefix) return false;
    s.remove_prefix(prefix.size());
    return true;
}

}  // namespace

std::optional<WgslType> parseWgslType(std::string_view s) {
    WgslType t;
    if (s == "uniform") return t;
    if (s == "storage" || s == "storage, read_write") {
        t.resource = WgslResource::StorageBuffer;
        return t;
    }
    if (s == "storage, read") {
        t.resource = WgslResource::ReadOnlyStorageBuffer;
        return t;
    }
    if (s == "sampler") {
        t.resource = WgslResource::Sampler;
        return t;
    }
    if (s == "sampler_comparison") {
        t.resource = WgslResource::ComparisonSampler;
        return t;
    }
    if (!consume(s, "texture_")) return std::nullopt;

    // texture_storage_<dim><format, access>
    if (consume(s, "storage_")) {
        size_t open = s.find('<'), comma = s.find(", "), close = s.rfind('>');
        if (open == std::string_view::npos || comma == std::string_view::npos || close != s.size() - 1 ||
            comma < open)
            return std::nullopt;
        auto d = dimension(s.substr(0, open));
        std::string_view access = s.substr(comma + 2, close - comma - 2);
        if (!d) return std::nullopt;
        t.resource = WgslResource::StorageTexture;
        t.dimension = *d;
        t.format = std::string(s.substr(open + 1, comma - open - 1));
        if (access == "read") t.access = WgslAccess::Read;
        else if (access == "write") t.access = WgslAccess::Write;
        else if (access == "read_write") t.access = WgslAccess::ReadWrite;
        else return std::nullopt;
        return t;
    }

    t.resource = WgslResource::Texture;
    // texture_depth_[multisampled_]<dim>: no element type.
    if (consume(s, "depth_")) {
        t.sampleType = WgslSampleType::Depth;
        t.multisampled = consume(s, "multisampled_");
        auto d = dimension(s);
        if (!d) return std::nullopt;
        t.dimension = *d;
        return t;
    }
    // texture_[multisampled_]<dim><f32|i32|u32>
    t.multisampled = consume(s, "multisampled_");
    size_t open = s.find('<');
    if (open == std::string_view::npos || s.back() != '>') return std::nullopt;
    auto d = dimension(s.substr(0, open));
    std::string_view element = s.substr(open + 1, s.size() - open - 2);
    if (!d) return std::nullopt;
    t.dimension = *d;
    if (element == "f32") t.sampleType = WgslSampleType::Float;
    else if (element == "i32") t.sampleType = WgslSampleType::Sint;
    else if (element == "u32") t.sampleType = WgslSampleType::Uint;
    else return std::nullopt;
    return t;
}

}  // namespace sfx

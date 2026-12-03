// Filling a block's uniform bytes by field name.
//
// Meant for tools and simple applications: an editor that draws sliders from
// UI annotations, a test, a demo. Engines with their own C++ structs can
// copy those instead and use the package only to check sizes and offsets.
#pragma once

#include "sfx/package.h"

#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfx {

class ParamWriter {
public:
    // Zero-filled bytes of the block's size for `target`, laid out by that
    // target's rules. On Metal a ParameterBlock's bytes are its whole
    // argument buffer: uniforms plus resource handles (see setHandle).
    ParamWriter(const Package& pkg, const BlockRec& block, Target target = Target::SpirV);

    const BlockRec& block() const { return *block_; }
    Target target() const { return target_; }
    const FieldRec* field(std::string_view name) const;

    // Writes rows * cols values, given row by row (matrix[r][c] at r*cols+c,
    // the order Slang's mul(m, v) reads, so translation is the last column).
    // `element` picks an array element. Returns false, and sets error(), when
    // the field is missing, the type differs or the count is not rows*cols.
    bool set(std::string_view name, std::span<const float> values, uint32_t element = 0);
    bool set(std::string_view name, std::span<const int32_t> values, uint32_t element = 0);
    bool set(std::string_view name, std::span<const uint32_t> values, uint32_t element = 0);
    bool set(std::string_view name, std::initializer_list<float> v, uint32_t element = 0) {
        return set(name, std::span<const float>(v.begin(), v.size()), element);
    }
    bool set(std::string_view name, float v, uint32_t element = 0) { return set(name, {v}, element); }
    bool set(std::string_view name, int32_t v, uint32_t element = 0) {
        return set(name, std::span<const int32_t>(&v, 1), element);
    }
    bool set(std::string_view name, uint32_t v, uint32_t element = 0) {
        return set(name, std::span<const uint32_t>(&v, 1), element);
    }
    bool set(std::string_view name, bool v, uint32_t element = 0) {
        uint32_t u = v ? 1u : 0u;
        return setRaw(name, ScalarType::Bool, &u, 1, element);
    }

    // Metal argument buffers: stores a resource's 8-byte handle, given by
    // the member's name inside the block ("checker"). Textures and samplers
    // take MTLResourceID (texture.gpuResourceID), buffers their gpuAddress
    // plus offset. sfx/mtl.h has typed wrappers.
    bool setHandle(std::string_view name, uint64_t handle, uint32_t element = 0);

    std::span<const std::byte> bytes() const { return data_; }
    std::span<std::byte> bytes() { return data_; }
    const std::string& error() const { return error_; }

private:
    bool setRaw(std::string_view name, ScalarType type, const uint32_t* values, size_t count, uint32_t element);

    const Package* pkg_;
    const BlockRec* block_;
    Target target_;
    std::vector<std::byte> data_;
    std::string error_;
};

}  // namespace sfx

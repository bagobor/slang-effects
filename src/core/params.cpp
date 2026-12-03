#include "sfx/params.h"

#include <cstring>

namespace sfx {

ParamWriter::ParamWriter(const Package& pkg, const BlockRec& block)
    : pkg_(&pkg), block_(&block), data_(block.size) {}

const FieldRec* ParamWriter::field(std::string_view name) const {
    for (const auto& f : pkg_->fields(*block_))
        if (pkg_->str(f.name) == name) return &f;
    return nullptr;
}

bool ParamWriter::set(std::string_view name, std::span<const float> v, uint32_t element) {
    static_assert(sizeof(float) == sizeof(uint32_t));
    return setRaw(name, ScalarType::Float32, reinterpret_cast<const uint32_t*>(v.data()), v.size(), element);
}

bool ParamWriter::set(std::string_view name, std::span<const int32_t> v, uint32_t element) {
    return setRaw(name, ScalarType::Int32, reinterpret_cast<const uint32_t*>(v.data()), v.size(), element);
}

bool ParamWriter::set(std::string_view name, std::span<const uint32_t> v, uint32_t element) {
    return setRaw(name, ScalarType::UInt32, v.data(), v.size(), element);
}

bool ParamWriter::setRaw(std::string_view name, ScalarType type, const uint32_t* values, size_t count,
                         uint32_t element) {
    const FieldRec* f = field(name);
    std::string n(name);
    if (!f) {
        error_ = "no field '" + n + "' in block '" + std::string(pkg_->str(block_->name)) + "'";
        return false;
    }
    if (f->scalar != type) {
        error_ = "field '" + n + "' is " + toString(f->scalar) + ", not " + toString(type);
        return false;
    }
    if (count != size_t(f->rows) * f->cols) {
        error_ = "field '" + n + "' takes " + std::to_string(f->rows * f->cols) + " values, got " +
                 std::to_string(count);
        return false;
    }
    uint32_t elements = f->arrayCount ? f->arrayCount : 1;
    if (element >= elements) {
        error_ = "field '" + n + "' has " + std::to_string(elements) + " elements, asked for " +
                 std::to_string(element);
        return false;
    }
    // The package stores the field's total size. A matrix's size covers every
    // row including the last one's padding (float3x3 in a uniform buffer is
    // 3 rows of 16 bytes = 48), so one element's size over its row count is
    // the row stride.
    const uint32_t scalarBytes = 4;
    uint32_t elemSize = f->arrayCount ? f->size - (f->arrayCount - 1) * f->arrayStride : f->size;
    uint32_t rowBytes = f->cols * scalarBytes;
    uint32_t rowStride = f->rows > 1 ? elemSize / f->rows : rowBytes;
    uint32_t base = f->offset + element * f->arrayStride;
    if (rowStride < rowBytes || (f->rows > 1 && elemSize % f->rows != 0) ||
        size_t(base) + size_t(f->rows - 1) * rowStride + rowBytes > data_.size()) {
        error_ = "field '" + n + "' has a layout this writer does not handle";
        return false;
    }
    for (uint32_t r = 0; r < f->rows; ++r)
        std::memcpy(data_.data() + base + r * rowStride, values + r * f->cols, rowBytes);
    return true;
}

}  // namespace sfx

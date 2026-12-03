#pragma once

// What a WGSL resource declaration asks of a WebGPU bind group layout entry,
// parsed from BindingRec::wgslType ("uniform", "sampler", "texture_2d<f32>",
// "texture_storage_2d<rgba8unorm, write>", ...). No WebGPU dependency: the
// sfx::wgpu helper maps it onto webgpu.h, and the tests check it without one.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sfx {

enum class WgslResource : uint32_t {
    UniformBuffer,
    StorageBuffer,          // var<storage, read_write>
    ReadOnlyStorageBuffer,  // var<storage, read> (WGSL's default access)
    Sampler,
    ComparisonSampler,
    Texture,                // sampled, including depth textures
    StorageTexture,
};

enum class WgslDimension : uint32_t { D1, D2, D2Array, Cube, CubeArray, D3 };

// What the declaration says. A float texture's layout entry may still need
// "unfilterable-float" (a depth or 32-bit float texture read without
// filtering); WGSL cannot say so, the application can.
enum class WgslSampleType : uint32_t { Float, Sint, Uint, Depth };

enum class WgslAccess : uint32_t { Read, Write, ReadWrite };

struct WgslType {
    WgslResource resource = WgslResource::UniformBuffer;
    WgslDimension dimension = WgslDimension::D2;  // textures
    WgslSampleType sampleType = WgslSampleType::Float;
    bool multisampled = false;
    std::string format;                            // storage textures: "rgba8unorm"
    WgslAccess access = WgslAccess::Write;         // storage textures
};

// nullopt for a type no bind group layout entry describes.
std::optional<WgslType> parseWgslType(std::string_view type);

}  // namespace sfx

// What tests/render/scene.slang draws, shared by the Vulkan and Metal
// render tests.
#pragma once

#include <cstdint>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace sfx_test {

inline void writePpm(const std::filesystem::path& path, const uint8_t* rgba, uint32_t w, uint32_t h) {
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (uint32_t i = 0; i < w * h; ++i) f.write(reinterpret_cast<const char*>(rgba + i * 4), 3);
}

// ------------------------------------------------------------ the scene

constexpr uint32_t kSize = 64;

// What scene.slang draws, pixel by pixel (see the draws in the test).
inline void expectedPixel(uint32_t x, uint32_t y, uint8_t out[4]) {
    const bool top = y < kSize / 4;
    if (x < kSize / 2) {
        // Red quad over the checker: white top-left and bottom-right.
        bool white = (x < kSize / 4) == (y < kSize / 2);
        out[0] = white ? 255 : 128;
        out[1] = 0;
        out[2] = top ? 64 : 0;
    } else {
        // Green background (right column of the checker), then the blue
        // additive quad, which only passes the depth test here.
        out[0] = 0;
        out[1] = y < kSize / 2 ? 128 : 255;
        out[2] = 128 + (top ? 64 : 0);
    }
    out[3] = 255;
}

struct Vertex {
    float position[2], uv[2], color[3];
};

// Compares a kSize x kSize RGBA8 image with expectedPixel, fills `want`, and
// returns the number of differing pixels (tolerance 2), describing the first.
inline int diffScene(const uint8_t* got, std::vector<uint8_t>& want, std::string& firstBad) {
    want.assign(kSize * kSize * 4, 0);
    int bad = 0;
    for (uint32_t y = 0; y < kSize; ++y)
        for (uint32_t x = 0; x < kSize; ++x) {
            uint8_t* e = &want[(y * kSize + x) * 4];
            expectedPixel(x, y, e);
            const uint8_t* a = got + (y * kSize + x) * 4;
            for (int c = 0; c < 4; ++c)
                if (std::abs(int(a[c]) - int(e[c])) > 2) {
                    if (!bad++)
                        firstBad = "(" + std::to_string(x) + "," + std::to_string(y) + ") got " +
                                   std::to_string(a[0]) + "," + std::to_string(a[1]) + "," + std::to_string(a[2]) +
                                   "," + std::to_string(a[3]) + " want " + std::to_string(e[0]) + "," +
                                   std::to_string(e[1]) + "," + std::to_string(e[2]) + "," + std::to_string(e[3]);
                    break;
                }
        }
    return bad;
}

}  // namespace sfx_test

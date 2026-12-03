// Headless Vulkan tests for sfx_vk: draws tests/render/scene.slang into an
// offscreen image and runs tests/render/fill.slang, with the Khronos
// validation layer on when it is installed. Any validation message fails the
// test.
//
// Without a Vulkan device the tests pass with a message, unless
// SFX_REQUIRE_GPU is set (CI with lavapipe sets it).
#include <doctest/doctest.h>

#include "sfx/params.h"
#include "sfx/vk.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

// ------------------------------------------------------------ device

struct Gpu {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkCommandPool pool = VK_NULL_HANDLE;
    bool validation = false;
    std::string deviceName;
    std::vector<std::string> messages;  // validation output since the last take()

    std::vector<std::string> take() { return std::exchange(messages, {}); }

    ~Gpu() {
        if (device) {
            vkDeviceWaitIdle(device);
            vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (messenger) {
            auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroy) destroy(instance, messenger, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }
};

VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                         VkDebugUtilsMessageTypeFlagsEXT,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        static_cast<Gpu*>(user)->messages.push_back(data->pMessage ? data->pMessage : "?");
    return VK_FALSE;
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

std::unique_ptr<Gpu> createGpu(std::string& why) {
    auto g = std::make_unique<Gpu>();

    uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> exts(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, exts.data());
    vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> layers(n);
    vkEnumerateInstanceLayerProperties(&n, layers.data());

    std::vector<const char*> enabledExts, enabledLayers;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (hasExtension(exts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        enabledExts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        ici.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    bool debugUtils = hasExtension(exts, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (debugUtils) enabledExts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (!std::getenv("SFX_NO_VALIDATION"))
        for (const auto& l : layers)
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0 && debugUtils) {
                enabledLayers.push_back("VK_LAYER_KHRONOS_validation");
                g->validation = true;
            }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "sfx_render_tests";
    app.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT mci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mci.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    mci.pfnUserCallback = onMessage;
    mci.pUserData = g.get();

    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = uint32_t(enabledExts.size());
    ici.ppEnabledExtensionNames = enabledExts.data();
    ici.enabledLayerCount = uint32_t(enabledLayers.size());
    ici.ppEnabledLayerNames = enabledLayers.data();
    if (g->validation) ici.pNext = &mci;  // also reports instance creation
    VkResult r = vkCreateInstance(&ici, nullptr, &g->instance);
    if (r != VK_SUCCESS && g->validation) {
        // A layer whose manifest is listed but whose library does not load
        // fails the whole instance; run without it and say so.
        g->validation = false;
        g->messages.clear();  // the loader's report of the failed layer
        ici.enabledLayerCount = 0;
        ici.pNext = nullptr;
        r = vkCreateInstance(&ici, nullptr, &g->instance);
    }
    if (r != VK_SUCCESS) {
        why = "vkCreateInstance failed: " + std::to_string(r);
        return nullptr;
    }
    if (g->validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(g->instance, "vkCreateDebugUtilsMessengerEXT"));
        if (create) create(g->instance, &mci, nullptr, &g->messenger);
    }

    vkEnumeratePhysicalDevices(g->instance, &n, nullptr);
    std::vector<VkPhysicalDevice> devices(n);
    vkEnumeratePhysicalDevices(g->instance, &n, devices.data());
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(d, &props);
        if (props.apiVersion < VK_API_VERSION_1_3) continue;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, families.data());
        for (uint32_t i = 0; i < n; ++i)
            if ((families[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
                (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
                g->physical = d;
                g->family = i;
                g->deviceName = props.deviceName;
                break;
            }
        if (g->physical) break;
    }
    if (!g->physical) {
        why = "no Vulkan 1.3 device with a graphics+compute queue";
        return nullptr;
    }

    vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> dexts(n);
    vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &n, dexts.data());
    std::vector<const char*> deviceExts;
    if (hasExtension(dexts, "VK_KHR_portability_subset")) deviceExts.push_back("VK_KHR_portability_subset");

    float priority = 1.f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g->family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = VK_TRUE;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &v13;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = uint32_t(deviceExts.size());
    dci.ppEnabledExtensionNames = deviceExts.data();
    if (r = vkCreateDevice(g->physical, &dci, nullptr, &g->device); r != VK_SUCCESS) {
        why = "vkCreateDevice failed: " + std::to_string(r);
        return nullptr;
    }
    vkGetDeviceQueue(g->device, g->family, 0, &g->queue);
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = g->family;
    vkCreateCommandPool(g->device, &pci, nullptr, &g->pool);
    return g;
}

// One device for the whole run; null when there is none.
Gpu* gpu() {
    static std::string why;
    static std::unique_ptr<Gpu> g = createGpu(why);
    if (!g) {
        if (std::getenv("SFX_REQUIRE_GPU")) FAIL("no GPU: " << why);
        MESSAGE("skipped, no Vulkan device: " << why);
    }
    return g.get();
}

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& m : v) s += m + "\n";
    return s;
}

// ------------------------------------------------------------ resources

uint32_t memoryType(Gpu& g, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(g.physical, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    FAIL("no memory type");
    return 0;
}

struct Buffer {
    Gpu* g = nullptr;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;

    Buffer(Gpu& gpu_, VkDeviceSize size_, VkBufferUsageFlags usage, const void* data = nullptr) : g(&gpu_), size(size_) {
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = size;
        ci.usage = usage;
        vkCreateBuffer(g->device, &ci, nullptr, &buffer);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(g->device, buffer, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex =
            memoryType(*g, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        vkAllocateMemory(g->device, &ai, nullptr, &memory);
        vkBindBufferMemory(g->device, buffer, memory, 0);
        vkMapMemory(g->device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
        if (data) std::memcpy(mapped, data, size);
    }
    Buffer(Gpu& gpu_, std::span<const std::byte> bytes, VkBufferUsageFlags usage)
        : Buffer(gpu_, bytes.size(), usage, bytes.data()) {}
    ~Buffer() {
        vkDestroyBuffer(g->device, buffer, nullptr);
        vkFreeMemory(g->device, memory, nullptr);
    }
};

struct Image {
    Gpu* g = nullptr;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;

    Image(Gpu& gpu_, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect)
        : g(&gpu_) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = format;
        ci.extent = {w, h, 1};
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = usage;
        vkCreateImage(g->device, &ci, nullptr, &image);
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(g->device, image, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memoryType(*g, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        vkAllocateMemory(g->device, &ai, nullptr, &memory);
        vkBindImageMemory(g->device, image, memory, 0);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = {aspect, 0, 1, 0, 1};
        vkCreateImageView(g->device, &vi, nullptr, &view);
    }
    ~Image() {
        vkDestroyImageView(g->device, view, nullptr);
        vkDestroyImage(g->device, image, nullptr);
        vkFreeMemory(g->device, memory, nullptr);
    }
};

void barrier(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
             VkPipelineStageFlags srcStage, VkAccessFlags srcAccess, VkPipelineStageFlags dstStage,
             VkAccessFlags dstAccess) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

template <class F>
void submit(Gpu& g, F&& record) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = g.pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(g.device, &ai, &cb);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    record(cb);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    REQUIRE(vkQueueSubmit(g.queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS);
    vkQueueWaitIdle(g.queue);
    vkFreeCommandBuffers(g.device, g.pool, 1, &cb);
}

sfx::Package loadPackage(const char* name) {
    std::string err;
    auto pkg = sfx::Package::load(std::string(SFX_RENDER_PKG_DIR) + "/" + name, &err);
    INFO(err);
    REQUIRE(pkg);
    return std::move(*pkg);
}

void writePpm(const std::filesystem::path& path, const uint8_t* rgba, uint32_t w, uint32_t h) {
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (uint32_t i = 0; i < w * h; ++i) f.write(reinterpret_cast<const char*>(rgba + i * 4), 3);
}

// ------------------------------------------------------------ the scene

constexpr uint32_t kSize = 64;

// What scene.slang draws, pixel by pixel (see the draws in the test).
void expectedPixel(uint32_t x, uint32_t y, uint8_t out[4]) {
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

}  // namespace

TEST_CASE("scene renders as expected under validation") {
    Gpu* g = gpu();
    if (!g) return;
    MESSAGE("device: " << g->deviceName << ", validation " << std::string(g->validation ? "on" : "NOT available"));
    if (std::getenv("SFX_REQUIRE_VALIDATION")) REQUIRE(g->validation);

    sfx::vk::Effect fx(g->device, loadPackage("scene.sfxpkg"));
    const sfx::Package& pkg = fx.package();
    const sfx::PassRec* opaque = fx.pass("scene", "opaque");
    const sfx::PassRec* additive = fx.pass("scene", "additive");
    REQUIRE(opaque);
    REQUIRE(additive);

    const VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM, depthFormat = VK_FORMAT_D32_SFLOAT;
    Image color(*g, kSize, kSize, colorFormat,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    Image depth(*g, kSize, kSize, depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    Image checker(*g, 2, 2, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                  VK_IMAGE_ASPECT_COLOR_BIT);
    const uint8_t texels[16] = {255, 255, 255, 255, 128, 128, 128, 255, 128, 128, 128, 255, 255, 255, 255, 255};
    Buffer texelUpload(*g, sizeof texels, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, texels);
    Buffer readback(*g, kSize * kSize * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler;
    vkCreateSampler(g->device, &sci, nullptr, &sampler);

    // Unit square, two triangles; white vertex color.
    const Vertex quad[6] = {{{0, 0}, {0, 0}, {1, 1, 1}}, {{1, 0}, {1, 0}, {1, 1, 1}}, {{1, 1}, {1, 1}, {1, 1, 1}},
                            {{0, 0}, {0, 0}, {1, 1, 1}}, {{1, 1}, {1, 1}, {1, 1, 1}}, {{0, 1}, {0, 1}, {1, 1, 1}}};
    Buffer vertices(*g, sizeof quad, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, quad);

    // Uniforms, by field name. toClip maps [0,1]^2 to [-1,1]^2; rows as
    // written, so the translation sits in the last column.
    sfx::ParamWriter frame(pkg, *pkg.findBlock("frame"));
    REQUIRE_MESSAGE(frame.set("toClip", {2, 0, 0, -1, 0, 2, 0, -1, 0, 0, 1, 0, 0, 0, 0, 1}), frame.error());
    sfx::ParamWriter material(pkg, *pkg.findBlock("material"));
    REQUIRE_MESSAGE(material.set("tint", {1, 1, 1, 1}), material.error());
    CHECK_FALSE(material.set("tint", {1, 1, 1}));
    CHECK_FALSE(material.set("nope", 1.f));
    Buffer frameUbo(*g, frame.bytes(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    Buffer materialUbo(*g, material.bytes(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);

    // Descriptor sets from the package's set layouts, written by binding name.
    REQUIRE(fx.setLayout(0));
    REQUIRE(fx.setLayout(1));
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
                                    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
                                    {VK_DESCRIPTOR_TYPE_SAMPLER, 1}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 2;
    dpi.poolSizeCount = 3;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(g->device, &dpi, nullptr, &dpool);
    VkDescriptorSetLayout setLayouts[2] = {fx.setLayout(0), fx.setLayout(1)};
    VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dai.descriptorPool = dpool;
    dai.descriptorSetCount = 2;
    dai.pSetLayouts = setLayouts;
    VkDescriptorSet sets[2];
    REQUIRE(vkAllocateDescriptorSets(g->device, &dai, sets) == VK_SUCCESS);

    auto bindingOf = [&](const char* name) {
        const sfx::BindingRec* b = pkg.findBinding(*opaque, name);
        REQUIRE_MESSAGE(b, name);
        return b;
    };
    VkDescriptorBufferInfo frameInfo{frameUbo.buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo materialInfo{materialUbo.buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo checkerInfo{VK_NULL_HANDLE, checker.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo samplerInfo{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    std::vector<VkWriteDescriptorSet> writes;
    auto write = [&](const char* name, const VkDescriptorBufferInfo* bi, const VkDescriptorImageInfo* ii) {
        const sfx::BindingRec* b = bindingOf(name);
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = sets[b->set];
        w.dstBinding = b->binding;
        w.descriptorCount = 1;
        w.descriptorType = sfx::vk::descriptorType(b->kind);
        w.pBufferInfo = bi;
        w.pImageInfo = ii;
        writes.push_back(w);
    };
    write("frame", &frameInfo, nullptr);
    write("material", &materialInfo, nullptr);
    write("material.checker", nullptr, &checkerInfo);
    write("material.pointSampler", nullptr, &samplerInfo);
    vkUpdateDescriptorSets(g->device, uint32_t(writes.size()), writes.data(), 0, nullptr);

    // Pipelines. The application's vertex table names attributes by semantic.
    const sfx::vk::VertexBinding vb[] = {{sizeof(Vertex)}};
    const sfx::vk::VertexAttribute va[] = {{"POSITION", 0, 0, offsetof(Vertex, position)},
                                           {"TEXCOORD", 0, 0, offsetof(Vertex, uv)},
                                           {"color", 0, 0, offsetof(Vertex, color)},
                                           {"NORMAL", 0, 0, 0}};  // unused by the passes: ignored
    sfx::vk::PipelineDesc desc;
    desc.colorFormats = std::span(&colorFormat, 1);
    desc.depthFormat = depthFormat;
    desc.vertexBindings = vb;
    desc.vertexAttributes = va;
    VkPipeline opaquePipe = fx.graphicsPipeline(*opaque, desc);
    REQUIRE_MESSAGE(opaquePipe, fx.error());
    VkPipeline additivePipe = fx.graphicsPipeline(*additive, desc);
    REQUIRE_MESSAGE(additivePipe, fx.error());
    sfx::StateOverride noDepth;
    noDepth.depthTest = false;
    sfx::vk::PipelineDesc overlayDesc = desc;
    overlayDesc.override = &noDepth;
    VkPipeline overlayPipe = fx.graphicsPipeline(*additive, overlayDesc);
    REQUIRE_MESSAGE(overlayPipe, fx.error());
    CHECK(overlayPipe != additivePipe);
    CHECK(fx.graphicsPipeline(*additive, desc) == additivePipe);  // cached

    const sfx::vk::PassLayout* layout = fx.layout(*opaque);
    REQUIRE(layout);
    REQUIRE(layout->pushBlock);
    CHECK(fx.layout(*additive)->pipelineLayout != VK_NULL_HANDLE);

    struct DrawCall {
        VkPipeline pipe;
        float rect[4], color[4], depth;
    };
    const DrawCall draws[] = {
        {opaquePipe, {0, 0, 0.5f, 1}, {1, 0, 0, 1}, 0.5f},        // red, left half, near
        {opaquePipe, {0, 0, 1, 1}, {0, 1, 0, 1}, 0.7f},           // green, everywhere, far
        {additivePipe, {0, 0, 1, 1}, {0, 0, 0.5f, 1}, 0.6f},      // + blue where depth is far
        {overlayPipe, {0, 0, 1, 0.25f}, {0, 0, 0.25f, 1}, 0.9f},  // + blue, top quarter, no depth test
    };
    std::vector<std::vector<std::byte>> pushes;
    for (const auto& d : draws) {
        sfx::ParamWriter w(pkg, *layout->pushBlock);
        REQUIRE(w.set("rect", std::span<const float>(d.rect)));
        REQUIRE(w.set("color", std::span<const float>(d.color)));
        REQUIRE(w.set("depth", d.depth));
        pushes.emplace_back(w.bytes().begin(), w.bytes().end());
    }

    submit(*g, [&](VkCommandBuffer cb) {
        // Upload the checker.
        barrier(cb, checker.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {2, 2, 1};
        vkCmdCopyBufferToImage(cb, texelUpload.buffer, checker.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier(cb, checker.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        barrier(cb, color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        barrier(cb, depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);

        VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ca.imageView = color.view;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ca.clearValue.color = {{0, 0, 0, 1}};
        VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        da.imageView = depth.view;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        da.clearValue.depthStencil = {1.f, 0};
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {kSize, kSize}};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        ri.pDepthAttachment = &da;
        vkCmdBeginRendering(cb, &ri);

        VkViewport viewport{0, 0, float(kSize), float(kSize), 0, 1};
        VkRect2D scissor{{0, 0}, {kSize, kSize}};
        vkCmdSetViewport(cb, 0, 1, &viewport);
        vkCmdSetScissor(cb, 0, 1, &scissor);
        VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &vertices.buffer, &zero);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout->pipelineLayout, 0, 2, sets, 0, nullptr);
        for (size_t i = 0; i < std::size(draws); ++i) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, draws[i].pipe);
            vkCmdPushConstants(cb, layout->pipelineLayout, layout->pushStages, 0, layout->pushSize, pushes[i].data());
            vkCmdDraw(cb, 6, 1, 0, 0);
        }
        vkCmdEndRendering(cb);

        barrier(cb, color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferImageCopy back{};
        back.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        back.imageExtent = {kSize, kSize, 1};
        vkCmdCopyImageToBuffer(cb, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &back);
    });

    const auto* got = static_cast<const uint8_t*>(readback.mapped);
    std::vector<uint8_t> want(kSize * kSize * 4);
    int bad = 0;
    std::string firstBad;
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
    writePpm("render_scene.ppm", got, kSize, kSize);
    writePpm("render_scene_expected.ppm", want.data(), kSize, kSize);
    INFO("wrote render_scene.ppm and render_scene_expected.ppm in " << std::filesystem::current_path().string());
    CHECK_MESSAGE(bad == 0, bad << " pixels differ; first " << firstBad);

    vkDestroyDescriptorPool(g->device, dpool, nullptr);
    vkDestroySampler(g->device, sampler, nullptr);
    auto msgs = g->take();
    CHECK_MESSAGE(msgs.empty(), joined(msgs));
}

TEST_CASE("compute pass fills a buffer") {
    Gpu* g = gpu();
    if (!g) return;
    sfx::vk::Effect fx(g->device, loadPackage("fill.sfxpkg"));
    const sfx::PassRec* pass = fx.pass("fill");
    REQUIRE(pass);
    CHECK(pass->threadGroup[0] == 64);
    CHECK_FALSE(fx.graphicsPipeline(*pass, {}));  // not a graphics pass
    VkPipeline pipe = fx.computePipeline(*pass);
    REQUIRE_MESSAGE(pipe, fx.error());
    CHECK(fx.computePipeline(*pass) == pipe);
    const sfx::vk::PassLayout* layout = fx.layout(*pass);
    REQUIRE(layout);

    Buffer values(*g, 64 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(values.mapped, 0xFF, 64 * 4);
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 1;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &size;
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(g->device, &dpi, nullptr, &dpool);
    VkDescriptorSetLayout sl = fx.setLayout(0);
    VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dai.descriptorPool = dpool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &sl;
    VkDescriptorSet set;
    REQUIRE(vkAllocateDescriptorSets(g->device, &dai, &set) == VK_SUCCESS);
    const sfx::BindingRec* b = fx.package().findBinding(*pass, "fill.values");
    REQUIRE(b);
    VkDescriptorBufferInfo bi{values.buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = b->binding;
    w.descriptorCount = 1;
    w.descriptorType = sfx::vk::descriptorType(b->kind);
    w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(g->device, 1, &w, 0, nullptr);

    sfx::ParamWriter push(fx.package(), *layout->pushBlock);
    REQUIRE(push.set("add", 7u));
    submit(*g, [&](VkCommandBuffer cb) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout->pipelineLayout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cb, layout->pipelineLayout, layout->pushStages, 0, layout->pushSize, push.bytes().data());
        vkCmdDispatch(cb, 1, 1, 1);
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
                             nullptr, 0, nullptr);
    });
    const auto* v = static_cast<const uint32_t*>(values.mapped);
    int wrong = 0;
    for (uint32_t i = 0; i < 64; ++i) wrong += v[i] != i * i + 7;
    CHECK(wrong == 0);

    vkDestroyDescriptorPool(g->device, dpool, nullptr);
    auto msgs = g->take();
    CHECK_MESSAGE(msgs.empty(), joined(msgs));
}

TEST_CASE("pipeline errors name what is missing") {
    Gpu* g = gpu();
    if (!g) return;
    sfx::vk::Effect fx(g->device, loadPackage("scene.sfxpkg"));
    const sfx::PassRec* opaque = fx.pass("scene", "opaque");
    REQUIRE(opaque);
    const VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
    const sfx::vk::VertexBinding vb[] = {{sizeof(Vertex)}};
    const sfx::vk::VertexAttribute va[] = {{"POSITION", 0, 0, 0}, {"TEXCOORD", 0, 0, 8}};
    sfx::vk::PipelineDesc desc;
    desc.vertexBindings = vb;
    desc.vertexAttributes = va;

    CHECK_FALSE(fx.graphicsPipeline(*opaque, desc));  // no color format
    CHECK(fx.error().find("color targets") != std::string::npos);

    desc.colorFormats = std::span(&colorFormat, 1);
    CHECK_FALSE(fx.graphicsPipeline(*opaque, desc));  // COLOR not provided
    CHECK(fx.error().find("COLOR") != std::string::npos);

    // A classic render pass instead of dynamic rendering.
    VkAttachmentDescription att{};
    att.format = colorFormat;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sub;
    VkRenderPass rp;
    REQUIRE(vkCreateRenderPass(g->device, &rpi, nullptr, &rp) == VK_SUCCESS);
    const sfx::vk::VertexAttribute all[] = {{"POSITION", 0, 0, 0}, {"TEXCOORD", 0, 0, 8}, {"COLOR", 0, 0, 16}};
    desc.vertexAttributes = all;
    desc.renderPass = rp;
    CHECK_MESSAGE(fx.graphicsPipeline(*opaque, desc), fx.error());
    vkDestroyRenderPass(g->device, rp, nullptr);  // pipelines don't keep it

    auto msgs = g->take();
    CHECK_MESSAGE(msgs.empty(), joined(msgs));
}

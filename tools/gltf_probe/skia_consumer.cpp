#include "skia_consumer.hpp"
#include "material_verify.hpp"
#ifdef VECTO_PROBE_REAL_PAINT
#include "vecto_paint.hpp"
#endif
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/core/SkShader.h"
#include "include/core/SkData.h"
#include <cstdlib>
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkDirectContext.h"
#include "include/gpu/vk/VulkanBackendContext.h"
// Same pinned allocator entry point already used by linux_output_context.cpp.
#include "src/gpu/GpuTypesPriv.h"
#include "src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h"
#include <array>
#include <cstdio>
#include <vector>
#include <cmath>
#include <algorithm>
#include <fstream>

namespace vecto::gltf_probe {
struct SkiaConsumer::State {
    sk_sp<GrDirectContext> context;
    sk_sp<SkColorSpace> working_space;
    GrBackendTexture texture;
    sk_sp<SkImage> source;
    sk_sp<SkSurface> surface;
    VkExtent2D extent;
    sk_sp<SkShader> paint_shader;
#ifdef VECTO_PROBE_REAL_PAINT
    std::unique_ptr<VectoPaint> paint;
#endif
};
SkiaConsumer::SkiaConsumer(VkInstance instance, VkPhysicalDevice physical, VkDevice device,
        VkQueue queue, uint32_t family, const Image& image, VkExtent2D extent)
    : state_(std::make_unique<State>()) {
    auto& s = *state_; s.extent = extent;
    // Match skia_working_color.hpp: Vecto owns conversion; working F16 is untagged.
    s.working_space=std::getenv("VECTO_GLTF_PROBE_VECTO_PAINT") ? nullptr : SkColorSpace::MakeSRGBLinear();
    skgpu::VulkanBackendContext backend;
    backend.fInstance = instance; backend.fPhysicalDevice = physical; backend.fDevice = device;
    backend.fQueue = queue; backend.fGraphicsQueueIndex = family;
    backend.fMaxAPIVersion = VK_API_VERSION_1_1;
    // Advertise no optional features/extensions: this probe only needs core Vulkan 1.1.
    backend.fGetProc = [](const char* name, VkInstance inst, VkDevice dev) {
        return dev ? bluevk::vkGetDeviceProcAddr(dev, name) : bluevk::vkGetInstanceProcAddr(inst, name);
    };
    backend.fMemoryAllocator = skgpu::VulkanMemoryAllocators::Make(backend, skgpu::ThreadSafe::kNo);
    require(bool(backend.fMemoryAllocator), "Skia allocator unavailable");
    s.context = GrDirectContexts::MakeVulkan(backend);
    require(bool(s.context), "Skia Vulkan context unavailable");
    s.context->setResourceCacheLimit(16 * 1024 * 1024);
    GrVkImageInfo info;
    info.fImage = image.image; info.fAlloc.fMemory = image.memory; info.fAlloc.fSize = image.bytes;
    info.fImageTiling = VK_IMAGE_TILING_OPTIMAL; info.fImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    info.fFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    info.fImageUsageFlags = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    info.fLevelCount = 1; info.fCurrentQueueFamily = family;
    s.texture = GrBackendTextures::MakeVk(int(extent.width), int(extent.height), info);
    s.source = SkImages::BorrowTextureFrom(s.context.get(), s.texture, kTopLeft_GrSurfaceOrigin,
        kRGBA_F16_SkColorType, kPremul_SkAlphaType, s.working_space);
    require(bool(s.source), "Skia could not borrow retained F16 image");
    s.surface = SkSurfaces::RenderTarget(s.context.get(), skgpu::Budgeted::kYes,
        SkImageInfo::Make(int(extent.width), int(extent.height), kRGBA_F16_SkColorType,
            kPremul_SkAlphaType, s.working_space));
    require(bool(s.surface), "Skia F16 composition surface unavailable");
#ifdef VECTO_PROBE_REAL_PAINT
    if (std::getenv("VECTO_GLTF_PROBE_VECTO_PAINT"))
        s.paint=std::make_unique<VectoPaint>(std::getenv("VECTO_GLTF_PROBE_SCENE") != nullptr);
#else
    require(!std::getenv("VECTO_GLTF_PROBE_VECTO_PAINT"), "Build with VECTO_PROBE_REAL_PAINT for real paint mode");
#endif
    // Keep the solid-paint failure reproducible; an F16 paint stamp isolates boundary precision.
    if (!std::getenv("VECTO_GLTF_PROBE_SOLID_PAINT")) {
        // A static one-pixel F16 paint stamp is uploaded once, never read back per frame.
        const std::array<uint16_t, 4> color{0, 0x3400, 0x3800, 0x3800};
        auto stamp = SkImages::RasterFromData(SkImageInfo::Make(1, 1, kRGBA_F16_SkColorType,
            kPremul_SkAlphaType, SkColorSpace::MakeSRGBLinear()),
            SkData::MakeWithCopy(color.data(), sizeof(color)), sizeof(color));
        require(bool(stamp), "Diagnostic F16 paint stamp unavailable");
        s.paint_shader = stamp->makeShader(SkSamplingOptions());
        require(bool(s.paint_shader), "Diagnostic F16 paint shader creation failed");
    }
}
SkiaConsumer::~SkiaConsumer() = default;
void SkiaConsumer::draw() {
    auto& s = *state_;
    auto* canvas = s.surface->getCanvas();
    SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
    canvas->drawImage(s.source, 0, 0, SkSamplingOptions(), &copy);
#ifdef VECTO_PROBE_REAL_PAINT
    if (s.paint) {
        s.paint->draw(*canvas,s.context.get(),s.extent.width);
        s.context->flush();
        require(s.context->submit(GrSyncCpu::kNo), "Vecto paint submission failed");
        return;
    }
#endif
    SkPaint paint;
    if (s.paint_shader) paint.setShader(s.paint_shader);
    else paint.setShader(SkShaders::Color({0, 0.5f, 1, 0.5f}, SkColorSpace::MakeSRGBLinear()));
    if (std::getenv("VECTO_GLTF_PROBE_SCENE")) {
        paint.setStrokeWidth(6); paint.setStyle(SkPaint::kStroke_Style);
        canvas->drawCircle(float(s.extent.width)*.5f, float(s.extent.height)*.42f,
            float(s.extent.width)*.18f, paint);
    } else canvas->drawRect(SkRect::MakeWH(float(s.extent.width / 2), float(s.extent.height)), paint);
    s.context->flush();
    require(s.context->submit(GrSyncCpu::kNo), "Skia asynchronous composition submit failed");
}
void SkiaConsumer::verify_cached_paint() {
#ifdef VECTO_PROBE_REAL_PAINT
    auto& s=*state_;
    require(bool(s.paint), "Cached paint gate requires Vecto paint mode");
    const auto before=capture();
    s.paint->edit();
    draw();
    const auto edited=capture();
    require(before!=edited, "Published Vecto paint revision had no visible effect");
    for (int i=0;i<120;++i) draw();
    require(edited==capture(), "Cached-reference painting accumulated or changed pixels");
    s.paint->verify_cache();
    std::printf("Cached Vecto paint verified: one tile edit plus 120 redraws, retained source unchanged\n");
#else
    require(false, "Cached paint gate requires production paint build");
#endif
}
std::vector<uint16_t> SkiaConsumer::capture() {
    auto& s = *state_;
    std::vector<uint16_t> pixels(size_t(s.extent.width) * s.extent.height * 4);
    const auto info = SkImageInfo::Make(int(s.extent.width), int(s.extent.height),
        kRGBA_F16_SkColorType, kPremul_SkAlphaType, s.working_space);
    require(s.surface->readPixels(info, pixels.data(), size_t(s.extent.width) * 8, 0, 0),
        "Offline Skia diagnostic read failed");
    return pixels;
}
void SkiaConsumer::verify() {
    auto& s=*state_;
    const auto pixels=capture();
#ifdef VECTO_PROBE_REAL_PAINT
    if (s.paint) s.paint->verify_cache();
#endif
    if (std::getenv("VECTO_GLTF_PROBE_SCENE")) {
        // Exercise actual Ganesh source-over, independently of the painted preview.
        const auto info=SkImageInfo::Make(int(s.extent.width),int(s.extent.height),
            kRGBA_F16_SkColorType,kPremul_SkAlphaType,s.working_space);
        auto composite=SkSurfaces::RenderTarget(s.context.get(),skgpu::Budgeted::kYes,info);
        require(bool(composite),"Material composition surface failed");
        std::vector<uint16_t> composed(pixels.size());
        for (const float background:{0.f,1.f}) {
            composite->getCanvas()->clear(SkColor4f{background,background,background,1});
            composite->getCanvas()->drawImage(s.source,0,0);
            require(composite->readPixels(info,composed.data(),size_t(s.extent.width)*8,0,0),
                "Material composition readback failed");
            verify_material_pixels(composed,background);
        }
        auto half=[](uint16_t bits) {
            const int exponent=(bits>>10)&31, fraction=bits&1023;
            const float magnitude=exponent ? std::ldexp(1.f+float(fraction)/1024,exponent-15)
                : std::ldexp(float(fraction),-24);
            return bits&0x8000 ? -magnitude : magnitude;
        };
        const std::string path="out/gltf-probe/scene/composited-"+std::to_string(s.extent.width)+".ppm";
        std::ofstream out(path,std::ios::binary);
        out << "P6\n" << s.extent.width << " " << s.extent.height << "\n255\n";
        for (size_t i=0;i<pixels.size();i+=4) for (size_t c=0;c<3;++c) {
            const float linear=half(pixels[i+c]);
            require(std::isfinite(linear) && linear>=0, "Invalid scene output component");
            const float display=std::pow(linear/(1+linear),1.f/2.2f);
            const auto byte=static_cast<unsigned char>(std::clamp(display*255,0.f,255.f));
            out.put(static_cast<char>(byte));
        }
        require(bool(out), "Cannot write offline scene preview");
        std::printf("Offline scene composition captured: %s\n",path.c_str());
        return;
    }
    const std::array<uint16_t, 4> source{0x4000, 0x3400, 0x3000, 0x3800};
    const std::array<uint16_t, 4> painted{0x3c00, 0x3600, 0x3880, 0x3a00};
    for (uint32_t y = 0; y < s.extent.height; ++y) for (uint32_t x = 0; x < s.extent.width; ++x) {
        const auto& expected = x < s.extent.width / 2 ? painted : source;
        for (size_t c = 0; c < 4; ++c) {
            const auto actual = pixels[(size_t(y) * s.extent.width + x) * 4 + c];
            if (actual != expected[c]) {
                std::fprintf(stderr, "Skia mismatch x=%u y=%u channel=%zu: %04x != %04x\n", x, y, c, actual, expected[c]);
                require(false, "Skia linear F16 source-over mismatch");
            }
        }
    }
    std::printf("Offline Skia linear F16 composition verified: %ux%u\n", s.extent.width, s.extent.height);
}
}

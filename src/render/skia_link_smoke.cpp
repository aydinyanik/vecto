#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#ifdef SK_DIRECT3D
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#else
#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/ganesh/vk/GrVkDirectContext.h"
#endif

#include <array>
#include <cstdint>

int main() {
    const SkImageInfo info = SkImageInfo::MakeN32Premul(8, 8);
    const sk_sp<SkSurface> surface = SkSurfaces::Raster(info);
    if (!surface) {
        return 1;
    }

    SkPaint paint;
    paint.setColor(SK_ColorBLUE);
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    surface->getCanvas()->drawRect(SkRect::MakeWH(8.0F, 8.0F), paint);

    std::array<std::uint32_t, 64> pixels{};
    if (!surface->makeImageSnapshot()->readPixels(info, pixels.data(), info.minRowBytes(), 0, 0)) {
        return 2;
    }

#ifdef SK_DIRECT3D
    using MakeD3D = sk_sp<GrDirectContext> (*)(const GrD3DBackendContext&);
    MakeD3D volatile direct3d_entry =
        static_cast<MakeD3D>(&GrDirectContexts::MakeD3D);
    if (direct3d_entry == nullptr) {
        return 3;
    }
#else
    using MakeVulkan = sk_sp<GrDirectContext> (*)(const skgpu::VulkanBackendContext&);
    MakeVulkan volatile vulkan_entry = static_cast<MakeVulkan>(&GrDirectContexts::MakeVulkan);
    if (vulkan_entry == nullptr) return 3;
#endif

    return pixels.front() == static_cast<std::uint32_t>(SK_ColorBLUE) ? 0 : 4;
}

#include "material_verify.hpp"
#include "gpu_resources.hpp"
#include <array>
#include <cmath>
#include <cstdio>

namespace vecto::gltf_probe {
namespace {
float half(uint16_t bits) {
    const int exponent=(bits>>10)&31, fraction=bits&1023;
    const float magnitude=exponent ? std::ldexp(1.f+float(fraction)/1024,exponent-15)
        : std::ldexp(float(fraction),-24);
    return bits&0x8000 ? -magnitude : magnitude;
}
}
void verify_material_pixels(std::span<const uint16_t> pixels, float background) {
    // Source RGB bytes are sRGB; alpha is linear. Vulkan's SRGB8_A8 sampling decodes
    // before shading. Emissive exposureWeight=0 makes these known linear values.
    const float gray=std::pow((128.f/255.f+.055f)/1.055f,2.4f);
    const std::array<float,3> emission{9.83712f,.57194f,1.54423f};
    std::array<unsigned,3> matches{};
    unsigned forbidden_mask_texels=0;
    for (size_t i=0;i<pixels.size();i+=4) {
        // The orange texels have alpha zero. In MASK mode they must be discarded;
        // a mistaken opaque material would produce this unique twice-bright RGB.
        if (background<0 && std::abs(half(pixels[i])-emission[0]*2.f)<.04f
            && std::abs(half(pixels[i+3])-1.f)<.0005f) ++forbidden_mask_texels;
        for (size_t patch=0;patch<3;++patch) {
            const float alpha=patch==2 ? .37f : 1.f;
            bool match=true;
            for (size_t channel=0;channel<3;++channel) {
                const float expected=emission[channel]*gray*float(patch+1)*alpha
                    +(background<0 ? 0 : background*(1-alpha));
                // 0.15% relative + 0.00025 absolute: sRGB sampler approximation,
                // shader FP16 and final F16 rounding. Smaller than RGBA8 error on
                // the low green patch; HDR red additionally rejects clamping.
                match &= std::abs(half(pixels[i+channel])-expected)<=.0015f*expected+.00025f;
            }
            match &= std::abs(half(pixels[i+3])-(background<0 ? alpha : 1.f))<.0005f;
            if (match) ++matches[patch];
        }
    }
    std::printf("Material numeric patches background=%.0f opaque=%u mask=%u blend=%u\n",
        double(background),matches[0],matches[1],matches[2]);
    require(forbidden_mask_texels==0,"MASK texture alpha was not discarded");
    require(matches[0]>4 && matches[1]>4 && matches[2]>4,
        "Linear textured HDR/mask/blend material patches not preserved");
}
}

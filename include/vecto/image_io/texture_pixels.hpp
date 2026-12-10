#pragma once
#include "vecto/image_io/image_io.hpp"
#include <array>
#include <functional>
namespace vecto::image_io {
struct TextureInfo final { std::uint32_t width{},height{}; };
struct TexturePixels final {
  TextureInfo size;
  // Straight normalized encoded components; no ICC, orientation, gamma or alpha
  // conversion. Color/data meaning is assigned by the material's texture role.
  std::vector<std::array<float,4>> rgba;
};
// PNG/JPEG only. Inspect immutable bytes first and reserve width*height*16 plus
// two width*16 scanlines in the caller's shared ledger before decode_texture.
[[nodiscard]] TextureInfo inspect_texture(std::span<const std::uint8_t>,Limits={},std::stop_token={});
// Document images in color slots honor their ICC/input-space and alpha interpretation.
// Returns straight linear-sRGB; data slots continue to use decode_texture unchanged.
[[nodiscard]] TexturePixels decode_color_texture(std::span<const std::uint8_t>,InputSpace,InputAlpha);
// Row callback retains no decoded image; caller reserves two width*16 scanlines.
void decode_texture_rows(std::span<const std::uint8_t>,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>&,Limits={},std::stop_token={});
[[nodiscard]] TexturePixels decode_texture(std::span<const std::uint8_t>,Limits={},std::stop_token={});
}

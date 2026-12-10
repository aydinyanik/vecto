#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class ImageFieldChannel : std::uint8_t { red, green, blue, alpha, hue, saturation, luma, value };
[[nodiscard]] std::string_view image_field_channel_name(ImageFieldChannel) noexcept;
[[nodiscard]] std::optional<ImageFieldChannel> parse_image_field_channel(std::string_view) noexcept;
[[nodiscard]] inline double image_channel_value(ImageFieldChannel source,double r,double g,double b,double a) noexcept {
  using std::min; using std::max; using std::floor;
  const int channel=static_cast<int>(source);
#define CHANNEL_REAL double
#define VECTO_IMAGE_CHANNEL_MATH(...) __VA_ARGS__
#include "image_channel_math.inc"
#undef VECTO_IMAGE_CHANNEL_MATH
#undef CHANNEL_REAL
}
} // namespace vecto::core

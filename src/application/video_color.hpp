#pragma once
#include "vecto/color/rgb_space.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace vecto::application {
// Decoded video encoding, independent of FFmpeg and the renderer. sRGB transfer
// keeps the established BT.709 interpretation (the sRGB curve, not BT.1886).
enum class VideoTransfer : std::uint8_t { srgb, pq, hlg };
struct VideoColor final {
  float kr{.2126F}, kb{.0722F};  // Y'CbCr matrix luma weights
  VideoTransfer transfer{VideoTransfer::srgb};
  bool bt2020{}, full_range{};   // BT.2020 primaries; JPEG/full code range
  unsigned bit_depth{8};
  // Linearized and gamut-converted by Vecto itself instead of the sRGB OCIO input.
  [[nodiscard]] bool hdr() const noexcept { return transfer != VideoTransfer::srgb || bt2020; }
  [[nodiscard]] std::string interpretation() const {
    if (transfer == VideoTransfer::pq) return "Video · BT.2100 PQ";
    if (transfer == VideoTransfer::hlg) return "Video · BT.2100 HLG";
    if (bt2020) return "Video · BT.2020";
    return kr == .299F ? "Video · sRGB / BT.601" : "Video · sRGB / BT.709";
  }
};
// Linear light relative to SDR reference white (BT.2408: 203 cd/m² = 1.0), so
// HDR highlights stay above 1 in the floating-point working space.
inline constexpr float video_reference_white = 203.F;
[[nodiscard]] inline float video_pq_linear(float encoded) noexcept {
  constexpr float m1 = .1593017578125F, m2 = 78.84375F, c1 = .8359375F, c2 = 18.8515625F, c3 = 18.6875F;
  const float p = std::pow(std::clamp(encoded, 0.F, 1.F), 1.F / m2);
  return std::pow(std::max(p - c1, 0.F) / (c2 - c3 * p), 1.F / m1) * (10000.F / video_reference_white);
}
// HLG inverse OETF (scene light 0..1); the OOTF needs the pixel's luminance.
[[nodiscard]] inline float video_hlg_scene(float encoded) noexcept {
  constexpr float a = .17883277F, b = .28466892F, c = .55991073F;
  encoded = std::clamp(encoded, 0.F, 1.F);
  return encoded <= .5F ? encoded * encoded / 3.F : (std::exp((encoded - c) / a) + b) / 12.F;
}
[[nodiscard]] inline float video_srgb_linear(float encoded) noexcept {
  encoded = std::clamp(encoded, 0.F, 1.F);
  return encoded <= .04045F ? encoded / 12.92F : std::pow((encoded + .055F) / 1.055F, 2.4F);
}
// HLG OOTF for a 1000 cd/m² nominal peak (system gamma 1.2), relative to 203 cd/m².
[[nodiscard]] inline float video_hlg_gain(const VideoColor& color, const std::array<float, 3>& scene) noexcept {
  const float luminance = color.kr * scene[0] + (1.F - color.kr - color.kb) * scene[1] + color.kb * scene[2];
  return 1000.F * std::pow(std::max(luminance, 0.F), .2F) / video_reference_white;
}
[[nodiscard]] inline color::RgbMatrix video_gamut(const VideoColor& color) noexcept {
  return color.bt2020 ? color::rgb_transform(color::LinearRgbSpace::rec2020, color::LinearRgbSpace::rec709)
                      : color::kIdentityRgbMatrix;
}
} // namespace vecto::application

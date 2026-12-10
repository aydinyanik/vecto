#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace vecto::core {
// How pixels are resampled off their own grid (Paint Layers, Transform FX).
// Nearest keeps pixel art hard.
enum class PaintResampling : std::uint8_t { nearest, bilinear, bicubic, catmull_rom, lanczos };
inline constexpr std::array<std::pair<PaintResampling, std::string_view>, 5> kPaintResamplingNames{{
    {PaintResampling::nearest, "nearest"}, {PaintResampling::bilinear, "bilinear"},
    {PaintResampling::bicubic, "bicubic"}, {PaintResampling::catmull_rom, "catmull-rom"},
    {PaintResampling::lanczos, "lanczos"}}};
constexpr std::string_view paint_resampling_name(PaintResampling value) {
  for (const auto& [mode, name] : kPaintResamplingNames) if (mode == value) return name;
  return {};
}
constexpr std::optional<PaintResampling> parse_paint_resampling(std::string_view value) {
  for (const auto& [mode, name] : kPaintResamplingNames) if (name == value) return mode;
  return {};
}
} // namespace vecto::core

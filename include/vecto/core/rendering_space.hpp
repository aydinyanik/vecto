#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Document conversion setting, not a sampled/animatable property or a view.
enum class RenderingSpace : std::uint8_t { acescg, linear_rec2020 };
[[nodiscard]] constexpr std::string_view rendering_space_name(RenderingSpace space) noexcept {
  switch (space) {
    case RenderingSpace::acescg: return "acescg";
    case RenderingSpace::linear_rec2020: return "linear-rec2020";
  }
  return {};
}
[[nodiscard]] constexpr std::optional<RenderingSpace> parse_rendering_space(std::string_view name) noexcept {
  for (auto space : {RenderingSpace::acescg, RenderingSpace::linear_rec2020})
    if (name == rendering_space_name(space)) return space;
  return std::nullopt;
}
} // namespace vecto::core

#include "vecto/core/document_view_settings.hpp"

#include <initializer_list>

namespace vecto::core {

std::string_view transparency_background_name(TransparencyBackground value) noexcept {
  switch (value) {
    case TransparencyBackground::checkerboard_light: return "checkerboard_light";
    case TransparencyBackground::checkerboard_dark: return "checkerboard_dark";
    case TransparencyBackground::white: return "white";
    case TransparencyBackground::black: return "black";
  }
  return {};
}

std::optional<TransparencyBackground> parse_transparency_background(std::string_view name) noexcept {
  for (const auto value : {TransparencyBackground::checkerboard_light,
                          TransparencyBackground::checkerboard_dark,
                          TransparencyBackground::white, TransparencyBackground::black}) {
    if (name == transparency_background_name(value)) return value;
  }
  return std::nullopt;
}

}  // namespace vecto::core

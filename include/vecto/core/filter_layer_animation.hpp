#pragma once
#include "vecto/core/document_intents.hpp"
#include <optional>
#include <string_view>

namespace vecto::core {
inline std::string_view filter_layer_application_name(FilterLayerMode mode) noexcept {
  switch (mode) {
    case FilterLayerMode::combined: return "combined";
    case FilterLayerMode::per_object: return "per-object";
  }
  return {};
}
inline std::optional<FilterLayerMode> parse_filter_layer_application(std::string_view value) noexcept {
  if (value == "combined") return FilterLayerMode::combined;
  if (value == "per-object") return FilterLayerMode::per_object;
  return std::nullopt;
}
} // namespace vecto::core

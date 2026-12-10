#include "vecto/core/nan_cleanup_effect.hpp"

namespace vecto::core {
std::string_view nan_cleanup_method_name(NanCleanupMethod value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < nan_cleanup_method_names.size() ? nan_cleanup_method_names[index] : "";
}

std::optional<NanCleanupMethod> parse_nan_cleanup_method(std::string_view value) noexcept {
  for (std::size_t i = 0; i < nan_cleanup_method_names.size(); ++i) {
    if (nan_cleanup_method_names[i] == value) return NanCleanupMethod(i);
  }
  return std::nullopt;
}

void apply_nan_cleanup_patch(NanCleanupSettings& settings, const NanCleanupPatch& patch) {
  if (patch.method) settings.method = *patch.method;
  if (patch.color) settings.color = *patch.color;
  if (patch.highlight) settings.highlight = *patch.highlight;
}

bool valid_nan_cleanup(const NanCleanupSettings& settings) noexcept {
  return !nan_cleanup_method_name(settings.method).empty() && valid_color(settings.color);
}
} // namespace vecto::core

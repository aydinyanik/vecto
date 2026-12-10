#include "vecto/core/kuwahara.hpp"
#include <cmath>

namespace vecto::core {
std::string_view kuwahara_mode_name(KuwaharaMode mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < kuwahara_mode_names.size() ? kuwahara_mode_names[index] : "";
}
std::optional<KuwaharaMode> parse_kuwahara_mode(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kuwahara_mode_names.size(); ++i)
    if (kuwahara_mode_names[i] == name) return static_cast<KuwaharaMode>(i);
  return std::nullopt;
}
bool kuwahara_parameter_applies(KuwaharaMode mode, std::string_view property) noexcept {
  return mode != KuwaharaMode::classic || property == "kuwahara.radius";
}
void apply_kuwahara_patch(KuwaharaSettings& value, const KuwaharaPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  for (const auto& field : kKuwaharaParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_kuwahara(const KuwaharaSettings& value) noexcept {
  if (kuwahara_mode_name(value.mode).empty()) return false;
  for (const auto& field : kKuwaharaParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core

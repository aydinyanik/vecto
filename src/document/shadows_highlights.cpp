#include "vecto/core/shadows_highlights.hpp"
#include <cmath>
namespace vecto::core {
void apply_shadows_highlights_patch(ShadowsHighlightsSettings& value, const ShadowsHighlightsPatch& patch) {
  for (const auto& field : shadows_highlights_fields)
    if (const auto& change = patch.*field.patch) value.*field.member = *change;
}
bool unchanged_shadows_highlights(const ShadowsHighlightsSettings& value, const ShadowsHighlightsPatch& patch) {
  auto next=value;apply_shadows_highlights_patch(next,patch);
  return valid_shadows_highlights(next) && next==value;
}
bool valid_shadows_highlights(const ShadowsHighlightsSettings& value) noexcept {
  for (const auto& field : shadows_highlights_fields) {
    const double number = value.*field.member;
    if (!std::isfinite(number) || number < field.minimum || number > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core

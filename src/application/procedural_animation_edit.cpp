#include "procedural_animation_edit.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/color_range_field.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
// Resolve only the requested channel. Sampled companions never become authored intent.
std::optional<AnimationValue> edited_procedural_animation_value(
    const AnimationValue& current, const PropertyEdit& edit) {
  if (const auto* number = std::get_if<double>(&edit.value)) {
    double before{};
    const bool integer = std::holds_alternative<std::int64_t>(current);
    if (integer) before = static_cast<double>(std::get<std::int64_t>(current));
    else if (const auto* value = std::get_if<double>(&current)) before = *value;
    else return {};
    const auto next = edit.mode == PropertyEditMode::add ? before + *number
        : edit.mode == PropertyEditMode::multiply ? before * *number : *number;
    if (!std::isfinite(next)) return {};
    if (!integer) return next;
    if (std::floor(next) != next || std::abs(next) > 9007199254740991.0) return {};
    return static_cast<std::int64_t>(next);
  }
  if (const auto* flag = std::get_if<bool>(&edit.value); flag && std::holds_alternative<bool>(current)) return *flag;
  if (const auto* text = std::get_if<std::string>(&edit.value); text && std::holds_alternative<std::string>(current)) return *text;
  if (const auto* color = std::get_if<Color>(&edit.value); color && std::holds_alternative<Color>(current) && valid_color(*color)) return *color;
  return {};
}

std::optional<AnimationValue> edited_procedural_animation_value(
    const AnimationValue& current, const PropertyEdit& edit, const Document& candidate,
    const SessionCommands& session, Uuid owner, std::span<const AnimationSample> pending) {
  auto next = edited_procedural_animation_value(current, edit);
  const auto companion = color_range_companion_property(edit.id);
  if (!next || companion.empty()) return next;
  auto* number = std::get_if<double>(&*next);
  if (!number) return {};
  auto other = procedural_animation_base(candidate, owner, companion);
  if (const auto* track = candidate.find_container_animation_track(owner, companion); track && track->enabled)
    other = procedural_animation_base(session.evaluated_document(), owner, companion);
  for (const auto& sample : pending)
    if (sample.owner == owner && sample.property == companion) other = sample.value;
  const auto* bound = other ? std::get_if<double>(&*other) : nullptr;
  if (!bound || !std::isfinite(*bound)) return {};
  const auto limit = std::clamp(*bound, 0.0, 1.0);
  *number = edit.id.ends_with("_min") ? std::clamp(*number, 0.0, limit)
                                    : std::clamp(*number, limit, 1.0);
  return next;
}
} // namespace vecto::core

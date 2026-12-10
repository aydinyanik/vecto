#pragma once
#include "vecto/core/appearance.hpp"
#include <string_view>

namespace vecto::core {
// Matches the production dash scrubber's positive minimum during animation.
inline constexpr double kMinimumAnimatedDashLength=0.01;
inline std::string stroke_dash_animation_property(const Uuid& entry,const Uuid& part,std::string_view field="length") {
  return "appearance.entry."+entry.text()+".dash."+part.text()+"."+std::string(field);
}
inline bool has_dash_animation_patch(const AppearanceProperties& p) {
  return p.dash_pattern.has_value() || p.dash_edit.has_value() || p.dash_count_delta.has_value();
}
} // namespace vecto::core

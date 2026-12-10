#pragma once

#include "vecto/core/animation_procedure.hpp"
#include "vecto/core/noise.hpp"
#include <QtGui/QIcon>
#include <optional>
#include <span>
#include <vector>

namespace vecto::ui::windows {

struct CurvePreset {
  const char* label;
  std::optional<core::AnimationProcedure> procedure;
};

std::span<const CurvePreset> curve_presets();
QIcon curve_preset_icon(const std::optional<core::AnimationProcedure>& procedure, qreal dpr);
std::vector<core::SplineProfilePoint> curve_preset_profile(const CurvePreset& preset,
                                                        double minimum, double maximum);

}  // namespace vecto::ui::windows

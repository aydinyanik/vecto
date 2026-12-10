#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/animation.hpp"

namespace vecto::core {
class Document;
class HsvCurveEditing final {
 public:
  static bool map(const Document& displayed, const std::vector<EffectSelection>&,
                  const EffectSelection& target, HsvCurveEdit&);
  static bool animate(Document& candidate, const Document& base, const Document& displayed,
                      const std::vector<EffectSelection>&, const HsvCurveEdit&, bool auto_key,
                      std::int32_t frame, AnimationInterpolation);
};
} // namespace vecto::core

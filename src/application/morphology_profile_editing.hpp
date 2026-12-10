#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/animation.hpp"

namespace vecto::core {
class Document;
class MorphologyProfileEditing final {
 public:
  static bool map(const Document& displayed, const std::vector<EffectSelection>&,
                  const EffectSelection& target, MorphologyProfileProperties&);
  static bool animate(Document& candidate, const Document& base, const Document& displayed,
                      const std::vector<EffectSelection>&, bool auto_key,
                      std::int32_t frame, AnimationInterpolation);
};
} // namespace vecto::core

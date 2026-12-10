#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/color_exposure.hpp"
#include "vecto/core/document.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {
struct EditorServices;
}  // namespace vecto::core

namespace vecto::application {

// Use the same typed address and sampled read as manual/context key controls.
[[nodiscard]] std::optional<core::Color> color_edit_value(
    const core::Document& document, const core::AnimationPropertyAddress& address);

// Lightweight relative-edit state, owned by the existing picker transaction.
// begin() rebases each scrub to each target's own CURRENT displayed color.
// commit/cancel stay with the caller's normal editor transaction callbacks.
class ColorExposureSession final {
 public:
  void clear() { starts_.clear(); source_.reset(); }
  void begin(core::EditorServices& editor, const std::vector<core::AnimationPropertyAddress>& addresses);

  [[nodiscard]] core::ActionResult preview(core::EditorServices& editor, double stops) const;

 private:
  std::vector<core::AnimationSample> starts_;
  std::optional<core::Document> source_;
  std::uint64_t session_{};
  std::int32_t frame_{};
};

} // namespace vecto::application

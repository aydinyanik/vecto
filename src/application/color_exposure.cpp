#include "vecto/application/color_exposure.hpp"

#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <variant>

namespace vecto::application {

std::optional<core::Color> color_edit_value(
    const core::Document& document, const core::AnimationPropertyAddress& address) {
  if (auto value = core::animation_base_value(document, address.owner, address.property))
    if (auto* color = std::get_if<core::Color>(&*value)) return *color;
  return std::nullopt;
}

void ColorExposureSession::begin(core::EditorServices& editor, const std::vector<core::AnimationPropertyAddress>& addresses) {
  clear();
  session_ = editor.session.document_session_generation(); frame_ = editor.timeline.current_frame();
  if (!editor.session.transaction_active()) return;
  source_ = editor.session.document();
  const auto& displayed = editor.session.evaluated_document();
  for (const auto& address : addresses) {
    if (std::ranges::any_of(starts_, [&](const auto& start) {
          return start.owner == address.owner && start.property == address.property;
        })) continue;
    const auto color = color_edit_value(displayed, address);
    if (!color) { starts_.clear(); return; }
    starts_.push_back({{}, address.owner, address.property, *color});
  }
}

core::ActionResult ColorExposureSession::preview(core::EditorServices& editor, double stops) const {
  if (!source_ || editor.session.document_session_generation() != session_ || editor.timeline.current_frame() != frame_)
    return {false, "Color exposure target or frame changed"};
  return editor.colors.stream_color_exposure(*source_, starts_, stops);
}

}  // namespace vecto::application

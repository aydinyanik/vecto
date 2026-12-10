#pragma once

#include "vecto/core/editor_types.hpp"

#include <QtCore/QEvent>

namespace vecto::ui::windows {

// Shared authored-field menus route to the timeline for their editor, including
// fields hosted in floating panels and popovers.
struct TimelineRevealEvent final : QEvent {
  static QEvent::Type eventType();
  TimelineRevealEvent(core::EditorServices& editor,
                      std::vector<core::AnimationPropertyAddress> addresses, bool curves);

  core::EditorServices& editor;
  std::vector<core::AnimationPropertyAddress> addresses;
  bool curves;
};

}  // namespace vecto::ui::windows

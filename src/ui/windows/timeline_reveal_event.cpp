#include "timeline_reveal_event.hpp"

namespace vecto::ui::windows {

QEvent::Type TimelineRevealEvent::eventType() {
  static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
  return type;
}

TimelineRevealEvent::TimelineRevealEvent(core::EditorServices& editor,
                    std::vector<core::AnimationPropertyAddress> addresses, bool curves)
  : QEvent(eventType()), editor(editor), addresses(std::move(addresses)), curves(curves) {}

}  // namespace vecto::ui::windows

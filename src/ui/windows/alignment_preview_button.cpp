#include "alignment_preview_button.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

AlignmentPreviewButton::AlignmentPreviewButton(QString text, QWidget* parent)
  : QPushButton(std::move(text), parent) {
  setObjectName(QStringLiteral("AlignmentPreviewButton"));
  setCursor(system_cursor(Qt::PointingHandCursor));
}

void AlignmentPreviewButton::setPreviewCallbacks(std::function<void()> entered,
                         std::function<void()> left) {
  entered_ = std::move(entered);
  left_ = std::move(left);
}

void AlignmentPreviewButton::preview() {
  if (isEnabled() && entered_) entered_();
}

void AlignmentPreviewButton::cancelPreview() {
  if (left_) left_();
}

void AlignmentPreviewButton::enterEvent(QEnterEvent* event) {
  QPushButton::enterEvent(event);
  if (!vecto::ui::TabletInput::parked_pointer(*event)) preview();
}

void AlignmentPreviewButton::leaveEvent(QEvent* event) {
  QPushButton::leaveEvent(event);
  cancelPreview();
}

}  // namespace vecto::ui::windows

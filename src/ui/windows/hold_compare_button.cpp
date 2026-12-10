#include "hold_compare_button.hpp"

namespace vecto::ui::windows {

HoldCompareButton::HoldCompareButton(std::function<bool()> begin, std::function<void()> end, QWidget* parent)
  : QToolButton(parent), begin_(std::move(begin)), end_(std::move(end)) {
  setObjectName(QStringLiteral("EffectCurvesCompare"));
  setText(QStringLiteral("Compare"));
  setAccessibleName(QStringLiteral("Hold to compare without selected Curves"));
  setToolTip(QStringLiteral("Hold with the mouse, Space or Enter to bypass selected Curves temporarily. "
                            "Release or Escape restores the correction; nothing is saved or added to history."));
  setFocusPolicy(Qt::StrongFocus);
  setAutoRepeat(false);
  connect(this, &QToolButton::pressed, this, [this] { beginPreview(); });
  connect(this, &QToolButton::released, this, [this] { cancelPreview(); });
}

void HoldCompareButton::cancelPreview() {
  if (!active_) return;
  active_ = false; setDown(false);
  end_();
}

bool HoldCompareButton::previewActive() const noexcept { return active_; }

bool HoldCompareButton::event(QEvent* event) {
  const QPointer<HoldCompareButton> alive(this);
  if (event->type() == QEvent::Hide || event->type() == QEvent::FocusOut ||
      event->type() == QEvent::WindowDeactivate || event->type() == QEvent::UngrabMouse ||
      (event->type() == QEvent::EnabledChange && !isEnabled())) cancelPreview();
  return alive ? QToolButton::event(event) : true;
}

void HoldCompareButton::mouseReleaseEvent(QMouseEvent* event) {
  const QPointer<HoldCompareButton> alive(this);
  QToolButton::mouseReleaseEvent(event);
  if (alive && event->button() == Qt::LeftButton) cancelPreview();
}

void HoldCompareButton::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && active_) { cancelPreview(); event->accept(); return; }
  if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    if (!event->isAutoRepeat()) { setDown(true); beginPreview(); }
    event->accept(); return;
  }
  QToolButton::keyPressEvent(event);
}

void HoldCompareButton::keyReleaseEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    if (!event->isAutoRepeat()) cancelPreview();
    event->accept(); return;
  }
  QToolButton::keyReleaseEvent(event);
}

void HoldCompareButton::beginPreview() {
  if (active_ || !isEnabled()) return;
  active_ = true;
  const QPointer<HoldCompareButton> alive(this);
  const bool accepted = begin_();
  if (alive && !accepted) cancelPreview();
}

}  // namespace vecto::ui::windows

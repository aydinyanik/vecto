#pragma once
#include <QtCore/QPointer>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QToolButton>
#include <functional>
#include <utility>

namespace vecto::ui::windows {
// Momentary preview input; the owner provides session-token-aware begin/end.
class HoldCompareButton final : public QToolButton {
 public:
  HoldCompareButton(std::function<bool()> begin, std::function<void()> end, QWidget* parent);
  void cancelPreview();
  [[nodiscard]] bool previewActive() const noexcept;
 protected:
  bool event(QEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void keyReleaseEvent(QKeyEvent* event) override;
 private:
  void beginPreview();
  std::function<bool()> begin_;
  std::function<void()> end_;
  bool active_{};
};
}  // namespace vecto::ui::windows

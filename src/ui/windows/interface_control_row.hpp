#pragma once
#include <QtWidgets/QWidget>

class QBoxLayout;
namespace vecto::ui::windows {
// Authored pair: equal widths when readable; stack without recreating controls.
class InterfaceControlRow final : public QWidget {
 public:
  InterfaceControlRow(QWidget* first, QWidget* second, QWidget* parent = nullptr);
  QSize minimumSizeHint() const override;
 protected:
  void resizeEvent(QResizeEvent*) override;
 private:
  QBoxLayout* row_{};
};
}  // namespace vecto::ui::windows

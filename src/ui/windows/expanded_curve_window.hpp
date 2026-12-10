#pragma once

#include "ui_theme.hpp"
#include <QtGui/QCloseEvent>
#include <QtWidgets/QDialog>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <utility>

namespace vecto::ui::windows {

// A view host, never a second curve editor or document transaction owner.
class ExpandedCurveWindow final : public QDialog {
 public:
  ExpandedCurveWindow(std::function<bool()> cancel_edit,
                      std::function<void()> dock, QWidget* parent);

  void reject() override;

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  std::function<bool()> cancel_edit_;
  std::function<void()> dock_;
};

}  // namespace vecto::ui::windows

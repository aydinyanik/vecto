#include "expanded_curve_window.hpp"
#include "window_header.hpp"

namespace vecto::ui::windows {

ExpandedCurveWindow::ExpandedCurveWindow(std::function<bool()> cancel_edit,
                    std::function<void()> dock, QWidget* parent)
  : QDialog(parent, Qt::Tool), cancel_edit_(std::move(cancel_edit)), dock_(std::move(dock)) {
  setObjectName(QStringLiteral("ExpandedCurvesWindow"));
  setWindowTitle(QStringLiteral("Curves"));
  setAccessibleName(QStringLiteral("Expanded Curves editor"));
  setStyleSheet(product_theme());
  setModal(false);
  setMinimumSize(480, 420);
  resize(720, 620);
  auto* content = new QVBoxLayout(this);
  content->setContentsMargins(12, 12, 12, 12);
  install_title_bar(*this, {}, true);
}

void ExpandedCurveWindow::reject() {
  // Escape follows the deepest-edit rule; idle Escape returns to Attributes.
  if (cancel_edit_ && cancel_edit_()) return;
  close();
}

void ExpandedCurveWindow::closeEvent(QCloseEvent* event) {
  // Do not call QDialog::closeEvent, which calls reject() again. This modeless
  // host has no result to accept/reject; its existing widget simply docks.
  if (dock_) dock_();
  event->accept();
}

}  // namespace vecto::ui::windows

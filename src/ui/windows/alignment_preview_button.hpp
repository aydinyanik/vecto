#pragma once

#include <QtCore/QEvent>
#include <QtGui/QEnterEvent>
#include <QtWidgets/QPushButton>

#include <functional>
#include <utility>

namespace vecto::ui::windows {

class AlignmentPreviewButton final : public QPushButton {
 public:
  explicit AlignmentPreviewButton(QString text, QWidget* parent = nullptr);

  void setPreviewCallbacks(std::function<void()> entered,
                           std::function<void()> left);
  void preview();
  void cancelPreview();

 protected:
  void enterEvent(QEnterEvent* event) override;

  void leaveEvent(QEvent* event) override;

 private:
  std::function<void()> entered_;
  std::function<void()> left_;
};

}  // namespace vecto::ui::windows

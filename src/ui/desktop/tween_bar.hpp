#pragma once
// Selection-driven tween settings hosted in the Dope Sheet footer.
#include "desktop_shell.hpp"
#include "../windows/edit_gesture.hpp"

#include "vecto/core/drawing_sheet.hpp"

#include <QtWidgets/QScrollArea>

#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto_desktop {

class TweenBar final : public QScrollArea {
 public:
  TweenBar(DesktopShell& shell, QWidget* parent);

  void sync();

 private:
  // Selected exposures holding a tween.
  [[nodiscard]] std::vector<vecto::core::DrawingExposureRef> spans() const;
  void done(const vecto::core::ActionResult& result);

  DesktopShell& shell_;
  vecto::ui::windows::EditGesture gesture_;
  QLabel* state_{};
  vecto::ui::ScrubbableDoubleSpinBox* ease_out_{};
  vecto::ui::ScrubbableDoubleSpinBox* ease_in_{};
  QComboBox* step_{};
  QToolButton* match_lines_{};
  bool syncing_{};
};

}  // namespace vecto_desktop

#pragma once

#include "flyout_tool_button.hpp"

#include <functional>

class QMenu;

namespace vecto::ui::windows {

// One rail slot for the Blob Brush (default), Knife and Twirl tools, with the same
// quick-click, corner and hold gestures as the Text and Shapes flyouts.
class BlobKnifeToolFlyout final : public FlyoutToolButton {
 public:
  BlobKnifeToolFlyout(std::function<void()> blob, std::function<void()> knife, std::function<void()> twirl,
                      QWidget* parent = nullptr);

  [[nodiscard]] QMenu* popupMenu() const;
  [[nodiscard]] QAction* blobBrushAction() const;
  [[nodiscard]] QAction* knifeAction() const;
  [[nodiscard]] QAction* twirlAction() const;

  void setActiveTools(bool blob, bool knife, bool twirl);

 private:
  void remember(QAction* action);

  QMenu* menu_{};
  QAction *blob_{}, *knife_{}, *twirl_{};
};

}  // namespace vecto::ui::windows

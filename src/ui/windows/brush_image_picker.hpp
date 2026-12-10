#pragma once

#include "vecto/core/brush.hpp"

#include <QtWidgets/QFrame>
#include <functional>

class QLineEdit;
class QListWidget;

namespace vecto::ui::windows {

// Popup library of the built-in brush masks (assets/brushes): the tips or the
// grains, filtered by medium and by name. Clicking a mask hands it to the caller
// and closes the popup. The masks are fixed application images, drawn as they are
// (white paints) in every interface theme.
class BrushImagePicker final : public QFrame {
 public:
  explicit BrushImagePicker(QWidget* parent);

  // Opens below `trigger` listing grains or tips; `chosen` receives the clicked mask.
  void open(QWidget& trigger, bool grains, std::function<void(core::BrushTextureImage)> chosen);

 private:
  void fillCategories();
  void rebuild();
  void choose(const QString& key);

  QLineEdit* search_{};
  QListWidget* categories_{};
  QListWidget* images_{};
  bool grains_{};
  std::function<void(core::BrushTextureImage)> chosen_;
};

}  // namespace vecto::ui::windows

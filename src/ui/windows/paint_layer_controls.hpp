#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {
class PaintIndexControls;
class MixedStateCheckBox;

// Structural Paint Layer settings for every selected Paint Layer. Resolution and
// pixel format define how stored tiles are interpreted, and Resampling how they
// are filtered off their grid, so none of them are animated.
class PaintLayerControls final : public QWidget {
 public:
  PaintLayerControls(core::EditorServices& editor, std::function<void()> changed,
                     std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  [[nodiscard]] std::vector<core::Uuid> selected_layers() const;
  void report(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QComboBox* resolution_{};
  QComboBox* format_{};
  QComboBox* resampling_{};
  MixedStateCheckBox* protect_alpha_{};  // a lock, not an authored value: never keyed
  QPushButton* clear_{};
  QPushButton* apply_scale_{};
  QLabel* summary_{};
  PaintIndexControls* indexed_{};
};

}  // namespace vecto::ui::windows

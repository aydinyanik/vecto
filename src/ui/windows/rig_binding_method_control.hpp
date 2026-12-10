#pragma once

#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QWidget>

#include <functional>

class QComboBox;
class QLabel;

namespace vecto::ui::windows {

// Curve Follow / Weighted / Mesh for the selected Rig Bindings. Switching is a
// structural command (Weighted gains automatic weights, Mesh a captured mesh), never a
// keyed property.
class RigBindingMethodControl final : public QWidget {
 public:
  RigBindingMethodControl(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* parent = nullptr);
  // Shows the selection's method (blank when mixed); hidden without a Rig Binding.
  void refresh();

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* label_{};
  QComboBox* method_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows

#pragma once

#include "mixed_value_widgets.hpp"
#include "vecto/core/document_value_types.hpp"
#include "component_animation_controls.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

class PhysicsMultithreadingControl final : public QWidget {
 public:
  PhysicsMultithreadingControl(core::EditorServices& editor, std::function<void()> changed,
      std::function<void(QString)> failed, bool selected_worlds, QWidget* parent = nullptr);
  void refresh();

 private:
  std::vector<core::Uuid> targets() const;
  core::EditorServices& editor_;
  bool selected_worlds_;
  MixedStateCheckBox* field_{};
};

}  // namespace vecto::ui::windows

#pragma once

#include "../numeric_field.hpp"
#include "component_animation_controls.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "physics_multithreading_control.hpp"
#include "vecto/core/physics.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <array>
#include <cmath>
#include <tuple>

namespace vecto::ui::windows {

class ArtboardPhysicsControls final : public QWidget {
 public:
  ArtboardPhysicsControls(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 private:
  ui::ScrubbableDoubleSpinBox* number(QString id, QString label, QString units, double low,
      double high, double initial, double step, int decimals, QVBoxLayout* layout);
  QLabel* group(QString title);
  bool start_number();
  void preview(const core::ActionResult& result);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  PhysicsMultithreadingControl* multithreading_{};
  QComboBox *rate_{}, *substeps_{};
  ui::ScrubbableDoubleSpinBox* start_{};
  std::array<MixedStateCheckBox*, 4> walls_{}; // core::kPhysicsWalls order
  std::vector<AnimationKeyButton*> keys_;
  std::vector<std::pair<ui::ScrubbableDoubleSpinBox*, double core::PhysicsWorldIntent::*>> worlds_;
  bool refreshing_{};
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_(); refresh();
      }};
};

}  // namespace vecto::ui::windows

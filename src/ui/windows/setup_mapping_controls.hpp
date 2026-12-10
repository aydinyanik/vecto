#pragma once
#include "vecto/application/setup_interface.hpp"
#include <QtWidgets/QWidget>
#include <functional>
class QComboBox;
class QFormLayout;
class QDoubleSpinBox;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class SplineProfileEditor;
class SetupMappingControls final : public QWidget {
 public:
  SetupMappingControls(core::EditorServices*, std::function<void()>, QWidget*);
  void set_widget(const application::SetupWidget&, const core::Document&);
  void apply(application::SetupWidget&) const;
 private:
  void show_mapping();
  void store();
  application::SetupWidget draft_;
  std::optional<std::vector<core::SplineProfilePoint>> curve_before_;
  std::function<void()> changed_;
  QComboBox* target_{};
  QComboBox* mode_{};
  QFormLayout* form_{};
  QDoubleSpinBox *input_min_{}, *input_max_{}, *output_min_{}, *output_max_{};
  SplineProfileEditor* curve_{};
  QWidget* options_{};
  bool loading_{};
};
}

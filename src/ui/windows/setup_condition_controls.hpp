#pragma once
#include "vecto/application/setup_interface.hpp"
#include <QtWidgets/QWidget>
#include <functional>
class QComboBox;
class QVBoxLayout;
namespace vecto::ui::windows {
class SetupConditionControls final : public QWidget {
 public:
  SetupConditionControls(std::function<void()>, QWidget*);
  void set_group(const core::CustomPropertyGroup&, const application::SetupInterface&);
  void apply(core::CustomPropertyGroup&) const;
 private:
  void rebuild();
  std::function<void()> changed_;
  core::CustomPropertyGroup draft_;
  std::vector<core::CustomProperty> properties_;
  QComboBox* mode_{};
  QWidget* rows_{};
  QVBoxLayout* column_{};
  bool loading_{};
};
}

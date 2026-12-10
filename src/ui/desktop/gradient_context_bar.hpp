#pragma once
// The Gradient tool's floating canvas bar: type, mapping, spread, noise and SDF
// settings of the material the tool edits, plus the Appearance editor shortcut.
#include "desktop_shell.hpp"

#include "../windows/object_reference_picker.hpp"
#include "vecto/core/appearance.hpp"

#include <QtWidgets/QFrame>

#include <functional>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows { class NoiseSettingsControl; }

namespace vecto_desktop {

class GradientContextBar final : public QFrame {
 public:
  // Opens the Appearance editor below `anchor` on the fill or stroke entry.
  using OpenAppearance = std::function<void(QPushButton& anchor, vecto::core::AppearanceEntryKind kind)>;
  GradientContextBar(DesktopShell& shell, OpenAppearance open_appearance, QWidget* parent);

  // Shown while the Gradient tool is active, with the edited material's values.
  void refresh();

  [[nodiscard]] QComboBox* type() const noexcept { return gradient_type_; }
  [[nodiscard]] QComboBox* mapping() const noexcept { return gradient_mapping_; }
  [[nodiscard]] QComboBox* spread() const noexcept { return gradient_spread_; }
  // Built when a Noise gradient is first shown: most sessions never show one.
  [[nodiscard]] vecto::ui::windows::NoiseSettingsControl* noise_settings();
  [[nodiscard]] vecto::ui::windows::ObjectReferencePicker* sdf_source() const noexcept { return gradient_sdf_source_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* sdf_distance() const noexcept { return gradient_sdf_distance_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* sdf_offset_x() const noexcept { return gradient_sdf_offset_x_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* sdf_offset_y() const noexcept { return gradient_sdf_offset_y_; }
  [[nodiscard]] QPushButton* appearance_settings() const noexcept { return gradient_appearance_settings_; }

 protected:
  // Hovering the type list previews a type; leaving or closing it reverts the preview.
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void sync_panels();
  void show_noise_settings(bool visible);
  void command_failed(const QString& error);

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  OpenAppearance open_appearance_;
  bool refreshing_{};
  QLabel* gradient_context_label_{};
  QComboBox *gradient_type_{}, *gradient_mapping_{}, *gradient_spread_{};
  QWidget *gradient_mapping_group_{}, *gradient_spread_group_{}, *gradient_sdf_group_{};
  QHBoxLayout* noise_slot_{};
  vecto::ui::windows::NoiseSettingsControl* gradient_noise_settings_{};
  vecto::ui::windows::ObjectReferencePicker* gradient_sdf_source_{};
  vecto::ui::ScrubbableDoubleSpinBox *gradient_sdf_distance_{}, *gradient_sdf_offset_x_{}, *gradient_sdf_offset_y_{};
  QPushButton* gradient_appearance_settings_{};
};

}  // namespace vecto_desktop

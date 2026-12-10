#pragma once
#include "vecto/application/setup_interface.hpp"
#include <QtCore/QObject>
#include <optional>
#include <unordered_map>
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QComboBox;
class QPlainTextEdit;

class QWidget;

namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class InterfaceLayoutEditor;
class CompactAppearanceColorControl;
class SetupPathSettings;
class SetupMappingControls;
class SetupConditionControls;
// Interface and Settings columns of the Save/Update Library window (docs/plans/setup-presets.md
// section 6). Exposed parameters become widgets; widgets can be grouped, reordered and configured.
// Targets are ids of `document`, which must outlive the editor (the window is modal).
class SetupInterfaceEditor final : public QObject {
 public:
  SetupInterfaceEditor(const core::Document&, application::SetupInterface, QWidget& dialog, bool custom_mode = false, core::EditorServices* editor = nullptr);
  ~SetupInterfaceEditor() override;
  [[nodiscard]] QWidget* interface_pane() const noexcept { return interface_pane_; }
  [[nodiscard]] QWidget* settings_pane() const noexcept { return settings_pane_; }
  // Opens the nested parameter picker of `owner` below `anchor`; a picked parameter becomes a widget.
  void pick(const core::Uuid& owner, QWidget& anchor);
  void add_control(core::CustomPropertyType type);
  [[nodiscard]] application::SetupInterface controls() const;
  // Why the interface cannot be saved, or nullopt.
  [[nodiscard]] std::optional<QString> problem() const;

 private:
  void add_widget(application::SetupWidget);
  void sync_model();
  void add_group();
  void remove();
  void show_settings();
  void store_settings();
  [[nodiscard]] QString unique_label(QString) const;
  [[nodiscard]] std::optional<QString> driver_of(const core::AnimationPropertyAddress&) const;
  [[nodiscard]] QString target_text(const core::AnimationPropertyAddress&) const;

  const core::Document& document_;
  std::unordered_map<std::string, application::SetupWidget> widgets_;
  std::unordered_map<std::string, core::CustomPropertyGroup> groups_;
  QWidget* interface_pane_{};
  QWidget* settings_pane_{};
  InterfaceLayoutEditor* layout_{};
  bool custom_mode_{};
  QComboBox* choice_{};
  QPlainTextEdit* options_{};
  CompactAppearanceColorControl* color_{};
  SetupPathSettings* path_{};
  SetupMappingControls* mappings_{};
  SetupConditionControls* conditions_{};
  QWidget* add_target_{};
  std::optional<core::Uuid> binding_control_;
  core::Color color_before_{};
  QStackedWidget* stack_{};
  QLineEdit* label_{};
  QDoubleSpinBox* initial_{};
  QDoubleSpinBox* minimum_{};
  QDoubleSpinBox* maximum_{};
  QDoubleSpinBox* step_{};
  QDoubleSpinBox* decimals_{};
  QCheckBox* flag_{};
  QWidget* clamps_{};
  QCheckBox* clamp_min_{};
  QCheckBox* clamp_max_{};
  QLineEdit* description_{};
  QLabel* drives_{};
  QLineEdit* title_{};
  QCheckBox* collapsed_{};
  bool loading_{};
};
}  // namespace vecto::ui::windows

#pragma once
#include "hotkey_preferences.hpp"
#include <QtWidgets/QWidget>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace vecto::ui::windows {
class HotkeyEditControls;
class HotkeyRecorder;

class HotkeySettingsPage final : public QWidget {
 public:
  explicit HotkeySettingsPage(QWidget* parent = nullptr);
  [[nodiscard]] bool dirty() const;
  [[nodiscard]] QString apply();
  std::function<void()> changed;

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  QString selected_id() const;
  void filter();
  void refresh_rows();
  void select_command();
  void propose(HotkeyBinding value);
  void assign(HotkeyBinding value, bool reassign = false);
  void refresh_presets();
  void select_preset();
  void import_preset();
  void export_preset();
  void manage_presets();
  HotkeyPresetState baseline_, presets_;
  HotkeyBindings draft_;
  std::optional<HotkeyBinding> pending_, shortcut_query_;
  QComboBox* preset_{};
  QLineEdit* search_{};
  QComboBox* category_{};
  QComboBox* show_{};
  QTreeWidget* commands_{};
  HotkeyEditControls* editor_{};
  QLabel* title_{};
  QLabel* feedback_{};
  QLabel* count_{};
  QLabel* preset_help_{};
  HotkeyRecorder* search_recorder_{};
  QPushButton* reassign_{};
  QPushButton* keep_{};
};
}  // namespace vecto::ui::windows

#pragma once

#include <QtWidgets/QDialog>
#include <cstdint>
#include <functional>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;

namespace vecto::ui::windows {
class MemoryCachePage;
class VideoSettingsPage;
class BackupSettingsPage;
class AutomationSettingsPage;
class HotkeySettingsPage;
class RiggingSettingsPage;

class SettingsWindow final : public QDialog {
 public:
  explicit SettingsWindow(QWidget* parent = nullptr, std::function<std::uint64_t()> current_document = {});
  // Shows the section titled `title` ("Rigging"); false when there is none.
  bool select_section(const QString& title);

 private:
  void apply_changes(bool close = false);
  void update_actions();

  QComboBox* scale_{};
  QComboBox* flow_{};
  QComboBox* color_key_{};
  QComboBox* node_settings_{};
  QPushButton* reset_{};
  QPushButton* apply_{};
  QLabel* status_{};
  MemoryCachePage* cache_{};
  VideoSettingsPage* video_{};
  BackupSettingsPage* backups_{};
  AutomationSettingsPage* automation_{};
  HotkeySettingsPage* hotkeys_{};
  RiggingSettingsPage* rigging_{};
  QListWidget* sections_{};
  bool applying_{};
};

// Opens Settings at Rigging (the Name Synonyms list), reusing an open Settings window.
void open_rigging_settings(QWidget* parent);

}  // namespace vecto::ui::windows

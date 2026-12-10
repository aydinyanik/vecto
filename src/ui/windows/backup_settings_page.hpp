#pragma once
#include "vecto/application/document_backups.hpp"
#include <QWidget>
#include <functional>
class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
// The platform data folder's Vecto/Backups, beside Vecto/crashes.
QString default_backup_folder();
// Saved preferences; the user folder is always resolved.
application::BackupSettings load_backup_settings();
class BackupSettingsPage final : public QWidget {
 public:
  explicit BackupSettingsPage(QWidget* parent = nullptr);
  bool dirty() const;
  QString apply();
  std::function<void()> changed;
 private:
  application::BackupSettings edited() const;
  QCheckBox* enabled_{};
  ScrubbableDoubleSpinBox* interval_{};
  ScrubbableDoubleSpinBox* recent_{};
  ScrubbableDoubleSpinBox* hourly_{};
  ScrubbableDoubleSpinBox* daily_{};
  QComboBox* location_{};
  QLineEdit* folder_{};
  QPushButton* browse_{};
  QPushButton* reset_{};
};
} // namespace vecto::ui::windows

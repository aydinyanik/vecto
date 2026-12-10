#include "hotkey_settings_page.hpp"
#include "file_browser_dialog.hpp"
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
void HotkeySettingsPage::refresh_presets() {
  const QSignalBlocker block(preset_);
  preset_->clear(); preset_->addItem(QStringLiteral("Vecto (read-only)"), QStringLiteral("Vecto"));
  for (auto it = presets_.custom.cbegin(); it != presets_.custom.cend(); ++it) preset_->addItem(it.key(), it.key());
  preset_->setCurrentIndex(preset_->findData(presets_.active));
  preset_help_->setText(presets_.active == QStringLiteral("Vecto") ?
      QStringLiteral("Vecto is read-only. Editing creates a custom preset.") :
      QStringLiteral("User preset · Bold shortcuts are modified. Apply to save."));
}

void HotkeySettingsPage::select_preset() {
  const auto name = preset_->currentData().toString(); if (name.isEmpty()) return;
  presets_.active = name; draft_ = hotkeys().preset_bindings(presets_, name);
  refresh_presets(); refresh_rows(); select_command(); if (changed) changed();
}

void HotkeySettingsPage::import_preset() {
  const auto path = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Import Hotkey Preset"),
      QStringLiteral("Vecto Hotkey Presets (*.vecto-hotkeys.json);;JSON (*.json)"), {}, {}});
  if (path.isEmpty()) return;
  QFile file(path); QString name; HotkeyBindings values;
  QString error;
  if (!file.open(QIODevice::ReadOnly)) error = QStringLiteral("Could not open this preset: ") + file.errorString();
  else if (file.size() > 2 * 1024 * 1024) error = QStringLiteral("This file is too large to be a hotkey preset.");
  else error = import_hotkey_preset(file.readAll(), name, values);
  if (!error.isEmpty()) { feedback_->setText(QStringLiteral("Import canceled. ") + error); feedback_->show(); return; }
  name = hotkeys().unique_preset_name(presets_, name); presets_.active = name;
  hotkeys().customize(presets_, values); draft_ = std::move(values);
  refresh_presets(); refresh_rows(); select_command(); if (changed) changed();
}

void HotkeySettingsPage::export_preset() {
  if (pending_) { feedback_->setText(QStringLiteral("Replace or cancel the pending assignment before exporting.")); feedback_->show(); return; }
  auto filename = presets_.active; filename.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N} _.-]")), QStringLiteral("_"));
  auto path = run_file_browser(this, {FileBrowserMode::save, QStringLiteral("Export Hotkey Preset"),
      QStringLiteral("Vecto Hotkey Presets (*.vecto-hotkeys.json)"), {}, filename + QStringLiteral(".vecto-hotkeys.json")});
  if (path.isEmpty()) return;
  if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) path += QStringLiteral(".vecto-hotkeys.json");
  const auto bytes = export_hotkey_preset(presets_.active, draft_);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
    feedback_->setText(QStringLiteral("Could not export this preset: ") + file.errorString()); feedback_->show(); return;
  }
  preset_help_->setText(QStringLiteral("Exported %1. Your saved preset is unchanged.").arg(presets_.active));
}

void HotkeySettingsPage::manage_presets() {
  auto* button = findChild<QPushButton*>(QStringLiteral("ManageHotkeyPresets"));
  QMenu menu(this); menu.setObjectName(QStringLiteral("HotkeyPresetMenu"));
  auto* duplicate = menu.addAction(QStringLiteral("Duplicate preset…"));
  auto* rename = menu.addAction(QStringLiteral("Rename preset…"));
  auto* remove = menu.addAction(QStringLiteral("Delete preset"));
  const bool custom = presets_.active != QStringLiteral("Vecto"); rename->setEnabled(custom); remove->setEnabled(custom);
  auto* choice = menu.exec(button->mapToGlobal(QPoint(0, button->height()))); if (!choice) return;
  if (choice == remove) { presets_.custom.remove(presets_.active); presets_.active = QStringLiteral("Vecto"); }
  else {
    const auto suggestion = choice == duplicate ? hotkeys().unique_preset_name(presets_, presets_.active) : presets_.active;
    const auto entered = prompt_text(this, choice == duplicate ? QStringLiteral("Duplicate Preset") : QStringLiteral("Rename Preset"),
        QStringLiteral("Preset name"), suggestion, choice == duplicate ? QStringLiteral("Duplicate") : QStringLiteral("Rename"));
    if (!entered) return;
    const auto name = entered->trimmed();
    if (name.isEmpty() || name == QStringLiteral("Vecto") || (presets_.custom.contains(name) && (choice != rename || name != presets_.active))) {
      feedback_->setText(QStringLiteral("Choose a unique name. Vecto is reserved for the read-only default preset.")); feedback_->show(); return;
    }
    if (choice == rename) presets_.custom.insert(name, presets_.custom.take(presets_.active));
    presets_.active = name; hotkeys().customize(presets_, draft_);
  }
  draft_ = hotkeys().preset_bindings(presets_, presets_.active);
  refresh_presets(); refresh_rows(); select_command(); if (changed) changed();
}
}  // namespace vecto::ui::windows

#include "hotkey_preferences.hpp"
#include "application_settings.hpp"
#include <QtCore/QSettings>
#include <algorithm>

namespace vecto::ui::windows {

HotkeyBindings HotkeyPreferences::preset_bindings(const HotkeyPresetState& state, const QString& name) const {
  HotkeyBindings result;
  const auto custom = state.custom.value(name);
  for (const auto& command : commands_)
    result.insert(command.id, name == QStringLiteral("Vecto") ? command.defaults : custom.value(command.id, command.defaults));
  return result;
}

QString HotkeyPreferences::unique_preset_name(const HotkeyPresetState& state, QString name) const {
  name = name.trimmed();
  if (name.isEmpty() || name == QStringLiteral("Vecto")) name = QStringLiteral("Custom");
  const auto base = name;
  for (int suffix = 2; state.custom.contains(name); ++suffix) name = base + QStringLiteral(" %1").arg(suffix);
  return name;
}

void HotkeyPreferences::customize(HotkeyPresetState& state, const HotkeyBindings& values) const {
  if (state.active == QStringLiteral("Vecto")) state.active = unique_preset_name(state, QStringLiteral("Custom"));
  auto& overrides = state.custom[state.active];
  for (auto it = values.cbegin(); it != values.cend(); ++it) {
    if (commands_.contains(it.key()) && it.value() == commands_[it.key()].defaults) overrides.remove(it.key());
    else overrides.insert(it.key(), it.value());
  }
}

void HotkeyPreferences::load_presets() {
  auto settings = application_settings();
  const auto saved = settings.value(QStringLiteral("hotkeys/presets")).toMap();
  for (auto preset = saved.cbegin(); preset != saved.cend(); ++preset) {
    if (preset.key().trimmed().isEmpty() || preset.key() == QStringLiteral("Vecto")) continue;
    auto& values = presets_.custom[preset.key()];
    const auto entries = preset.value().toMap();
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
      const auto parts = it.value().toList();
      if (parts.size() != 3) continue;
      const int trigger = parts[2].toInt();
      if (trigger < 0 || trigger > static_cast<int>(HotkeyTrigger::wheel)) continue;
      values.insert(it.key(), {parts[0].toInt(), Qt::KeyboardModifiers(parts[1].toInt()), static_cast<HotkeyTrigger>(trigger)});
    }
  }
  const auto active = settings.value(QStringLiteral("hotkeys/activePreset")).toString();
  if (presets_.custom.contains(active)) presets_.active = active;
}

QString HotkeyPreferences::apply_presets(const HotkeyPresetState& state) {
  if (state.custom.contains(QStringLiteral("Vecto"))) return QStringLiteral("The Vecto preset is read-only.");
  if (state.active != QStringLiteral("Vecto") && !state.custom.contains(state.active))
    return QStringLiteral("Choose an existing hotkey preset.");
  for (auto it = state.custom.cbegin(); it != state.custom.cend(); ++it) {
    if (it.key().trimmed().isEmpty()) return QStringLiteral("A preset needs a name.");
    if (const auto error = validate_bindings(preset_bindings(state, it.key())); !error.isEmpty())
      return it.key() + QStringLiteral(": ") + error;
  }
  QVariantMap saved;
  for (auto preset = state.custom.cbegin(); preset != state.custom.cend(); ++preset) {
    QVariantMap values;
    for (auto it = preset->cbegin(); it != preset->cend(); ++it)
      values.insert(it.key(), QVariantList{it->key, static_cast<int>(it->modifiers), static_cast<int>(it->trigger)});
    saved.insert(preset.key(), values);
  }
  auto settings = application_settings();
  settings.setValue(QStringLiteral("hotkeys/presets"), saved);
  settings.setValue(QStringLiteral("hotkeys/activePreset"), state.active);
  settings.sync();
  if (settings.status() != QSettings::NoError) return QStringLiteral("Could not save hotkey presets. Check that your settings folder is writable.");
  presets_ = state;
  std::erase_if(observers_, [](const auto& observer) { return observer.lifetime.isNull(); });
  for (const auto& observer : observers_) if (observer.lifetime) observer.refresh();
  return {};
}

}  // namespace vecto::ui::windows

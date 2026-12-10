#include "hotkey_preferences.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <array>

namespace vecto::ui::windows {
namespace {
const QStringList triggers{QStringLiteral("key"), QStringLiteral("left-drag"), QStringLiteral("middle-drag"),
                           QStringLiteral("right-drag"), QStringLiteral("wheel")};
const std::array<std::pair<const char*, Qt::KeyboardModifier>, 4> modifiers{{
    {"Ctrl", Qt::ControlModifier}, {"Shift", Qt::ShiftModifier}, {"Alt", Qt::AltModifier}, {"Meta", Qt::MetaModifier}}};
}

QByteArray export_hotkey_preset(const QString& name, const HotkeyBindings& values) {
  QJsonObject entries;
  for (auto it = values.cbegin(); it != values.cend(); ++it) {
    QJsonArray mods;
    for (const auto& [text, flag] : modifiers) if (it->modifiers.testFlag(flag)) mods.append(QString::fromLatin1(text));
    entries.insert(it.key(), QJsonObject{{QStringLiteral("key"), it->key ? QKeySequence(it->key).toString(QKeySequence::PortableText) : QString{}},
        {QStringLiteral("modifiers"), mods}, {QStringLiteral("input"), triggers[static_cast<int>(it->trigger)]}});
  }
  return QJsonDocument(QJsonObject{{QStringLiteral("format"), QStringLiteral("vecto-hotkeys")}, {QStringLiteral("version"), 1},
      {QStringLiteral("name"), name}, {QStringLiteral("bindings"), entries}}).toJson(QJsonDocument::Indented);
}

QString import_hotkey_preset(const QByteArray& bytes, QString& name, HotkeyBindings& values) {
  QJsonParseError parse;
  const auto document = QJsonDocument::fromJson(bytes, &parse);
  if (parse.error != QJsonParseError::NoError || !document.isObject()) return QStringLiteral("This is not a valid hotkey preset file.");
  const auto root = document.object();
  if (root.value(QStringLiteral("format")) != QStringLiteral("vecto-hotkeys") || root.value(QStringLiteral("version")).toInt() != 1 ||
      !root.value(QStringLiteral("name")).isString() || root.value(QStringLiteral("name")).toString().trimmed().isEmpty() ||
      !root.value(QStringLiteral("bindings")).isObject()) return QStringLiteral("Choose a Vecto hotkey preset (.vecto-hotkeys.json).");
  auto next = hotkeys().preset_bindings({}, QStringLiteral("Vecto"));
  const auto entries = root.value(QStringLiteral("bindings")).toObject();
  for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
    if (!hotkeys().commands().contains(it.key())) return QStringLiteral("Unknown action in this preset: %1.").arg(it.key());
    const auto entry = it.value().toObject();
    if (!it.value().isObject() || !entry.value(QStringLiteral("key")).isString() || !entry.value(QStringLiteral("modifiers")).isArray())
      return QStringLiteral("Invalid shortcut for %1.").arg(it.key());
    HotkeyBinding value;
    const auto text = entry.value(QStringLiteral("key")).toString();
    if (!text.isEmpty()) {
      const auto sequence = QKeySequence::fromString(text, QKeySequence::PortableText);
      if (sequence.count() != 1 || sequence[0].key() == Qt::Key_unknown || sequence[0].key() == 0 || sequence[0].keyboardModifiers())
        return QStringLiteral("Invalid key for %1.").arg(it.key());
      value.key = sequence[0].key();
    }
    for (const auto& item : entry.value(QStringLiteral("modifiers")).toArray()) {
      bool found{};
      for (const auto& [text_name, flag] : modifiers) if (item.toString() == QLatin1String(text_name)) {
        value.modifiers |= flag; found = true; break;
      }
      if (!found) return QStringLiteral("Invalid modifier for %1.").arg(it.key());
    }
    const int trigger = triggers.indexOf(entry.value(QStringLiteral("input")).toString());
    if (trigger < 0) return QStringLiteral("Invalid mouse or keyboard input for %1.").arg(it.key());
    value.trigger = static_cast<HotkeyTrigger>(trigger);
    if (value.empty() && value.modifiers) return QStringLiteral("A keyboard shortcut needs a key: %1.").arg(it.key());
    next[it.key()] = value;
  }
  if (const auto error = hotkeys().validate_bindings(next); !error.isEmpty()) return error;
  name = root.value(QStringLiteral("name")).toString().trimmed();
  values = std::move(next);
  return {};
}
}  // namespace vecto::ui::windows

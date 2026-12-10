#include "hotkey_preferences.hpp"
#include "hotkey_context_menu.hpp"

#include <QtGui/QAction>
#include <QtWidgets/QApplication>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QMenu>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr auto key_modifiers = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

bool overlapping(HotkeyScope a, HotkeyScope b) {
  if (a == HotkeyScope::application || b == HotkeyScope::application || a == b) return true;
  // An open FX stage comparison takes its keys before tool keys, like the 3D modes.
  if (a == HotkeyScope::stage_preview || b == HotkeyScope::stage_preview) return false;
  // So do the 3D Tools while a 3D gizmo shows; the Fly keys, active only in Fly mode, win there.
  if (a == HotkeyScope::spatial || b == HotkeyScope::spatial) return false;
  if ((a == HotkeyScope::object_manager && b == HotkeyScope::tools) ||
      (b == HotkeyScope::object_manager && a == HotkeyScope::tools)) return true;
  // Tool keys still fire while the Node Graph has focus, so they would take its keys.
  if ((a == HotkeyScope::node_graph && b == HotkeyScope::tools) ||
      (b == HotkeyScope::node_graph && a == HotkeyScope::tools)) return true;
  const auto editing = [](HotkeyScope scope) { return scope == HotkeyScope::tools || scope == HotkeyScope::canvas; };
  const auto camera = [](HotkeyScope scope) { return scope == HotkeyScope::camera || scope == HotkeyScope::fly; };
  return (editing(a) && editing(b)) || (camera(a) && camera(b));
}

QString clean_title(QString text) { text.remove(u'&'); return text.trimmed(); }
}

QKeySequence HotkeyBinding::sequence() const {
  return key ? QKeySequence(QKeyCombination(modifiers, static_cast<Qt::Key>(key))) : QKeySequence{};
}

QString HotkeyBinding::text() const {
  if (empty()) return QStringLiteral("Unassigned");
  QString chord = sequence().toString(QKeySequence::NativeText);
  if (!key && modifiers) {
    chord = QKeySequence(QKeyCombination(modifiers, Qt::Key_F24)).toString(QKeySequence::NativeText);
    chord.remove(QStringLiteral("F24"));
    while (chord.endsWith(u'+')) chord.chop(1);
  }
  QString trigger_name;
  switch (trigger) {
    case HotkeyTrigger::key: return chord;
    case HotkeyTrigger::left_drag: trigger_name = QStringLiteral("Left drag"); break;
    case HotkeyTrigger::middle_drag: trigger_name = QStringLiteral("Middle drag"); break;
    case HotkeyTrigger::right_drag: trigger_name = QStringLiteral("Right drag"); break;
    case HotkeyTrigger::wheel: trigger_name = QStringLiteral("Wheel"); break;
  }
  return chord.isEmpty() ? trigger_name : chord + QStringLiteral(" + ") + trigger_name;
}

QString hotkey_scope_name(HotkeyScope scope) {
  switch (scope) {
    case HotkeyScope::application: return QStringLiteral("Application");
    case HotkeyScope::tools: return QStringLiteral("Editing · outside text fields");
    case HotkeyScope::canvas: return QStringLiteral("Canvas · Edit mode");
    case HotkeyScope::camera: return QStringLiteral("3D · Orbit / Fly modes");
    case HotkeyScope::fly: return QStringLiteral("3D · Fly mode");
    case HotkeyScope::object_manager: return QStringLiteral("Object Manager · when focused");
    case HotkeyScope::timeline: return QStringLiteral("Timeline · when focused");
    case HotkeyScope::stage_preview: return QStringLiteral("FX Stage Preview · while comparing A/B");
    case HotkeyScope::spatial: return QStringLiteral("3D Tools · while a 3D gizmo shows");
    case HotkeyScope::node_graph: return QStringLiteral("Node Graph · when focused");
  }
  return {};
}

HotkeyTrigger hotkey_mouse_trigger(Qt::MouseButton button) {
  if (button == Qt::LeftButton) return HotkeyTrigger::left_drag;
  if (button == Qt::MiddleButton) return HotkeyTrigger::middle_drag;
  if (button == Qt::RightButton) return HotkeyTrigger::right_drag;
  return HotkeyTrigger::key;
}

void HotkeyPreferences::add(HotkeyCommand command) {
  const auto id = command.id;
  if (commands_.contains(id)) return;
  commands_.insert(id, std::move(command));
  std::erase_if(catalog_observers_, [](const auto& observer) { return observer.lifetime.isNull(); });
  for (const auto& observer : catalog_observers_) observer.refresh();
}

HotkeyBindings HotkeyPreferences::bindings() const {
  HotkeyBindings result;
  for (const auto& command : commands_) result.insert(command.id, binding(command.id));
  return result;
}

HotkeyBinding HotkeyPreferences::binding(const QString& id) const {
  const auto preset = presets_.custom.constFind(presets_.active);
  if (preset != presets_.custom.cend()) {
    const auto custom = preset->constFind(id);
    if (custom != preset->cend()) return *custom;
  }
  const auto command = commands_.constFind(id);
  return command == commands_.cend() ? HotkeyBinding{} : command->defaults;
}

bool HotkeyPreferences::matches(const QString& id, const QKeyEvent& event, bool release) const {
  const auto value = binding(id);
  return !value.empty() && value.trigger == HotkeyTrigger::key && value.key == event.key() &&
      (release || value.modifiers == (event.modifiers() & key_modifiers));
}

bool HotkeyPreferences::held_key(const QString& id, const QKeyEvent& event) const {
  const auto value = binding(id);
  return value.key && value.trigger != HotkeyTrigger::key && value.key == event.key() &&
      value.modifiers == (event.modifiers() & key_modifiers);
}

bool HotkeyPreferences::matches_scope(HotkeyScope scope, const QKeyEvent& event) const {
  return std::ranges::any_of(commands_, [&](const HotkeyCommand& command) {
    return command.scope == scope && matches(command.id, event);
  });
}

bool HotkeyPreferences::gesture(const QString& id, HotkeyTrigger trigger,
                                Qt::KeyboardModifiers modifiers, const QSet<int>& held) const {
  const auto value = binding(id);
  return !value.empty() && value.trigger == trigger && value.modifiers == (modifiers & key_modifiers) &&
      (!value.key || held.contains(value.key));
}

QStringList HotkeyPreferences::conflicts(const QString& id, const HotkeyBinding& value,
                                        const HotkeyBindings& draft) const {
  QStringList result;
  if (value.empty() || !commands_.contains(id)) return result;
  const auto scope = commands_[id].scope;
  for (const auto& command : commands_) {
    if (command.id == id || !overlapping(scope, command.scope)) continue;
    const auto other = draft.value(command.id, binding(command.id));
    if (other.empty()) continue;
    const bool same = other == value;
    // A held gesture key must not also activate a command in the same context.
    const bool held_key = value.key && value.key == other.key && value.modifiers == other.modifiers &&
        (value.trigger == HotkeyTrigger::key || other.trigger == HotkeyTrigger::key);
    // A bare mouse gesture also matches while another gesture key is held.
    const bool mouse_overlap = value.trigger != HotkeyTrigger::key && value.trigger == other.trigger &&
        value.modifiers == other.modifiers && (!value.key || !other.key);
    if (same || held_key || mouse_overlap) result.push_back(command.id);
  }
  return result;
}

QString HotkeyPreferences::validate(const QString& id, const HotkeyBinding& value) const {
  const auto command = commands_.constFind(id);
  if (command == commands_.cend()) return QStringLiteral("Unknown command.");
  if (value.empty()) return {};
  if (value.key == Qt::Key_Escape || value.key == Qt::Key_Tab || value.key == Qt::Key_Backtab ||
      value.key == Qt::Key_Return || value.key == Qt::Key_Enter)
    return QStringLiteral("Escape, Tab and Enter are reserved for canceling, focus and confirming edits.");
  if (value.key == Qt::Key_unknown || value.key < 0 || (value.modifiers & ~key_modifiers))
    return QStringLiteral("This key cannot be used as a shortcut.");
  const auto expected = command->defaults.trigger;
  const bool drag = value.trigger >= HotkeyTrigger::left_drag && value.trigger <= HotkeyTrigger::right_drag;
  if ((expected == HotkeyTrigger::key && value.trigger != expected) ||
      (expected == HotkeyTrigger::wheel && value.trigger != expected) ||
      (expected != HotkeyTrigger::key && expected != HotkeyTrigger::wheel && !drag))
    return QStringLiteral("Choose a supported input for this navigation action.");
  if (command->scope == HotkeyScope::canvas && value.trigger == HotkeyTrigger::left_drag &&
      !value.key && !value.modifiers)
    return QStringLiteral("Add a held key or modifier to left-drag so selection and drawing stay available.");
  return {};
}

QString HotkeyPreferences::validate_bindings(const HotkeyBindings& values) const {
  for (auto it = values.cbegin(); it != values.cend(); ++it) {
    if (const auto error = validate(it.key(), it.value()); !error.isEmpty()) return error;
    if (!conflicts(it.key(), it.value(), values).isEmpty())
      return QStringLiteral("%1: %2 is already assigned to %3.").arg(commands_[it.key()].title,
          it.value().text(), commands_[conflicts(it.key(), it.value(), values).front()].title);
  }
  return {};
}

QString HotkeyPreferences::apply(const HotkeyBindings& values) {
  if (const auto error = validate_bindings(values); !error.isEmpty()) return error;
  auto state = presets_;
  customize(state, values);
  return apply_presets(state);
}

void HotkeyPreferences::observe(QObject* lifetime, std::function<void()> refresh) {
  observers_.push_back({lifetime, std::move(refresh)});
  observers_.back().refresh();
}

void HotkeyPreferences::observe_catalog(QObject* lifetime, std::function<void()> refresh) {
  catalog_observers_.push_back({lifetime, std::move(refresh)});
}

void HotkeyPreferences::bind_action(QAction* action, QString category, HotkeyScope scope) {
  if (!action || action->isSeparator() || action->menu() || action->property("hotkeyBound").toBool()) return;
  if (action->property("hotkeyExcluded").toBool()) return;
  if (action->objectName() == QStringLiteral("SetHotkeyContextAction")) return;
  // Compact menu captions can omit the parameter that the command edits.
  auto title = clean_title(action->property("hotkeyTitle").toString());
  if (title.isEmpty()) title = clean_title(action->text());
  if (title.isEmpty()) return;
  QString id = action->objectName();
  if (id.isEmpty()) id = QStringLiteral("menu:") + category + '/' + title;
  HotkeyBinding defaults;
  if (!action->shortcut().isEmpty()) {
    defaults.key = action->shortcut()[0].key(); defaults.modifiers = action->shortcut()[0].keyboardModifiers();
  }
  add({id, title, std::move(category), action->toolTip(), scope, defaults});
  action->setProperty("hotkeyBound", true);
  action->setProperty("hotkeyId", id);
  for (auto* object : action->associatedObjects())
    if (auto* button = qobject_cast<QAbstractButton*>(object)) install_hotkey_context(button, [id] { return id; });
  const auto tooltip = action->toolTip();
  observe(action, [this, action, id, tooltip] {
    const auto value = binding(id);
    action->setShortcut(value.sequence());
    action->setProperty("commandSearchShortcut", value.empty() ? QString{} : value.text());
    action->setToolTip(tooltip + (value.empty() ? QString{} : QStringLiteral(" · ") + value.text()));
  });
}

void HotkeyPreferences::bind_menu(QMenu* menu, const QString& category) {
  if (!menu || menu->property("hotkeyExcluded").toBool()) return;
  install_hotkey_menu_context(menu);
  for (auto* action : menu->actions()) {
    if (action->menu()) bind_menu(action->menu(), category + QStringLiteral(" / ") + clean_title(action->text()));
    else bind_action(action, category);
  }
}

HotkeyPreferences& hotkeys() { static HotkeyPreferences preferences; return preferences; }

bool hotkey_editor_owns_keyboard() {
  for (auto* widget = QApplication::focusWidget(); widget; widget = widget->parentWidget())
    if (widget->property("hotkeyEditor").toBool()) return true;
  return false;
}

}  // namespace vecto::ui::windows

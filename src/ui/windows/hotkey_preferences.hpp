#pragma once

#include <QtCore/QMap>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtGui/QKeyEvent>
#include <QtGui/QKeySequence>
#include <functional>
#include <vector>

class QAction;
class QMenu;

namespace vecto::ui::windows {

// `spatial`: the 3D Tools keys, which take their key before the 2D tool keys while a 3D object's
// transform gizmo is on the canvas (so one key can mean a 2D tool and a 3D tool).
enum class HotkeyScope { application, tools, canvas, camera, fly, timeline, object_manager, stage_preview, spatial, node_graph };
enum class HotkeyTrigger { key, left_drag, middle_drag, right_drag, wheel };

struct HotkeyBinding {
  int key{};
  Qt::KeyboardModifiers modifiers{};
  HotkeyTrigger trigger{HotkeyTrigger::key};
  bool operator==(const HotkeyBinding&) const = default;
  [[nodiscard]] bool empty() const { return key == 0 && trigger == HotkeyTrigger::key; }
  [[nodiscard]] QKeySequence sequence() const;
  [[nodiscard]] QString text() const;
};

struct HotkeyCommand {
  QString id, title, category, description;
  HotkeyScope scope{HotkeyScope::application};
  HotkeyBinding defaults;
};

using HotkeyBindings = QMap<QString, HotkeyBinding>;

struct HotkeyPresetState {
  QString active{QStringLiteral("Vecto")};
  // Only deviations from the immutable Vecto bindings are stored in user presets.
  QMap<QString, HotkeyBindings> custom;
  bool operator==(const HotkeyPresetState&) const = default;
};

// Interface preferences only; never part of an authored document or its history.
class HotkeyPreferences {
 public:
  HotkeyPreferences();
  [[nodiscard]] const QMap<QString, HotkeyCommand>& commands() const { return commands_; }
  [[nodiscard]] HotkeyBindings bindings() const;
  [[nodiscard]] const HotkeyPresetState& presets() const { return presets_; }
  [[nodiscard]] HotkeyBindings preset_bindings(const HotkeyPresetState& state, const QString& name) const;
  [[nodiscard]] QString unique_preset_name(const HotkeyPresetState& state, QString name) const;
  void customize(HotkeyPresetState& state, const HotkeyBindings& values) const;
  [[nodiscard]] QString validate_bindings(const HotkeyBindings& values) const;
  [[nodiscard]] QString apply_presets(const HotkeyPresetState& state);
  [[nodiscard]] HotkeyBinding binding(const QString& id) const;
  [[nodiscard]] bool matches(const QString& id, const QKeyEvent& event, bool release = false) const;
  // Whether any key command of `scope` matches `event`.
  [[nodiscard]] bool matches_scope(HotkeyScope scope, const QKeyEvent& event) const;
  // Whether `event` is the held key (and modifiers) of a key + mouse gesture such as NavigateKeyPan.
  [[nodiscard]] bool held_key(const QString& id, const QKeyEvent& event) const;
  [[nodiscard]] bool gesture(const QString& id, HotkeyTrigger trigger,
                             Qt::KeyboardModifiers modifiers, const QSet<int>& held) const;
  [[nodiscard]] QStringList conflicts(const QString& id, const HotkeyBinding& value,
                                     const HotkeyBindings& draft) const;
  [[nodiscard]] QString validate(const QString& id, const HotkeyBinding& value) const;
  [[nodiscard]] QString apply(const HotkeyBindings& values);
  void add(HotkeyCommand command);
  void bind_action(QAction* action, QString category, HotkeyScope scope = HotkeyScope::application);
  void bind_menu(QMenu* menu, const QString& category);
  void observe(QObject* lifetime, std::function<void()> refresh);
  void observe_catalog(QObject* lifetime, std::function<void()> refresh);

 private:
  QMap<QString, HotkeyCommand> commands_;
  void load_presets();
  HotkeyPresetState presets_;
  struct Observer { QPointer<QObject> lifetime; std::function<void()> refresh; };
  std::vector<Observer> observers_;
  std::vector<Observer> catalog_observers_;
};

HotkeyPreferences& hotkeys();
QString hotkey_scope_name(HotkeyScope scope);
HotkeyTrigger hotkey_mouse_trigger(Qt::MouseButton button);
bool hotkey_editor_owns_keyboard();
QByteArray export_hotkey_preset(const QString& name, const HotkeyBindings& values);
QString import_hotkey_preset(const QByteArray& bytes, QString& name, HotkeyBindings& values);

}  // namespace vecto::ui::windows

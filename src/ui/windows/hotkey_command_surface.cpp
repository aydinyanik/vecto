#include "hotkey_context_menu.hpp"
#include "hotkey_preferences.hpp"
#include <QtCore/QChildEvent>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtGui/QActionEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString label(QString text) {
  text = text.section(u'\n', 0, 0).section(u'\t', 0, 0);
  text.remove(u'&');
  return text.trimmed();
}

// "brushPanel_size" -> "Brush Panel size". Runs for every discovered control,
// so it avoids compiling a regular expression per call.
QString readable_name(const QString& name) {
  QString out;
  out.reserve(name.size() + 8);
  for (qsizetype i = 0; i < name.size(); ++i) {
    const QChar c = name[i];
    if (i > 0 && c.isUpper() && name[i - 1].isLower()) out += u' ';
    out += c == u'_' ? QChar(u' ') : c;
  }
  if (!out.isEmpty()) out[0] = out[0].toUpper();
  return out;
}

class HotkeyCommandSurface final : public QObject {
 public:
  HotkeyCommandSurface(QWidget* root, std::function<bool()> can_trigger)
      : QObject(root), root_(root), can_trigger_(std::move(can_trigger)) {
    qApp->installEventFilter(this);
    hotkeys().observe(this, [this] { rebuild_shortcuts(); });
    // Run after widget construction: names, callbacks and explicit aliases are ready.
    QTimer::singleShot(0, this, [this] {
      for (auto* widget : root_->findChildren<QWidget*>()) discover(widget);
      discover(root_);
      contexts_.clear();
      if (shortcuts_stale_) rebuild_shortcuts();
    });
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    switch (event->type()) {
      case QEvent::ChildAdded: {
        const auto* child = static_cast<QChildEvent*>(event);
        if (auto* widget = qobject_cast<QWidget*>(child->child())) schedule(widget);
        break;
      }
      case QEvent::Polish:
      case QEvent::Show:
      case QEvent::ActionAdded:
        if (auto* widget = qobject_cast<QWidget*>(watched)) schedule(widget);
        break;
      case QEvent::ShortcutOverride:
      case QEvent::KeyPress:
        return shortcut(watched, static_cast<QKeyEvent*>(event));
      default: break;
    }
    return false;
  }

 private:
  bool owned(const QWidget* widget) const {
    for (auto* parent = widget; parent; parent = parent->parentWidget()) if (parent == root_) return true;
    return false;
  }

  // What a widget passes down to its descendants. Memoized for one discovery
  // batch, so each ancestor's properties are read once rather than per descendant.
  struct Context {
    bool excluded{};
    QString category;
    const QWidget* fallback{};
  };

  Context context(const QWidget* widget) const {
    if (!widget) return {};
    if (const auto found = contexts_.constFind(widget); found != contexts_.cend()) return *found;
    Context result;
    if (widget != root_) {
      result = context(widget->parentWidget());
      // The nearest ancestor's category and name win.
      if (const auto value = widget->property("hotkeyCategory").toString(); !value.isEmpty()) result.category = value;
      if (!widget->objectName().isEmpty() && !widget->objectName().startsWith(QStringLiteral("qt_"))) result.fallback = widget;
    }
    result.excluded = result.excluded || widget->property("hotkeyEditor").toBool() ||
                      widget->property("hotkeyExcluded").toBool() ||
                      widget->objectName() == QStringLiteral("HotkeyContextMenu");
    contexts_.insert(widget, result);
    return result;
  }

  bool excluded(const QWidget* widget) const { return context(widget).excluded; }

  // Building a panel raises several events per widget: queue them cheaply and
  // discover each live widget once, with one shortcut rebuild per batch.
  void schedule(QWidget* widget) {
    if (!owned(widget)) return;
    pending_.push_back(widget);
    if (scheduled_) return;
    scheduled_ = true;
    QTimer::singleShot(0, this, [this] {
      scheduled_ = false;
      const auto pending = std::move(pending_); pending_.clear();
      QSet<const QWidget*> seen;
      for (const auto& widget : pending)
        if (widget && !seen.contains(widget) && owned(widget)) { seen.insert(widget); discover(widget); }
      contexts_.clear();
      if (shortcuts_stale_) rebuild_shortcuts();
    });
  }

  QString category(const QWidget* widget) const {
    const auto inherited = context(widget->parentWidget());
    if (!inherited.category.isEmpty()) return inherited.category;
    return inherited.fallback ? readable_name(inherited.fallback->objectName()) : QStringLiteral("Interface");
  }

  QString identity(const QAbstractButton* button, const QString& title) const {
    // Some controls share an object name for styling, but represent distinct commands.
    if (const auto id = button->property("hotkeyId").toString(); !id.isEmpty()) return id;
    if (!button->objectName().isEmpty()) return button->objectName();
    // A panel's identity survives docking/layout changes; its containing windows do not.
    QString owner = QStringLiteral("Interface");
    for (auto* parent = button->parentWidget(); parent && parent != root_; parent = parent->parentWidget()) {
      if (parent->objectName().isEmpty() || parent->objectName().startsWith(QStringLiteral("qt_"))) continue;
      owner = parent->objectName(); break;
    }
    return QStringLiteral("control:") + owner + '/' + title;
  }

  void discover(QWidget* widget) {
    if (!owned(widget) || excluded(widget)) return;
    if (auto* menu = qobject_cast<QMenu*>(widget)) {
      if (menu->objectName().startsWith(QStringLiteral("qt_"))) return;
      hotkeys().bind_menu(menu, category(menu));
    }
    if (widget->contextMenuPolicy() == Qt::ActionsContextMenu)
      for (auto* action : widget->actions()) hotkeys().bind_action(action, category(widget));
    auto* button = qobject_cast<QAbstractButton*>(widget);
    if (!button || button->property("hotkeyContextInstalled").toBool() || button->objectName().startsWith(QStringLiteral("qt_"))) return;
    if (qobject_cast<QAbstractSpinBox*>(button->parentWidget()) || qobject_cast<QComboBox*>(button->parentWidget()) ||
        qobject_cast<QLineEdit*>(button->parentWidget()) ||
        qobject_cast<QTabBar*>(button->parentWidget())) return;
    if (auto* tool = qobject_cast<QToolButton*>(button); tool && tool->defaultAction()) {
      if (tool->defaultAction()->property("hotkeyExcluded").toBool()) return;
      hotkeys().bind_action(tool->defaultAction(), category(button));
      const auto id = tool->defaultAction()->property("hotkeyId").toString();
      if (!id.isEmpty()) { install_hotkey_context(button, [id] { return id; }); return; }
    }
    auto title = label(button->accessibleName());
    if (title.isEmpty()) title = label(button->text());
    if (title.isEmpty()) title = label(button->toolTip());
    if (title.isEmpty()) title = readable_name(button->objectName());
    if (title.isEmpty()) return;
    const auto id = identity(button, title);
    hotkeys().add({id, title, category(button), button->toolTip(), HotkeyScope::application, {}});
    button->setProperty("hotkeyId", id);
    install_hotkey_context(button, [id] { return id; });
    auto& targets = buttons_[id];
    std::erase_if(targets, [](const auto& target) { return target.isNull(); });
    targets.push_back(button);
    const auto tooltip = button->toolTip().isEmpty() ? title : button->toolTip();
    hotkeys().observe(button, [button, id, tooltip] {
      const auto binding = hotkeys().binding(id);
      button->setToolTip(tooltip + (binding.empty() ? QString{} : QStringLiteral(" · ") + binding.text()));
    });
    shortcuts_stale_ = true;
  }

  void rebuild_shortcuts() {
    shortcuts_stale_ = false;
    shortcuts_.clear();
    for (auto it = buttons_.cbegin(); it != buttons_.cend(); ++it) {
      const auto value = hotkeys().binding(it.key());
      if (!value.empty()) shortcuts_.insert(value.key, it.key());
    }
  }

  bool shortcut(QObject* watched, QKeyEvent* event) {
    if (hotkey_editor_owns_keyboard() || QWidget::keyboardGrabber() || !can_trigger_()) return false;
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget) {
      auto* window = qobject_cast<QWindow*>(watched);
      auto* focus = QApplication::focusWidget();
      if (window && focus && focus->window()->windowHandle() == window) widget = focus;
    }
    if (!owned(widget)) return false;
    auto* modal = QApplication::activeModalWidget();
    auto* popup = QApplication::activePopupWidget();
    if ((modal && !owned(modal)) || (popup && !owned(popup))) return false;
    const bool timeline_focus = [&] {
      for (auto* parent = widget; parent; parent = parent->parentWidget())
        if (parent->objectName() == QStringLiteral("timelinePanel")) return true;
      return false;
    }();
    // A focused Node Graph keeps Ctrl+D for its own Duplicate (the window claims it).
    if (event->key() == Qt::Key_D && event->modifiers() == Qt::ControlModifier)
      for (auto* parent = widget; parent; parent = parent->parentWidget())
        if (parent->objectName() == QStringLiteral("nodeGraphCanvas")) return false;
    const auto ids = shortcuts_.values(event->key());
    for (const auto& id : ids) {
      if (!hotkeys().matches(id, *event)) continue;
      const auto scope = hotkeys().commands().value(id).scope;
      if (scope == HotkeyScope::object_manager) continue;
      if (scope == HotkeyScope::timeline && !timeline_focus) continue;
      if (scope == HotkeyScope::tools && timeline_focus && hotkeys().matches_scope(HotkeyScope::timeline, *event)) continue;
      for (const auto& button : buttons_.value(id)) {
        if (!button || !button->isVisible() || !button->isEnabled()) continue;
        if (modal && button != modal && !modal->isAncestorOf(button)) continue;
        if (popup && button != popup && !popup->isAncestorOf(button)) continue;
        event->accept();
        if (event->type() == QEvent::KeyPress && !event->isAutoRepeat()) {
          const auto previous = button->property("hotkeyInvocation");
          button->setProperty("hotkeyInvocation", true);
          button->click();
          if (button) button->setProperty("hotkeyInvocation", previous);
        }
        return true;
      }
    }
    return false;
  }

  QWidget* root_;
  std::function<bool()> can_trigger_;
  QMap<QString, std::vector<QPointer<QAbstractButton>>> buttons_;
  QMultiMap<int, QString> shortcuts_;
  std::vector<QPointer<QWidget>> pending_;
  mutable QHash<const QWidget*, Context> contexts_;
  bool scheduled_{}, shortcuts_stale_{};
};
}

void install_hotkey_command_surface(QWidget* root, std::function<bool()> can_trigger) {
  new HotkeyCommandSurface(root, std::move(can_trigger));
}
}  // namespace vecto::ui::windows

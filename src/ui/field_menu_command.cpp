#include "field_menu_command.hpp"
#include <memory>
#include <vector>

namespace vecto::ui::detail {

QWidget* field_menu_editor(QWidget* widget) {
  // A spin box's child line edit must finish through the spin box's owner.
  for (auto* parent = widget; parent; parent = parent->parentWidget())
    if (qobject_cast<QAbstractSpinBox*>(parent)) return parent;
  return qobject_cast<QLineEdit*>(widget);
}

void finish_field_menu_edit(QWidget* widget) {
  if (QPointer<QAbstractSpinBox> spin = qobject_cast<QAbstractSpinBox*>(widget)) {
    if (auto* text = spin->findChild<QLineEdit*>(); text && !text->isReadOnly())
      spin->interpretText();
    if (spin) Q_EMIT spin->editingFinished();
  } else if (auto* text = qobject_cast<QLineEdit*>(widget);
             text && text->isModified() && text->hasAcceptableInput()) {
    Q_EMIT text->editingFinished();
  }
}

}  // namespace vecto::ui::detail

namespace vecto::ui {
namespace {
constexpr auto pending_property = "vectoFieldMenuCommands";
struct CommandLease final {
  std::vector<QPointer<QWidget>> parents;
  explicit CommandLease(QWidget* field) {
    for (auto* parent = field; parent; parent = parent->parentWidget()) {
      parents.emplace_back(parent);
      parent->setProperty(pending_property, parent->property(pending_property).toInt() + 1);
    }
  }
  ~CommandLease() {
    for (const auto& parent : parents) if (parent)
      parent->setProperty(pending_property, parent->property(pending_property).toInt() - 1);
  }
};
}
bool field_menu_command_pending(const QWidget* root) {
  return root && root->property(pending_property).toInt() != 0;
}

void run_field_menu_command(QWidget* field, QObject* receiver,
                                   std::function<void()> command) {
  QTimer::singleShot(0, receiver,
      [field = QPointer<QWidget>(field), receiver = QPointer<QObject>(receiver),
       lease = std::make_shared<CommandLease>(field), command = std::move(command)] {
    (void)lease;
    if (!field || !receiver) return;
    // A different numeric/text field may retain focus when a checkbox, combo or
    // custom surface opens its menu. Complete it as well as the originating field.
    QPointer<QWidget> focused = detail::field_menu_editor(QApplication::focusWidget());
    // Popup activation can leave the application without an active window. The
    // originating window still remembers its editor and its pending typed value.
    if (!focused) focused = detail::field_menu_editor(field->window()->focusWidget());
    const QPointer<QWidget> origin = detail::field_menu_editor(field);
    if (focused) detail::finish_field_menu_edit(focused);
    if (!field || !receiver) return; // Completion may rebuild the inspector.
    if (origin && origin != focused) detail::finish_field_menu_edit(origin);
    if (field && receiver) command();
  });
}

}  // namespace vecto::ui

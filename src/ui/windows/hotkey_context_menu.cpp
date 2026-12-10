#include "hotkey_context_menu.hpp"
#include "window_header.hpp"
#include "hotkey_edit_controls.hpp"
#include "product_dialog.hpp"
#include "property_reset.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QDialog>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
void edit_hotkey(QWidget* parent, const QString& id) {
  if (!hotkeys().commands().contains(id)) return;
  const auto command = hotkeys().commands().value(id);
  QDialog dialog(parent); dialog.setObjectName(QStringLiteral("HotkeyAssignmentDialog"));
  dialog.setProperty("hotkeyEditor", true); dialog.setWindowTitle(QStringLiteral("Set Shortcut — ") + command.title);
  dialog.setWindowFlag(Qt::WindowContextHelpButtonHint, false); dialog.resize(520, 150);
  auto* layout = new QVBoxLayout(&dialog);
  auto* title = new QLabel(command.title + QStringLiteral(" · ") + hotkey_scope_name(command.scope), &dialog);
  title->setWordWrap(true); layout->addWidget(title);
  auto value = hotkeys().binding(id);
  auto* editor = new HotkeyEditControls(&dialog); editor->set_command(id, value); layout->addWidget(editor);
  auto* feedback = new QLabel(&dialog); feedback->setWordWrap(true); feedback->hide(); layout->addWidget(feedback);
  auto* note = new QLabel(QStringLiteral("Editing Vecto creates a custom preset. Manage presets in Settings → Hotkeys."), &dialog);
  note->setWordWrap(true); layout->addWidget(note);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  buttons->button(QDialogButtonBox::Save)->setObjectName(QStringLiteral("SaveHotkey"));
  for (auto* button : buttons->buttons()) button->setIcon({});
  layout->addWidget(buttons);
  editor->proposed = [&](HotkeyBinding proposal) { value = proposal; editor->set_command(id, value); feedback->hide(); };
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    if (const auto error = hotkeys().validate(id, value); !error.isEmpty()) { feedback->setText(error); feedback->show(); return; }
    auto values = hotkeys().bindings(); const auto conflicts = hotkeys().conflicts(id, value, values);
    if (!conflicts.isEmpty()) {
      QStringList names; for (const auto& other : conflicts) names.push_back(hotkeys().commands().value(other).title);
      ProductDialog question(&dialog, QStringLiteral("Replace Shortcut?"),
          QStringLiteral("%1 is already assigned to %2. Replace it with %3?\n\nThe previous assignment will be cleared.")
              .arg(value.text(), names.join(QStringLiteral(", ")), command.title),
          DialogTone::warning);
      question.setObjectName(QStringLiteral("HotkeyReplaceConfirmation"));
      auto* replace = question.add_button(QStringLiteral("Replace"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
      replace->setObjectName(QStringLiteral("ReplaceHotkey"));
      question.set_default_button(question.add_cancel_button());
      if (question.exec() != QDialog::Accepted) return;
      for (const auto& other : conflicts) values[other] = {};
    }
    values[id] = value;
    const auto error = hotkeys().apply(values);
    if (error.isEmpty()) dialog.accept(); else { feedback->setText(error); feedback->show(); }
  });
  QTimer::singleShot(0, editor, [editor] { editor->start_recording(); });
  install_title_bar(dialog, {}, true);
  dialog.exec();
}

namespace {
class HotkeyContext final : public QObject {
 public:
  HotkeyContext(QWidget* target, std::function<QString()> command) : QObject(target), target_(target), command_(std::move(command)) {
    target->installEventFilter(this);
  }
  void set_command(std::function<QString()> command) { command_ = std::move(command); }
 protected:
  bool eventFilter(QObject*, QEvent* event) override {
    QPoint point, global;
    if (event->type() == QEvent::ContextMenu) {
      auto* context = static_cast<QContextMenuEvent*>(event); point = context->pos(); global = context->globalPos();
    } else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
      auto* mouse = static_cast<QMouseEvent*>(event); if (mouse->button() != Qt::RightButton) return false;
      point = mouse->position().toPoint(); global = mouse->globalPosition().toPoint();
      if (event->type() == QEvent::MouseButtonPress) return !command_at(point).isEmpty();
    } else return false;
    const auto id = command_at(point); if (id.isEmpty()) return false;
    if (popup_ && !popup_->isVisible()) popup_.clear();
    if (popup_ || pending_context_) return true;
    if (!qobject_cast<QMenu*>(target_) && target_->contextMenuPolicy() == Qt::CustomContextMenu) {
      pending_context_ = true;
      const QPointer<QWidget> previous_popup = QApplication::activePopupWidget();
      QTimer::singleShot(0, this, [this, id, global, previous_popup] {
        pending_context_ = false;
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget()); menu && menu != previous_popup) {
          popup_ = menu; append_action(menu, id); menu->adjustSize();
        } else show_popup(id, global);
      });
      target_->customContextMenuRequested(point);
    } else show_popup(id, global);
    event->accept(); return true;
  }
 private:
  void show_popup(const QString& id, QPoint global) {
    auto* field = qobject_cast<QLineEdit*>(target_);
    auto* popup = field ? field->createStandardContextMenu() : new QMenu(target_);
    popup->setParent(target_, popup->windowFlags()); popup_ = popup;
    popup->setObjectName(QStringLiteral("HotkeyContextMenu")); popup->setAttribute(Qt::WA_DeleteOnClose);
    if (!field && target_->contextMenuPolicy() == Qt::ActionsContextMenu) popup->addActions(target_->actions());
    append_property_reset(*popup, target_);
    append_action(popup, id);
    popup->popup(global);
  }
  void append_action(QMenu* popup, const QString& id) {
    if (popup->findChild<QAction*>(QStringLiteral("SetHotkeyContextAction"))) return;
    if (!popup->actions().isEmpty()) popup->addSeparator();
    auto* edit = popup->addAction(QStringLiteral("Set shortcut…")); edit->setObjectName(QStringLiteral("SetHotkeyContextAction"));
    const auto shortcut = hotkeys().binding(id); if (!shortcut.empty()) edit->setText(QStringLiteral("Set shortcut…  (%1)").arg(shortcut.text()));
    QObject::connect(edit, &QAction::triggered, target_, [this, id] {
      QWidget* owner = target_;
      while (owner->parentWidget() && (qobject_cast<QMenu*>(owner) || owner->isWindow() == false)) owner = owner->parentWidget();
      // Close the original menu chain before the recorder takes keyboard focus.
      for (QWidget* widget = target_; widget; widget = widget->parentWidget()) if (auto* menu = qobject_cast<QMenu*>(widget)) menu->hide();
      QTimer::singleShot(0, owner, [owner, id] { edit_hotkey(owner, id); });
    });
  }
  QString command_at(QPoint point) const {
    const auto* menu = qobject_cast<QMenu*>(target_);
    const auto* action = menu ? menu->actionAt(point) : nullptr;
    const auto id = menu ? (action && !action->isSeparator() && !action->menu() ? action->property("hotkeyId").toString() : QString{}) : command_();
    return hotkeys().commands().contains(id) ? id : QString{};
  }
  QWidget* target_;
  std::function<QString()> command_;
  QPointer<QMenu> popup_;
  bool pending_context_{};
};
}

void install_hotkey_context(QWidget* widget, std::function<QString()> command) {
  if (!widget) return;
  if (widget->property("hotkeyContextInstalled").toBool()) {
    for (auto* child : widget->children()) if (auto* context = dynamic_cast<HotkeyContext*>(child)) {
      context->set_command(std::move(command)); return;
    }
  }
  widget->setProperty("hotkeyContextInstalled", true);
  new HotkeyContext(widget, std::move(command));
}
void install_hotkey_menu_context(QMenu* menu) { install_hotkey_context(menu, [] { return QString{}; }); }
}  // namespace vecto::ui::windows

#include "property_reset.hpp"
#include "attribute_help.hpp"

namespace vecto::ui::windows {

PropertyReset::PropertyReset(QWidget* field, std::function<void()> reset)
  : QObject(field), field_(field), reset_(std::move(reset)) {
  field_->installEventFilter(this);
  field_->setProperty("hasPropertyReset", true);
  bind_attribute_help(field);
}

void PropertyReset::setReset(std::function<void()> reset) { reset_ = std::move(reset); }

void PropertyReset::setMenuExtras(std::function<void(QMenu&)> extras) { extras_ = std::move(extras); }

bool PropertyReset::eventFilter(QObject*, QEvent* event) {
  if (event->type() != QEvent::ContextMenu) return false;
  auto* request = static_cast<QContextMenuEvent*>(event);
  // Committing may rebuild the inspector and delete both field and menu.
  // Qt guards exec() internally; do not retain a second owning pointer.
  QPointer<QMenu> menu;
  if (auto* line = qobject_cast<QLineEdit*>(field_)) {
    menu = line->createStandardContextMenu();
    menu->setParent(field_, menu->windowFlags());
    menu->addSeparator();
  } else menu = new QMenu(field_);
  appendActions(*menu);
  if (menu->actions().isEmpty()) { delete menu.data(); return false; }
  menu->exec(request->reason() == QContextMenuEvent::Keyboard
      ? field_->mapToGlobal(field_->rect().center()) : request->globalPos());
  delete menu.data();
  return true;
}

void PropertyReset::appendActions(QMenu& menu) {
  if (menu.findChild<QAction*>(QStringLiteral("resetToDefault"))) return;
  if (reset_) {
    auto* action = menu.addAction(QStringLiteral("Reset to Default"));
    action->setObjectName(QStringLiteral("resetToDefault"));
    action->setEnabled(field_->isEnabled());
    connect(action, &QAction::triggered, this, [this, reset = reset_] {
      ui::run_field_menu_command(field_, this, reset);
    });
  }
  if (extras_) extras_(menu);
}

void append_property_reset(QMenu& menu, QWidget* field) {
  for (auto* child : field->children())
    if (auto* binding = dynamic_cast<PropertyReset*>(child)) { binding->appendActions(menu); return; }
}

void bind_property_reset(QWidget* field, std::function<void()> reset) {
  for (auto* child : field->children()) {
    if (auto* binding = dynamic_cast<PropertyReset*>(child)) {
      binding->setReset(std::move(reset));
      return;
    }
  }
  new PropertyReset(field, std::move(reset));
}

void bind_property_menu_extras(QWidget* field, std::function<void(QMenu&)> extras) {
  for (auto* child : field->children()) {
    if (auto* binding = dynamic_cast<PropertyReset*>(child)) {
      binding->setMenuExtras(std::move(extras));
      return;
    }
  }
  (new PropertyReset(field, {}))->setMenuExtras(std::move(extras));
}

void bind_text_default(QLineEdit* field, QString value) {
  bind_property_default(field, std::move(value), [field = QPointer<QLineEdit>(field)](const QString& next) {
    if (!field) return;
    field->setText(next);
    if (field) Q_EMIT field->editingFinished();
  });
}

void bind_combo_default(QComboBox* combo, int index) {
  const QVariant data = combo->itemData(index);
  bind_property_default(combo, data, [combo = QPointer<QComboBox>(combo), index](const QVariant& value) {
    if (!combo) return;
    const int resolved = value.isValid() ? combo->findData(value) : index;
    if (resolved < 0 || resolved >= combo->count()) return;
    const bool unchanged = combo->currentIndex() == resolved;
    combo->setCurrentIndex(resolved);
    // A mixed-value surface may already display the default index. Reset is
    // still an explicit edit for consumers of currentIndexChanged.
    if (combo && unchanged) Q_EMIT combo->currentIndexChanged(resolved);
    if (combo) Q_EMIT combo->activated(resolved);
  });
}

void bind_check_default(QCheckBox* box, bool checked) {
  bind_property_default(box, checked, [box = QPointer<QCheckBox>(box)](bool checked) {
    if (!box) return;
    const auto state = checked ? Qt::Checked : Qt::Unchecked;
    const bool unchanged = box->checkState() == state;
    box->setCheckState(state);
    if (box && unchanged) Q_EMIT box->checkStateChanged(state);
    if (box && unchanged) Q_EMIT box->toggled(checked);
    if (box) Q_EMIT box->clicked(checked);
  });
}

void initialize_property(QLineEdit* field, QString value) {
  const QSignalBlocker block(field);
  field->setText(value); bind_text_default(field, std::move(value));
}

void initialize_property(QCheckBox* field, bool value) {
  const QSignalBlocker block(field);
  field->setChecked(value); bind_check_default(field, value);
}

void initialize_property(QComboBox* field, int index) {
  const QSignalBlocker block(field);
  field->setCurrentIndex(index); bind_combo_default(field, index);
}

}  // namespace vecto::ui::windows

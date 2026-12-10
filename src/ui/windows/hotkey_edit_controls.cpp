#include "hotkey_edit_controls.hpp"
#include "hotkey_recorder.hpp"
#include "ui_icons.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>

namespace vecto::ui::windows {
HotkeyEditControls::HotkeyEditControls(QWidget* parent) : QWidget(parent) {
  layout_ = new QBoxLayout(QBoxLayout::LeftToRight, this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(6);
  auto* inputs = new QHBoxLayout; inputs->setSpacing(6);
  trigger_ = new QComboBox(this); trigger_->setObjectName(QStringLiteral("HotkeyGesture"));
  trigger_->setAccessibleName(QStringLiteral("Mouse gesture"));
  inputs->addWidget(trigger_);
  recorder_ = new HotkeyRecorder(this); inputs->addWidget(recorder_, 1);
  layout_->addLayout(inputs, 1);
  auto* buttons = new QHBoxLayout; buttons->setSpacing(6);
  const auto button = [&](const char* text, const char* name) {
    auto* result = new QPushButton(QString::fromLatin1(text), this);
    result->setObjectName(QString::fromLatin1(name)); result->setAutoDefault(false); buttons->addWidget(result); return result;
  };
  clear_ = button("Clear", "ClearHotkey");
  clear_->setIcon(ui_icon(u"x")); clear_->setAccessibleName(QStringLiteral("Clear shortcut"));
  clear_->setToolTip(QStringLiteral("Remove this action’s shortcut"));
  reset_ = button("Reset", "ResetHotkey"); reset_->setToolTip(QStringLiteral("Restore this action’s Vecto shortcut"));
  reset_->setIcon(ui_icon(u"undo-2")); reset_->setAccessibleName(QStringLiteral("Reset shortcut"));
  no_hold_ = button("Clear hold", "ClearHotkeyHold");
  no_hold_->setIcon(ui_icon(u"unlink")); no_hold_->setAccessibleName(QStringLiteral("Clear held key"));
  no_hold_->setToolTip(QStringLiteral("Use the mouse gesture without a held key or modifier"));
  layout_->addLayout(buttons);
  recorder_->recorded = [this](int key, Qt::KeyboardModifiers mods) {
    if (proposed) proposed({key, mods, static_cast<HotkeyTrigger>(trigger_->currentData().toInt())});
  };
  connect(trigger_, &QComboBox::currentIndexChanged, this, [this] {
    auto value = value_; value.trigger = static_cast<HotkeyTrigger>(trigger_->currentData().toInt());
    if (proposed) proposed(value);
  });
  connect(clear_, &QPushButton::clicked, this, [this] { if (proposed) proposed({}); });
  connect(reset_, &QPushButton::clicked, this, [this] { if (proposed) proposed(hotkeys().commands().value(id_).defaults); });
  connect(no_hold_, &QPushButton::clicked, this, [this] {
    if (proposed) proposed({0, {}, static_cast<HotkeyTrigger>(trigger_->currentData().toInt())});
  });
}

void HotkeyEditControls::set_command(const QString& id, HotkeyBinding value) {
  id_ = id; value_ = value;
  setEnabled(!id.isEmpty());
  if (id.isEmpty()) return;
  const auto command = hotkeys().commands().value(id);
  const auto type = command.defaults.trigger;
  const QSignalBlocker block(trigger_);
  trigger_->clear();
  if (type == HotkeyTrigger::key) trigger_->addItem(QStringLiteral("Key press"), static_cast<int>(type));
  else if (type == HotkeyTrigger::wheel) trigger_->addItem(QStringLiteral("Wheel"), static_cast<int>(type));
  else {
    trigger_->addItem(QStringLiteral("Left drag"), static_cast<int>(HotkeyTrigger::left_drag));
    trigger_->addItem(QStringLiteral("Middle drag"), static_cast<int>(HotkeyTrigger::middle_drag));
    trigger_->addItem(QStringLiteral("Right drag"), static_cast<int>(HotkeyTrigger::right_drag));
  }
  trigger_->setCurrentIndex(trigger_->findData(static_cast<int>(value.empty() ? type : value.trigger)));
  trigger_->setVisible(type != HotkeyTrigger::key); no_hold_->setVisible(type != HotkeyTrigger::key);
  recorder_->set_binding(value, type != HotkeyTrigger::key);
  clear_->setEnabled(!value.empty()); reset_->setEnabled(value != command.defaults);
  update_compact_controls();
}

void HotkeyEditControls::start_recording() { recorder_->start_recording(); }
void HotkeyEditControls::update_compact_controls() {
  const bool compact = width() < 500;
  clear_->setText(compact ? QString{} : QStringLiteral("Clear"));
  reset_->setText(compact ? QString{} : QStringLiteral("Reset"));
  no_hold_->setText(compact ? QString{} : QStringLiteral("Clear hold"));
  for (auto* button : {clear_, reset_, no_hold_}) {
    button->setMinimumWidth(compact ? 28 : 0);
    button->setMaximumWidth(compact ? 32 : QWIDGETSIZE_MAX);
  }
}
void HotkeyEditControls::resizeEvent(QResizeEvent* event) {
  update_compact_controls();
  QWidget::resizeEvent(event);
}
}  // namespace vecto::ui::windows

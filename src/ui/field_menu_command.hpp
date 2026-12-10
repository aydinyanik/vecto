#pragma once

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>
#include <functional>
#include <utility>

namespace vecto::ui {
namespace detail {
QWidget* field_menu_editor(QWidget* widget);

void finish_field_menu_edit(QWidget* widget);
} // namespace detail

// Use for authored-field menu commands, including Reset and Animation actions.
// Popup dismissal can restore focus and reopen an inspector transaction. Finish
// through the ordinary field owner AFTER that restoration, never by committing
// an arbitrary Editor transaction. The receiver must outlive the menu itself.
void run_field_menu_command(QWidget* field, QObject* receiver,
                                    std::function<void()> command);
// Ephemeral editors retain their binding while a queued menu command owns it.
bool field_menu_command_pending(const QWidget* root);
} // namespace vecto::ui

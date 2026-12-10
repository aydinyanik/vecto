#pragma once
#include "../field_menu_command.hpp"
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtWidgets/QLineEdit>
#include <QtGui/QContextMenuEvent>
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <functional>

namespace vecto::ui::windows {
// Bind to authored defaults at construction, never to a refreshed/mixed value.
class PropertyReset final : public QObject {
 public:
  PropertyReset(QWidget* field, std::function<void()> reset);
  void setReset(std::function<void()> reset);
  // Extra entries placed after Reset to Default (e.g. SWATCH-001 Make Unique).
  void setMenuExtras(std::function<void(QMenu&)> extras);
  void appendActions(QMenu& menu);
 protected:
  bool eventFilter(QObject*, QEvent* event) override;
 private:
  QWidget* field_;
  std::function<void()> reset_;
  std::function<void(QMenu&)> extras_;
};
void bind_property_reset(QWidget* field, std::function<void()> reset);
void append_property_reset(QMenu& menu, QWidget* field);
void bind_property_menu_extras(QWidget* field, std::function<void(QMenu&)> extras);

// A field declares its value and its ordinary submit operation once. Refreshes
// only change the displayed value; they never change this retained default.
template <typename T, typename Submit>
inline void bind_property_default(QWidget* field, T value, Submit submit) {
  bind_property_reset(field, [value = std::move(value), submit = std::move(submit)] {
    submit(value);
  });
}
void bind_text_default(QLineEdit* field, QString value);
void bind_combo_default(QComboBox* combo, int index);
void bind_check_default(QCheckBox* box, bool checked);
// Construction-time initialization. Later setText/setChecked/setCurrentIndex
// refreshes do not replace the stored default or install another menu.
void initialize_property(QLineEdit* field, QString value);
void initialize_property(QCheckBox* field, bool value);
void initialize_property(QComboBox* field, int index);
} // namespace vecto::ui::windows

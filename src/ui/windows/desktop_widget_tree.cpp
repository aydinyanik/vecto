// Harness-only: writes the window's widget tree, one widget per line, the Tab
// focus order, then every menu's actions, so a restructuring of the shell can be
// compared against the previous build.
#include "desktop_harness_entry.hpp"

#include <QtCore/QSaveFile>
#include <QtGui/QAction>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>

#include <algorithm>

namespace vecto_desktop {

bool harness_write_widget_tree(const QWidget& window, const QString& file) {
  QStringList lines;
  const auto widgets = window.findChildren<QWidget*>();
  lines.reserve(widgets.size());
  const auto clean = [](QString text) { return text.replace(u'\n', u' ').replace(u'\t', u' '); };
  for (const auto* widget : widgets) {
    if (widget->isWindow()) continue;
    const QRect geometry(widget->mapTo(&window, QPoint{}), widget->size());
    QString text;
    if (const auto* button = qobject_cast<const QAbstractButton*>(widget)) {
      text = button->text() + (!button->isCheckable() ? QString{} : button->isChecked() ? QStringLiteral(" [x]") : QStringLiteral(" [ ]"));
    } else if (const auto* label = qobject_cast<const QLabel*>(widget)) {
      text = label->text();
    } else if (const auto* edit = qobject_cast<const QLineEdit*>(widget)) {
      text = edit->text();
    } else if (const auto* combo = qobject_cast<const QComboBox*>(widget)) {
      text = combo->currentText() + QStringLiteral(" (%1)").arg(combo->count());
    } else if (const auto* spin = qobject_cast<const QAbstractSpinBox*>(widget)) {
      text = spin->text();
    }
    lines.push_back(QStringLiteral("%1\t%2\t%3,%4 %5x%6\t%7%8\t%9\t%10\t%11")
        .arg(QString::fromLatin1(widget->metaObject()->className()), widget->objectName())
        .arg(geometry.x()).arg(geometry.y()).arg(geometry.width()).arg(geometry.height())
        .arg(widget->isVisibleTo(&window) ? QStringLiteral("visible") : QStringLiteral("hidden"),
             widget->isEnabled() ? QString{} : QStringLiteral(" disabled"))
        .arg(clean(text), clean(widget->toolTip()), clean(widget->accessibleName())));
  }
  std::ranges::sort(lines);
  // Tab order: the focus chain's widgets that take Tab focus, in chain order.
  int position = 0;
  for (auto* widget = window.nextInFocusChain(); widget && widget != &window; widget = widget->nextInFocusChain()) {
    if ((widget->focusPolicy() & Qt::TabFocus) != Qt::TabFocus || !window.isAncestorOf(widget)) continue;
    lines.push_back(QStringLiteral("~tab %1\t%2\t%3\t%4")
        .arg(position++, 5, 10, QLatin1Char('0'))
        .arg(QString::fromLatin1(widget->metaObject()->className()), widget->objectName(), clean(widget->accessibleName())));
  }
  // Menus: each menu's actions in order, keyed by the menu's parent chain and sorted by it.
  QStringList menus;
  for (const auto* menu : window.findChildren<QMenu*>()) {
    QStringList path;
    for (const QObject* object = menu; object && object != &window; object = object->parent()) {
      const auto* owner = qobject_cast<const QMenu*>(object);
      path.prepend(owner && !owner->title().isEmpty() ? owner->title() : QString::fromLatin1(object->metaObject()->className()) +
                   QStringLiteral(":") + object->objectName());
    }
    QStringList block{QStringLiteral("~menu ") + path.join(QStringLiteral(" > "))};
    for (const auto* action : menu->actions()) {
      block.push_back(QStringLiteral("~menu   %1\t%2\t%3\t%4%5%6\t%7")
          .arg(action->isSeparator() ? QStringLiteral("----") : clean(action->text()), action->objectName(),
               action->shortcut().toString())
          .arg(action->isEnabled() ? QString{} : QStringLiteral("disabled "),
               action->isCheckable() ? (action->isChecked() ? QStringLiteral("[x] ") : QStringLiteral("[ ] ")) : QString{},
               action->menu() ? QStringLiteral("submenu") : QString{}, clean(action->toolTip())));
    }
    menus.push_back(block.join(u'\n'));
  }
  std::ranges::sort(menus);
  lines.append(menus);
  QSaveFile output(file);
  if (!output.open(QIODevice::WriteOnly)) return false;
  output.write(lines.join(u'\n').toUtf8());
  output.write("\n");
  return output.commit();
}

}  // namespace vecto_desktop

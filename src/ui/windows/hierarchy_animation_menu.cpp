#include "hierarchy_animation_menu.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

void HierarchyAnimationMenu::paintEvent(QPaintEvent* event) {
  QMenu::paintEvent(event);
  QPainter painter(this);
  const auto info = ui_icon_pixmap(u"info", {16, 16}, QByteArrayLiteral("#D48643"), devicePixelRatioF());
  for (auto* action : actions()) {
    if (action->isEnabled()) continue;
    const auto row = actionGeometry(action);
    // Use the shared menu's existing trailing padding, not its leading icon column.
    painter.drawPixmap(QPoint{row.right() - 23, row.center().y() - 8}, info);
  }
}

std::optional<core::HierarchyAnimationMode> choose_hierarchy_animation(
    QWidget* parent, const core::HierarchyAnimationChoices& choices) {
  std::optional<core::HierarchyAnimationMode> result;
  QEventLoop loop;
  QPointer<QMenu> menu = new HierarchyAnimationMenu(parent);
  menu->setObjectName(QStringLiteral("HierarchyAnimationMenu"));
  menu->setAccessibleName(QStringLiteral("Animation when parenting"));
  menu->setToolTipsVisible(true);
  menu->setPalette(product_palette());
  menu->setStyleSheet(product_theme());
  const std::array<const char*, 4> labels{
      "Preserve Current and Parent", "Keep Local Animation",
      "Move Animation to Parent", "Preserve World Motion"};
  const std::array<const char*, 4> descriptions{
      "Keep the current world pose with a fixed compensation around the original local curves.",
      "Keep the original local transform and curves; the current world pose may change.",
      "Transfer complete transform tracks and input space to the new parent; make the child identity.",
      "Preserve continuous transform motion using an exact time-independent parent-space conversion."};
  for (std::size_t index = 0; index < labels.size(); ++index) {
    auto* action = menu->addAction(QString::fromLatin1(labels[index]));
    action->setEnabled(choices.disabled_reason[index].empty());
    action->setToolTip(action->isEnabled() ? QString::fromLatin1(descriptions[index])
                                         : QString::fromStdString(choices.disabled_reason[index]));
    action->setStatusTip(action->toolTip());
    QObject::connect(action, &QAction::triggered, &loop, [&, index] {
      result = static_cast<core::HierarchyAnimationMode>(index);
    });
  }
  menu->setDefaultAction(menu->actions().front());
  QObject::connect(menu, &QMenu::aboutToHide, &loop, &QEventLoop::quit);
  QObject::connect(menu, &QObject::destroyed, &loop, &QEventLoop::quit);
  const auto position = vecto::ui::TabletInput::cursor_position();
  // Let the initiating creation menu or drop event finish its popup transition.
  QTimer::singleShot(0, &loop, [menu, position] {
    if (!menu) return;
    menu->popup(position);
    menu->setActiveAction(menu->actions().front());
  });
  loop.exec();
  if (menu) delete menu.data();
  return result;
}

}  // namespace vecto::ui::windows

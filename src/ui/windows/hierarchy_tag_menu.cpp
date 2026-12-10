#include "hierarchy_tag_menu.hpp"
#include "attribute_tooltips.hpp"
#include <QtWidgets/QMenu>
namespace vecto::ui::windows {
void run_hierarchy_tag_menu(QWidget* parent, QPoint global, bool effect, int effect_count, bool component,
    const std::function<void(QMenu&)>& populate, const std::function<void()>& remove) {
  QMenu menu(parent);
  menu.setObjectName(QStringLiteral("HierarchyTagContextMenu"));
  populate(menu);
  const auto label = !effect ? QStringLiteral("Delete Tag")
      : effect_count > 1 ? QStringLiteral("Delete %1 Effects").arg(effect_count)
                         : QStringLiteral("Delete Effect");
  auto* action = menu.addAction(label);
  action->setObjectName(QStringLiteral("DeleteHierarchyTag"));
  if (component) action->setToolTip(attribute_tooltip(QStringLiteral("surface_material_tag.remove")));
  QObject::connect(action, &QAction::triggered, &menu, remove);
  menu.exec(global);
}
}

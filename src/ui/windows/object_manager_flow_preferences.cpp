#include "object_manager_flow_preferences.hpp"
#include "application_settings.hpp"
#include "hierarchy_tree.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QSettings>

namespace vecto::ui::windows {
namespace {
constexpr auto preference_key = "interface/objectManagerFlow";
constexpr auto object_name = "objectManagerFlowPreferences";
}
ObjectManagerFlowPreferences::ObjectManagerFlowPreferences(QObject* parent) : QObject(parent) {
  setObjectName(QString::fromLatin1(object_name));
  auto settings = application_settings();
  // Bottom to top unless the user chose Top to bottom.
  if (settings.value(QString::fromLatin1(preference_key)).toString() == QStringLiteral("top-down"))
    flow_ = HierarchyFlow::top_down;
}
bool ObjectManagerFlowPreferences::set_flow(HierarchyFlow flow) {
  if (flow != HierarchyFlow::top_down && flow != HierarchyFlow::bottom_up) return false;
  if (flow_ == flow) return true;
  auto settings = application_settings();
  settings.setValue(QString::fromLatin1(preference_key),
      flow == HierarchyFlow::bottom_up ? QStringLiteral("bottom-up") : QStringLiteral("top-down"));
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  flow_ = flow;
  emit changed();
  return true;
}
ObjectManagerFlowPreferences& object_manager_flow_preferences() {
  auto* app = QCoreApplication::instance();
  Q_ASSERT(app);
  auto* preferences = app->findChild<ObjectManagerFlowPreferences*>(QString::fromLatin1(object_name), Qt::FindDirectChildrenOnly);
  if (!preferences) preferences = new ObjectManagerFlowPreferences(app);
  return *preferences;
}
HierarchyFlow hierarchy_flow() { return object_manager_flow_preferences().flow(); }
std::size_t hierarchy_drop_index(std::size_t sibling, bool above) {
  return sibling + (above == (hierarchy_flow() == HierarchyFlow::bottom_up) ? 1 : 0);
}
std::size_t hierarchy_empty_drop_index(std::size_t count) {
  return hierarchy_flow() == HierarchyFlow::bottom_up ? 0 : count;
}
void bind_hierarchy_flow(HierarchyTree& tree) {
  QObject::connect(&object_manager_flow_preferences(), &ObjectManagerFlowPreferences::changed, &tree, [&tree] {
    tree.hierarchyModel().refresh_all();
    tree.syncRows();
    if (tree.currentIndex().isValid()) tree.scrollTo(tree.currentIndex(), QAbstractItemView::EnsureVisible);
  });
}
}  // namespace vecto::ui::windows

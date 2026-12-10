#include "node_graph_preferences.hpp"
#include "application_settings.hpp"
#include "vecto/core/document_primitives.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QSettings>

namespace vecto::ui::windows {
namespace {
constexpr auto preference_key = "nodeGraphs/nodeSettings";
constexpr auto snap_key = "nodeGraphs/snapToGrid";
constexpr auto object_name = "nodeGraphPreferences";
}  // namespace

NodeGraphPreferences::NodeGraphPreferences(QObject* parent) : QObject(parent) {
  setObjectName(QString::fromLatin1(object_name));
  if (application_settings().value(QString::fromLatin1(preference_key)).toString() == QStringLiteral("on-nodes"))
    display_ = NodeSettingsDisplay::on_nodes;
  snap_to_grid_ = application_settings().value(QString::fromLatin1(snap_key), true).toBool();
}

bool NodeGraphPreferences::set_snap_to_grid(bool snap) {
  if (snap_to_grid_ == snap) return true;
  auto settings = application_settings();
  settings.setValue(QString::fromLatin1(snap_key), snap);
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  snap_to_grid_ = snap;
  emit snapToGridChanged(snap);
  return true;
}

bool NodeGraphPreferences::set_settings_display(NodeSettingsDisplay display) {
  if (display != NodeSettingsDisplay::in_attributes && display != NodeSettingsDisplay::on_nodes) return false;
  if (display_ == display) return true;
  auto settings = application_settings();
  settings.setValue(QString::fromLatin1(preference_key),
                    display == NodeSettingsDisplay::on_nodes ? QStringLiteral("on-nodes") : QStringLiteral("in-attributes"));
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  display_ = display;
  emit changed();
  return true;
}

void NodeGraphPreferences::use_snap_to_grid(bool snap) {
  if (snap_to_grid_ == snap) return;
  snap_to_grid_ = snap;
  emit snapToGridChanged(snap);
}

void NodeGraphPreferences::use_settings_display(NodeSettingsDisplay display) {
  if (display_ == display) return;
  display_ = display;
  emit changed();
}

NodeGraphPreferences& node_graph_preferences() {
  auto* app = QCoreApplication::instance();
  Q_ASSERT(app);
  auto* preferences =
      app->findChild<NodeGraphPreferences*>(QString::fromLatin1(object_name), Qt::FindDirectChildrenOnly);
  if (!preferences) preferences = new NodeGraphPreferences(app);
  return *preferences;
}

NodeSettingsDisplay node_settings_display() {
  return node_graph_preferences().settings_display();
}

bool node_card_shows_settings(const core::PropertyGraphNode& node) {
  return !node_settings_in_attributes() || node.settings_on_card;
}

}  // namespace vecto::ui::windows

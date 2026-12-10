#include "hierarchy_material_tags.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "attribute_tooltips.hpp"
namespace vecto::ui::windows {
void material_tag_values(HierarchyRowValues& values, const core::EditorServices& editor, const HierarchyRowKey& key) {
  const auto* tag = editor.session.displayed_document().surface_materials.find_tag(key.id);
  if (!tag) return;
  const auto name = QString::fromStdString(tag->name);
  values.set(Qt::DisplayRole, name);
  values.set(Qt::UserRole, QString::fromStdString(tag->id.text()));
  values.set(Qt::UserRole + 1, QStringLiteral("material-tag"));
  values.set(Qt::UserRole + 2, QString::fromStdString(tag->owner.text()));
  values.set(Qt::UserRole + 3, QStringLiteral("material-tag"));
  values.set(kHierarchyNameRole, name);
  values.set(kHierarchyMaterialRole, QString::fromStdString(tag->material.text()));
  values.set(kHierarchyEnabledRole, tag->enabled);
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
  values.set(Qt::ToolTipRole, attribute_tooltip(QStringLiteral("surface_material_tag.kind")));
  values.set(Qt::AccessibleTextRole, name);
}
}

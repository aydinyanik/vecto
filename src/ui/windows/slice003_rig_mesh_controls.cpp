#include "slice003_controls.hpp"

// Mesh Rig Binding rows of the deformer inspector (docs/features/painting-and-animation.md
// §9): the mesh and its solver, all binding channels.
namespace vecto::ui::windows {

void Slice003Controls::setup_rig_mesh() {
  const core::RigBindingIntent defaults;
  const auto number = [&](QString label, std::string_view id, double initial, QString help) {
    auto* field = spin(std::move(label), id, initial, this);
    advanced_fields_.emplace_back(std::string(id), field);
    field->setToolTip(help);
    field->editor()->setAccessibleDescription(help);
  };
  number(QStringLiteral("Triangles"), core::kRigMeshTriangles, defaults.triangles,
         QStringLiteral("Roughly how many triangles each mesh has: more bend more smoothly, fewer solve faster."));
  number(QStringLiteral("Expansion"), core::kRigMeshExpansion, defaults.expansion,
         QStringLiteral("How far the mesh reaches past the artwork's edge."));
  number(QStringLiteral("Refinement"), core::kRigMeshRefinement, defaults.refinement,
         QStringLiteral("Rigid solver passes; raise it when large bends look rubbery."));
  const auto choice = [&](QComboBox*& combo, QLabel*& label, const QString& text, std::string_view property,
                          std::initializer_list<std::pair<const char*, const char*>> items, const QString& help) {
    combo = new QComboBox(this);
    combo->setObjectName(QString::fromUtf8(property.data(), qsizetype(property.size())));
    combo->setAccessibleName(text);
    for (const auto& [name, value] : items) combo->addItem(QString::fromUtf8(name), QString::fromUtf8(value));
    combo->setToolTip(help);
    label = new QLabel(text, this);
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    label->setBuddy(combo);
    bind_default(combo, property);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, property](int index) {
      if (!refreshing_ && index >= 0) apply({std::string(property), combo->itemData(index).toString().toStdString()});
    });
  };
  choice(rig_mesh_mode_, rig_mesh_label_, QStringLiteral("Mesh"), core::kRigMeshMode,
         {{"Combined", "combined"}, {"Per Object", "per_object"}},
         QStringLiteral("Combined meshes all the bound artwork as one sheet; Per Object gives each object its own mesh, "
                        "so overlapping parts move independently."));
  choice(rig_engine_, rig_engine_label_, QStringLiteral("Engine"), core::kRigMeshEngine,
         {{"Rigid", "rigid"}, {"Flexible", "flexible"}},
         QStringLiteral("Rigid keeps each part its own size and shape while it bends; Flexible lets parts grow and "
                        "shrink, for a rubbery look."));
}

}  // namespace vecto::ui::windows

#include "object_field_controls.hpp"

#include "component_animation_controls.hpp"
#include "object_reference_picker.hpp"
#include "property_reset.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {

const FieldObjectListSpec kObjectFieldObjects{
    core::FieldKind::object, &core::FieldIntent::object_sources, core::kFieldObjectsPrefix, "ObjectField",
    "Objects", "Object Field objects", "Object Field Object", "Select the referenced objects"};
const FieldObjectListSpec kCurvatureFieldSources{
    core::FieldKind::curvature, &core::FieldIntent::curvature_sources, core::kFieldCurvatureSourcesPrefix,
    "CurvatureFieldSource", "Sources", "Curvature Field sources", "Curvature Source",
    "Select the analysed source objects"};
const FieldObjectListSpec kCurvatureFieldOccluders{
    core::FieldKind::curvature, &core::FieldIntent::curvature_occluders, core::kFieldCurvatureOccludersPrefix,
    "CurvatureFieldOccluder", "Occluders", "Curvature Field occluders", "Curvature Occluder",
    "Select the proximity occluders"};

const FieldObjectListSpec kGrowthFieldSources{
    core::FieldKind::growth, &core::FieldIntent::growth_sources, core::kFieldGrowthSourcesPrefix,
    "GrowthFieldSource", "Sources", "Growth Field sources", "Growth Source",
    "Select the artwork the front travels through"};
const FieldObjectListSpec kGrowthFieldSeeds{
    core::FieldKind::growth, &core::FieldIntent::growth_seeds, core::kFieldGrowthSeedsPrefix,
    "GrowthFieldSeed", "Start Points", "Growth Field start points", "Growth Start Point",
    "Select the objects the front starts from"};
const FieldObjectListSpec kGrowthFieldBridges{
    core::FieldKind::growth, &core::FieldIntent::growth_bridges, core::kFieldGrowthBridgesPrefix,
    "GrowthFieldBridge", "Bridges", "Growth Field bridges", "Growth Bridge",
    "Select the paths that join separate shapes"};

void add_object_field_sources(QFormLayout& form, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh) {
  add_field_object_list(form, editor, kObjectFieldObjects, std::move(committed), std::move(failed), refresh);
}

void add_field_object_list(QFormLayout& form, core::EditorServices& editor, const FieldObjectListSpec& spec,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh) {
  // The Object Field list keeps its established object names.
  const bool object_list = spec.list == &core::FieldIntent::object_sources;
  const QString base = QString::fromUtf8(spec.object_name.data(), qsizetype(spec.object_name.size()));
  ObjectListSpec list;
  list.prefix = spec.prefix;
  list.list_name = object_list ? QStringLiteral("field.objects")
                               : QString::fromUtf8(spec.prefix.data(), qsizetype(spec.prefix.size())).chopped(1);
  list.entry_name = object_list ? QStringLiteral("ObjectFieldSource") : base;
  list.add_name = object_list ? QStringLiteral("ObjectFieldAdd") : base + QStringLiteral("Add");
  list.select_name = object_list ? QStringLiteral("ObjectFieldSelectObjects") : base + QStringLiteral("SelectObjects");
  list.label = spec.label;
  list.accessible = spec.accessible;
  list.noun = spec.noun;
  list.select_tooltip = spec.select_tooltip;
  list.list = [kind = spec.kind, member = spec.list](const core::Document& document,
                  const core::Uuid& target) -> const std::vector<core::Uuid>* {
    const auto* field = document.find_field(target);
    return field && field->kind == kind ? &((*field).*member) : nullptr;
  };
  add_object_list(form, editor, list, std::move(committed), std::move(failed), refresh);
}

void add_object_list(QFormLayout& form, core::EditorServices& editor, const ObjectListSpec& spec,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh) {
  std::vector<core::Uuid> targets, assigned;
  for (const auto& id : editor.session.inspected_selection().ordered)
    if (const auto* held = spec.list(editor.session.displayed_document(), id)) {
      targets.push_back(id);
      for (const auto& source : *held)
        if (std::ranges::find(assigned, source) == assigned.end()) assigned.push_back(source);
    }
  auto* list = new QWidget(form.parentWidget());
  const std::string property{spec.prefix};
  const QString noun = QString::fromUtf8(spec.noun.data(), qsizetype(spec.noun.size()));
  list->setObjectName(spec.list_name);
  list->setAccessibleName(QString::fromUtf8(spec.accessible.data(), qsizetype(spec.accessible.size())));
  auto* layout = new QVBoxLayout(list);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  const auto apply = [&editor, committed, failed](std::string id, std::string value, QString label) {
    const auto result = editor.properties.set_properties({{std::move(id), std::move(value)}}, label.toStdString());
    if (!result.ok) failed(QString::fromStdString(result.message)); else committed();
  };
  const auto add = [&](std::optional<core::Uuid> entry) {
    const bool mixed = entry && std::ranges::any_of(targets, [&](const auto& id) {
      const auto* sources = spec.list(editor.session.document(), id);
      return !sources || std::ranges::find(*sources, *entry) == sources->end();
    });
    auto* picker = new ObjectReferencePicker({
        .changed = [apply, entry, property, noun](std::optional<core::Uuid> next) {
          if (entry) apply(core::object_field_source_property(*entry, next ? "source" : "remove", property),
                           next ? next->text() : std::string{}, QStringLiteral("Replace ") + noun);
          else if (next) apply(property + "add", next->text(), QStringLiteral("Add ") + noun);
        },
        .display_name = [&editor, mixed](const core::Uuid& id) {
          const auto name = editor.session.displayed_document().name_of(id);
          auto text = name.empty() && !editor.session.displayed_document().contains_node(id)
              ? QStringLiteral("Missing object") : QString::fromStdString(std::string(name));
          if (mixed) text += QStringLiteral(" · Mixed");
          return text;
        }}, list);
    picker->setObjectName(entry ? spec.entry_name : spec.add_name);
    picker->setLabels(QStringLiteral("Object"), entry ? QStringLiteral("None") : QStringLiteral("Add an object"),
        QStringLiteral("Drop an Object Manager row or pick an object on the canvas or in the Object Manager"),
        QStringLiteral("Remove this object"));
    picker->setReference(entry);
    if (!entry) picker->setClearWhenEmpty(true);
    if (!spec.help.isEmpty()) picker->setAttributeHelp(spec.help);
    if (refresh) refresh->bind_sampled([picker, entry] { picker->setReference(entry); });
    picker->setProperty("vectoMixed", mixed);
    bind_authored_key(editor, {.animatable = false, .property = property}, committed, failed, picker, list);
    layout->addWidget(picker);
  };
  for (const auto& entry : assigned) add(entry);
  add(std::nullopt);
  auto* select = new QPushButton(QStringLiteral("Select Objects"), list);
  select->setObjectName(spec.select_name);
  if (spec.help.isEmpty())
    select->setToolTip(QString::fromUtf8(spec.select_tooltip.data(), qsizetype(spec.select_tooltip.size())));
  else
    bind_attribute_help(select, spec.select_name);
  select->setEnabled(!assigned.empty());
  QObject::connect(select, &QPushButton::clicked, list, [&editor, assigned, committed, failed] {
    std::vector<core::Uuid> present;
    for (const auto& id : assigned) if (editor.session.document().contains_node(id)) present.push_back(id);
    if (present.empty()) return;
    const auto result = editor.session.set_selection(present);
    if (!result.ok) failed(QString::fromStdString(result.message)); else committed();
  });
  layout->addWidget(select);
  bind_property_reset(list, [apply, property, noun] { apply(property + "clear", {}, QStringLiteral("Clear ") + noun + QStringLiteral("s")); });
  bind_authored_key(editor, {.animatable = false, .property = property}, committed, failed, list, form.parentWidget());
  form.addRow(QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())), list);
}

}  // namespace vecto::ui::windows

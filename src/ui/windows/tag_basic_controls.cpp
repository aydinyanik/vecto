#include "tag_basic_controls.hpp"
#include "effector_assignment_controls.hpp"
#include "attribute_help.hpp"
#include "asset_drag_drop.hpp"
#include "swatch_drop.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/material_object.hpp"
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QHBoxLayout>
#include "vecto/core/authored_property.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QSignalBlocker>
namespace vecto::ui::windows {
TagBasicControls::TagBasicControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, failed_, [this](const core::ActionResult&) { changed_(); }) {
  auto* scroll=new QScrollArea(parent);
  scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
  scroll->setObjectName("MaterialTagMapping");
  auto* content=new QWidget(scroll);scroll->setWidget(content);mapping_=scroll;
  // Only Material tags show this as a tab page; otherwise it would sit over the first row.
  scroll->hide();
  auto* mapping_layout=new QVBoxLayout(content);mapping_layout->setAlignment(Qt::AlignTop);
  mapping_form_=new QFormLayout;mapping_form_->setAlignment(Qt::AlignTop);mapping_layout->addLayout(mapping_form_);
  fields_=new AssignmentControls(editor_,AssignmentControls::Mode::fields,changed_,failed_,content,changed_,[this] {
    core::SelectionState selection;
    for(const auto& id:editor_.constraints.selected_tags())if(editor_.session.document().surface_materials.find_tag(id))selection.ordered.push_back(id);
    if(!selection.ordered.empty())selection.primary=selection.ordered.front();
    return selection;
  });
  mapping_layout->addWidget(fields_);
  gesture_.set_targets([this] {
    std::vector<core::Uuid> owners;
    for(const auto& id:editor_.constraints.selected_tags())
      if(const auto* tag=editor_.session.document().surface_materials.find_tag(id))
        if(std::ranges::find(owners,tag->owner)==owners.end())owners.push_back(tag->owner);
    return owners;
  });
  basic_ = new QWidget;
  basic_->setObjectName("ConstraintTagBasicControls");
  form_ = new QFormLayout(basic_);
  form_->setAlignment(Qt::AlignTop);
  name_ = new QLineEdit(basic_);
  name_->setObjectName("constraint_tag.name");
  name_->setAccessibleName("Tag name");
  form_->addRow("Name", name_);
  bind_attribute_help(name_, "surface_material_tag.name");
  QObject::connect(name_, &QLineEdit::editingFinished, basic_, [this] {
    const auto tags = editor_.constraints.selected_tags();
    if (tags.size() != 1 || !name_->isModified()) return;
    const auto result = editor_.constraints.rename_tag(tags.front(), name_->text().toStdString());
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  material_ = new QWidget(parent);
  material_->setObjectName("MaterialTagControls");
  auto* form = new QFormLayout(material_);
  form->setAlignment(Qt::AlignTop);
  // Material resource provider: identity and name come from the document, never the hierarchy.
  link_ = new ObjectReferencePicker({[this](std::optional<core::Uuid> id) {
    const auto result=editor_.materials.relink(editor_.constraints.selected_tags(),id.value_or(core::Uuid{}));
    if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
  }, [this](const core::Uuid& id) {
    const auto& doc = editor_.session.document();
    if (const auto* item = doc.surface_materials.find(id)) return QString::fromStdString(item->name);
    // A Material object links by identity too (procedural-materials.md 9).
    const auto* object = core::is_material(doc, id) ? doc.object_of(id) : nullptr;
    return object ? QString::fromStdString(object->name.empty() ? std::string("Material") : object->name) : QString{};
  }, {}, {}, {}}, material_);
  install_resource_drop_target(*link_,[this](QDropEvent& event,bool commit) {
    return handle_material_drop(editor_,&event,editor_.constraints.selected_tags(),true,commit,changed_,failed_);
  });
  link_->setObjectName("surface_material_tag.material");
  link_->setLabels("Material", "No Material", "Shared Material assigned to this surface", "Clear Material");
  surface_ = new TypedReferencePicker<core::SurfaceSlot>({[this](std::optional<core::SurfaceSlot> slot) {
    const auto result=editor_.materials.set_surface(editor_.constraints.selected_tags(),std::move(slot));
    if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
  }, [](const core::SurfaceSlot& slot) {
    return QStringLiteral("Surface %1").arg(slot.primitive + 1);
  }, {}, {}, {}}, material_);
  surface_->setLabels("Surface", "All Slots", "Surface receiving this Material", "All Slots");
  surface_->setObjectName("surface_material_tag.surface");
  link_->setChoices([this] {
    ObjectReferencePicker::Choices choices{{"No Material",std::nullopt}};
    const auto& doc=editor_.session.document();
    for(const auto& item:doc.surface_materials.all().items)
      choices.emplace_back(QString::fromStdString(item.name),item.id);
    for(const auto& primitive:doc.primitives())if(primitive.kind==core::PrimitiveKind::material) {
      const auto* object=doc.object_of(primitive.id);
      choices.emplace_back(QString::fromStdString(object && !object->name.empty()?object->name:std::string("Material")),primitive.id);
    }
    return choices;
  });
  surface_->setChoices([this] {
    TypedReferencePicker<core::SurfaceSlot>::Choices choices{{"All Slots",std::nullopt}};
    const auto tags=editor_.constraints.selected_tags();
    if(tags.size()==1)if(const auto* tag=editor_.session.document().surface_materials.find_tag(tags.front()))
      for(const auto& slot:editor_.session.document().surface_materials.surface_slots(tag->owner))
        choices.emplace_back(QStringLiteral("Surface %1").arg(slot.primitive+1),slot);
    return choices;
  });
  auto* unique=new QPushButton("Make Unique",material_);
  unique_=unique;unique->setObjectName("surface_material_tag.make_unique");
  bind_attribute_help(unique,"surface_material_tag.make_unique");
  QObject::connect(unique,&QPushButton::clicked,material_,[this] {
    const auto tags=editor_.constraints.selected_tags();if(tags.size()!=1)return;
    const auto result=editor_.materials.make_unique(tags.front());
    if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
  });
  form->addRow("Material", link_);
  form->addRow("Surface", surface_);
  form->addRow(QString{},unique);
  for (auto* control : {static_cast<QWidget*>(link_), static_cast<QWidget*>(surface_)}) {
    control->setEnabled(true);
    bind_attribute_help(control, control->objectName());
    bind_attribute_help(form->labelForField(control), control->objectName());
    for (auto* child : control->findChildren<QWidget*>()) bind_attribute_help(child, control->objectName());
  }
}
TagBasicControls::~TagBasicControls() { delete basic_.data(); }
bool TagBasicControls::has_materials() const {
  const auto tags = editor_.constraints.selected_tags();
  return std::ranges::any_of(tags, [this](const auto& id) { return editor_.session.document().surface_materials.find_tag(id); });
}
bool TagBasicControls::only_materials() const {
  const auto tags = editor_.constraints.selected_tags();
  return !tags.empty() && std::ranges::all_of(tags, [this](const auto& id) { return editor_.session.document().surface_materials.find_tag(id); });
}
void TagBasicControls::refresh() {
  const auto tags = editor_.constraints.selected_tags();
  const auto& shown = editor_.session.displayed_document();
  core::PropertyDescriptor descriptor{"tag.enabled", "Enabled", core::PropertyType::boolean};
  descriptor.animatable = true;
  descriptor.eligible = descriptor.selected = tags.size();
  QString name;
  for (const auto& id : tags) {
    const auto* material = shown.surface_materials.find_tag(id);
    const auto* constraint = shown.object_constraints.tag(id);
    if (!material && !constraint) continue;
    const bool value = material ? material->enabled : constraint->enabled;
    if (!descriptor.common_value) descriptor.common_value = value;
    else descriptor.mixed |= std::get<bool>(*descriptor.common_value) != value;
    name = QString::fromStdString(material ? material->name : constraint->name);
  }
  if (!InspectorRefresh::preserve_pending_input(name_, editor_)) name_->setText(tags.size() == 1 ? name : QString{});
  name_->setEnabled(tags.size() == 1);
  bind_attribute_help(name_, has_materials() ? "surface_material_tag.name" : "constraint_tag.name");
  bind_attribute_help(form_->labelForField(name_), has_materials() ? "surface_material_tag.name" : "constraint_tag.name");
  if (!refresh_.update(editor_, {descriptor}, {}, true, true)) {
    if (enabled_) { form_->removeRow(enabled_); enabled_ = nullptr; }
    InspectorRowFactory::Hooks hooks;
    hooks.definition = [](std::string_view) {
      static const core::PropertyDefinition definition{"tag.enabled", "Enabled", core::PropertyType::boolean};
      return &definition;
    };
    hooks.binding = [this](const core::PropertyDescriptor&) -> std::optional<AuthoredControlBinding> {
      return AuthoredControlBinding{true, "Enabled", [this] {
        std::vector<core::AnimationPropertyAddress> addresses;
        for (const auto& tag : editor_.constraints.selected_tags()) addresses.push_back(editor_.constraints.enabled_address(tag));
        return addresses;
      }, {}, false};
    };
    hooks.decorate = [this](QWidget* field, const core::PropertyDescriptor&) {
      bind_attribute_help(field, has_materials() ? "surface_material_tag.*.enabled" : "constraint_tag.enabled");
    };
    hooks.commit = [this](std::string_view, const core::PropertyValue& value) {
      std::vector<core::PropertyEdit> edits;
      for (const auto& tag : editor_.constraints.selected_tags()) edits.push_back({editor_.constraints.enabled_address(tag).property, value});
      return editor_.constraints.edit_properties(edits, "Set Tag Enabled");
    };
    rows_ = std::make_unique<InspectorRowFactory>(editor_, refresh_, gesture_, InspectorRowFactory::Names{},
      [](std::string_view) -> std::optional<core::PropertyValue> { return true; }, changed_, changed_, failed_, std::move(hooks));
    enabled_ = rows_->add_boolean(*form_, descriptor);
    enabled_->setObjectName("constraint_tag.enabled");
  }
  bind_attribute_help(enabled_, has_materials() ? "surface_material_tag.*.enabled" : "constraint_tag.enabled");
  basic_->setEnabled(!tags.empty());
  unique_->setEnabled(only_materials() && tags.size()==1);
  if (only_materials()) {
    const auto* first = shown.surface_materials.find_tag(tags.front());
    link_->setReference(first->material.empty()?std::optional<core::Uuid>{}:first->material);
    surface_->setReference(first->slot);
    link_->setMixed(std::ranges::any_of(tags, [&](const auto& id) { return shown.surface_materials.find_tag(id)->material != first->material; }));
    surface_->setMixed(std::ranges::any_of(tags, [&](const auto& id) { return shown.surface_materials.find_tag(id)->slot != first->slot; }));
  }
  InspectorRefresh::refresh_animation(basic_);
  refresh_mapping();
}
std::vector<core::PropertyEdit> TagBasicControls::mapping_edits(std::string_view id,const core::PropertyValue& value) const {
  auto converted=value;
  if(const auto* text=std::get_if<std::string>(&value))
    for(const auto& option:core::find_property_definition(id)->options)
      if(option.value==*text)converted=double(option.index);
  std::vector<core::PropertyEdit> edits;
  const auto suffix=std::string(id.substr(id.find(".mapping.")));
  for(const auto& tag:editor_.constraints.selected_tags())
    if(editor_.session.document().surface_materials.find_tag(tag))
      edits.push_back({"surface_material_tag."+tag.text()+suffix,converted});
  return edits;
}
void TagBasicControls::refresh_mapping() {
  if(!only_materials())return;
  const auto tags=editor_.constraints.selected_tags();
  const auto& doc=editor_.session.displayed_document();
  std::vector<core::PropertyDescriptor> properties;
  for(const auto& definition:core::property_definitions())if(definition.id.starts_with("surface_material_tag.*.mapping.")) {
    core::PropertyDescriptor d{std::string(definition.id),std::string(definition.label),definition.type};
    d.animatable=true;d.selected=d.eligible=tags.size();
    for(const auto& id:tags) {
      const auto* tag=doc.surface_materials.find_tag(id);
      const auto address="surface_material_tag."+id.text()+std::string(definition.id.substr(definition.id.find(".mapping.")));
      const auto binding=core::bind_authored_property(address);
      const auto value=binding.property?binding.property->read(binding,doc,tag->owner):std::nullopt;
      if(!value)continue;
      core::PropertyValue presented;
      if(const auto* number=std::get_if<double>(&*value))presented=*number;
      else for(const auto& option:definition.options)if(option.index==std::get<std::int64_t>(*value))presented=option.value;
      if(!d.common_value)d.common_value=presented;else d.mixed|=*d.common_value!=presented;
    }
    properties.push_back(std::move(d));
  }
  std::vector<std::string> structure;for(const auto& id:tags)structure.push_back(id.text());
  if(!mapping_refresh_.update(editor_,std::move(properties),std::move(structure),true)) {
    while(mapping_form_->rowCount())mapping_form_->removeRow(0);
    InspectorRowFactory::Hooks hooks;
    hooks.decorate=[](QWidget* field,const core::PropertyDescriptor& d) {
      const auto id=QString::fromStdString(d.id);
      bind_attribute_help(field,id);
      if(auto* row=dynamic_cast<ui::NumericField*>(field->parentWidget())) bind_attribute_help(row,id);
    };
    hooks.binding=[this](const core::PropertyDescriptor& d)->std::optional<AuthoredControlBinding> {
      return AuthoredControlBinding{true,QString::fromStdString(d.label),[this,id=d.id] {
        std::vector<core::AnimationPropertyAddress> addresses;
        for(const auto& tag:editor_.constraints.selected_tags())
          if(const auto* t=editor_.session.document().surface_materials.find_tag(tag))
            addresses.push_back({t->owner,"surface_material_tag."+tag.text()+id.substr(id.find(".mapping."))});
        return addresses;
      },d.id};
    };
    hooks.commit=[this](std::string_view id,const core::PropertyValue& value) {
      return editor_.constraints.edit_properties(mapping_edits(id,value),"Edit Material Mapping");
    };
    hooks.stream=[this](std::string_view id,double value) {
      return editor_.constraints.apply_properties(mapping_edits(id,value));
    };
    mapping_rows_=std::make_unique<InspectorRowFactory>(editor_,mapping_refresh_,gesture_,
      InspectorRowFactory::Names{.number_row="MaterialMapping",.stream="Edit Material Mapping",.edit="Edit Material Mapping",.commit_before_key=true},
      [](std::string_view id)->std::optional<core::PropertyValue> {
        if(id.ends_with(".uv") || id.ends_with(".wrap_u") || id.ends_with(".wrap_v"))return std::string("inherit");
        return id.ends_with(".scale_u") || id.ends_with(".scale_v")?1.:0.;
      },changed_,changed_,failed_,std::move(hooks));
    const auto& descriptors=mapping_refresh_.properties();
    for(std::size_t i=0;i<descriptors.size();++i) {
      const auto& d=descriptors[i];
      if((d.id.ends_with(".offset_u") || d.id.ends_with(".scale_u")) && i+1<descriptors.size()) {
        auto* pair=new QHBoxLayout;pair->setContentsMargins(0,0,0,0);pair->setSpacing(4);
        pair->addWidget(mapping_rows_->number(d,mapping_form_->parentWidget()));
        pair->addWidget(mapping_rows_->number(descriptors[++i],mapping_form_->parentWidget()));mapping_form_->addRow(pair);
      } else mapping_rows_->add_row(*mapping_form_,d);
    }
  }
  fields_->refresh();
  InspectorRefresh::refresh_animation(mapping_);
}

}

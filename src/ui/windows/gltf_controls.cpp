#include "gltf_controls.hpp"
#include "attribute_group_header.hpp"
#include "collapsible_attribute_section.hpp"
#include "ray_visibility_section.hpp"
#include "vecto/core/gltf_intent.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <algorithm>
namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {return QString::fromUtf8(value.data(),qsizetype(value.size()));}
std::optional<core::PropertyValue> default_value(std::string_view id) {
  const core::GltfReferenceIntent defaults;
  for(const auto& spec:core::gltf_number_specs())if(spec.id==id)return spec.read(defaults);
  for(const auto& spec:core::gltf_bool_specs())if(spec.id==id)return spec.read(defaults);
  for(const auto& spec:core::gltf_color_specs())if(spec.id==id)return spec.read(defaults);
  for(const auto& spec:core::gltf_integer_specs())if(spec.id==id) {
    const auto index=spec.read(defaults);
    return spec.choices[0].empty()?std::to_string(index):std::string(spec.choices[std::size_t(index)]);
  }
  if(id=="gltf.native_camera")return std::string{};
  return std::nullopt;
}
using Choices=std::vector<std::pair<QString,QString>>;
Choices source_choices(const core::GltfSource& source,std::string_view id) {
  Choices out;
  if(id=="gltf.scene") for(std::size_t i=0;i<source.scenes.size();++i)
    out.emplace_back(QString::number(i),source.scenes[i].name.empty()?QString("Scene %1").arg(i):text(source.scenes[i].name));
  if(id=="gltf.clip") {
    out.emplace_back("-1","Base Pose");
    for(std::size_t i=0;i<source.clips.size();++i)
      out.emplace_back(QString::number(i),source.clips[i].name.empty()?QString("Animation %1").arg(i):text(source.clips[i].name));
  }
  if(id=="gltf.imported_camera") {
    out.emplace_back("-1","Native Camera");
    for(std::size_t i=0;i<source.nodes.size();++i) if(source.nodes[i].camera)
      out.emplace_back(QString::number(i),source.nodes[i].name.empty()?QString("Camera %1").arg(i):text(source.nodes[i].name));
  }
  return out;
}
}
GltfControls::GltfControls(core::EditorServices& editor,std::function<void()> changed,std::function<void()> preview,
                           std::function<void(QString)> failed,QWidget* parent)
    :QWidget(parent),editor_(editor),changed_(std::move(changed)),preview_(std::move(preview)),failed_(std::move(failed)),
     edit_(editor_,[this](QString message) {failed_(std::move(message));},[this](const core::ActionResult& result) {
       if(!result.ok)failed_(text(result.message));
       QTimer::singleShot(0,this,[this] {changed_();});
     }),
     rows_(editor_,refresh_,edit_,{.number_row="GltfField_",.number_field="Gltf_",.check="Gltf_",.choice="Gltf_",.label={},
           .stream="Edit glTF Reference",.color="Edit glTF Color",.edit="Edit glTF Reference",.reset="Reset glTF Attribute"},
           default_value,[this] {changed_();},[this] {preview_();},[this](QString message) {failed_(std::move(message));}) {
  setObjectName("GltfControls");form_=new QFormLayout(this);form_->setContentsMargins(0,0,0,0);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);form_->setAlignment(Qt::AlignTop);
}
void GltfControls::refresh() {
  if(edit_ && editor_.session.transaction_active())return;
  edit_.release();
  static constexpr std::array<std::string_view,1> prefixes{"gltf."};
  auto descriptors=editor_.properties.common_properties({},prefixes);
  setVisible(!descriptors.empty());
  std::vector<std::shared_ptr<const core::GltfSource>> sources;std::vector<std::string> structure;
  const auto& document=editor_.session.document();
  for(const auto& id:editor_.session.inspected_selection().ordered)
    if(const auto* image=document.raster.find_image(id);image && image->gltf) {
      sources.push_back(image->gltf_source);structure.push_back(image->gltf_source?image->gltf_source->fingerprint:"unavailable");
    }
  const bool native_layer = std::ranges::any_of(editor_.session.inspected_selection().ordered,
      [&](const auto& id) {return core::enclosing_layer_3d(document,id).has_value();});
  structure.push_back(native_layer ? "native-layer" : "reference");
  if(native_layer) std::erase_if(descriptors,[](const auto& property) {
    static constexpr std::array<std::string_view,12> supported{"gltf.scene","gltf.clip","gltf.trim_start",
        "gltf.trim_end","gltf.timeline_offset","gltf.speed","gltf.source_offset","gltf.source_time",
        "gltf.remap","gltf.loop","gltf.maps","gltf.receive_shadows"};
    return std::ranges::find(supported,property.id)==supported.end() &&
        !property.id.starts_with(core::kGltfVisibilityPrefix);
  });
  // A reference preview has its own Shadows; Receive Shadows and ray visibility act only inside a 3D Layer.
  else std::erase_if(descriptors,[](const auto& property) {
    return property.id=="gltf.receive_shadows" || property.id.starts_with(core::kGltfVisibilityPrefix);
  });
  if(refresh_.update(editor_,std::move(descriptors),std::move(structure),true)) {InspectorRefresh::refresh_animation(this);return;}
  while(form_->count()) {
    auto* item=form_->takeAt(0);
    if(auto* widget=item->widget()) {widget->hide();widget->deleteLater();}
    delete item;
  }
  std::string_view section;
  const auto& properties=refresh_.properties();
  // Receive Shadows belongs to the Visibility group, beside Casts Shadows.
  const auto receive=std::ranges::find(properties,std::string_view("gltf.receive_shadows"),&core::PropertyDescriptor::id);
  const bool visibility=std::ranges::any_of(properties,[](const auto& property) {
    return property.id.starts_with(core::kGltfVisibilityPrefix);
  });
  const core::PropertyDescriptor* receive_shadows=visibility && receive!=properties.end()?&*receive:nullptr;
  for(std::size_t index=0;index<properties.size();++index) {
    const auto& descriptor=properties[index];
    if(&descriptor==receive_shadows)continue;
    if(descriptor.id.starts_with(core::kGltfVisibilityPrefix)) {
      // Ray visibility is one folded group of its own (ray_visibility_section.hpp).
      section="Visibility";
      std::vector<const core::PropertyDescriptor*> switches;
      for(;index<properties.size() && properties[index].id.starts_with(core::kGltfVisibilityPrefix);++index)
        switches.push_back(&properties[index]);
      --index;
      form_->addRow(make_ray_visibility_section(rows_,refresh_,switches,receive_shadows,this));
      continue;
    }
    const auto* definition=core::find_property_definition(descriptor.id);if(!definition)continue;
    if(definition->section!=section) {section=definition->section;form_->addRow(new AttributeGroupTitle(text(section),this));}
    if(descriptor.id=="gltf.native_camera") {
      auto* field=rows_.reference(descriptor,this);form_->addRow(rows_.label(text(descriptor.label),field,descriptor),field);
    } else if(descriptor.id=="gltf.scene" || descriptor.id=="gltf.clip" || descriptor.id=="gltf.imported_camera") {
      Choices items;
      if(!sources.empty() && sources.front()) {
        items=source_choices(*sources.front(),descriptor.id);
        for(std::size_t i=1;i<sources.size();++i) {
          if(!sources[i]) {items.clear();break;}
          const auto other=source_choices(*sources[i],descriptor.id);
          std::erase_if(items,[&](const auto& item) {return std::ranges::find(other,item.first,&Choices::value_type::first)==other.end();});
          for(auto& item:items) {
            const auto found=std::ranges::find(other,item.first,&Choices::value_type::first);
            if(found->second!=item.second)item.second=QString("Source index %1 (varies)").arg(item.first);
          }
        }
      }
      auto* field=rows_.choice(descriptor,this,std::move(items));
      form_->addRow(rows_.label(text(descriptor.label),field,descriptor),field);
    } else if(descriptor.id.ends_with(".x") && index+2<properties.size() &&
              properties[index+1].id==descriptor.id.substr(0,descriptor.id.size()-1)+"y" &&
              properties[index+2].id==descriptor.id.substr(0,descriptor.id.size()-1)+"z") {
      auto* container=new QWidget(this);auto* row=new QHBoxLayout(container);row->setContentsMargins(0,0,0,0);row->setSpacing(4);
      for(unsigned axis=0;axis<3;++axis)row->addWidget(rows_.number(properties[index+axis],container));
      form_->addRow(container);index+=2;
    } else rows_.add_row(*form_,descriptor);
  }
}
}

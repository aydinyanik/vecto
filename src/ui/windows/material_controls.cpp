#include "material_controls.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/graph_shader.hpp"
#include "node_graph_node_addresses.hpp"
#include "node_graph_native_row.hpp"
#include "material_texture_source.hpp"
#include "../../evaluation/shader_graph_resolve.hpp"
#include "attribute_group_header.hpp"
#include "collapsible_attribute_section.hpp"
#include "node_graph_surface_sections.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include "material_thumbnail_store.hpp"
#include "material_object_thumbnails.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "material_relationships.hpp"
#include <QtWidgets/QDockWidget>
#include <QtCore/QTimer>
#include "attribute_help.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "property_layout.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/image_intent.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <array>
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::ui::windows {
namespace {
QScrollArea* page(QWidget* parent,const QString& name) {
  auto* scroll=new QScrollArea(parent);
  scroll->setObjectName(name);scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* content=new QWidget(scroll);scroll->setWidget(content);
  constrain_property_content(content);
  return scroll;
}
void clear_form(QFormLayout* form) { while(form->rowCount())form->removeRow(0); }
// Surface Output inputs with a texture button (shader-graph.md 10.2).
constexpr std::array<std::string_view,7> kSurfaceTextureInputs{core::kShaderBaseColor,core::kShaderMetallic,
    core::kShaderRoughness,core::kShaderEmission,core::kShaderOpacity,core::kShaderOcclusion,core::kShaderDisplacement};
// The Procedural group lists the document's Material objects (procedural-materials.md 9).
const core::Uuid& procedural_group() { static const core::Uuid id{"procedural"}; return id; }
std::vector<core::Uuid> material_objects(const core::Document& doc) {
  std::vector<core::Uuid> result;
  for(const auto& primitive:doc.primitives())if(primitive.kind==core::PrimitiveKind::material)result.push_back(primitive.id);
  return result;
}
}
MaterialControls::MaterialControls(core::EditorServices& editor,QWidget* parent,
    std::function<void()> changed,std::function<void()> preview,std::function<void(QString)> failed)
  :editor_(editor),changed_(std::move(changed)),preview_(std::move(preview)),failed_(std::move(failed)),
   gesture_(editor_,failed_,[this](const core::ActionResult& result) {
     if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
   }),rows_(editor_,refresh_,gesture_,
     {.number_row="MaterialNumber",.number_field="MaterialField",.check="MaterialCheck",.choice="MaterialChoice",
      .stream="Edit Material",.color="Edit Material Color",.edit="Edit Material",.reset="Reset Material Property",.commit_before_key=true},
     [this](auto id){return default_value(id);},changed_,preview_,failed_,
     {.decorate=[](QWidget* field,const core::PropertyDescriptor& descriptor) {
        bind_attribute_help(field,QString::fromStdString(descriptor.id));
      },.binding=[this](const core::PropertyDescriptor& descriptor)->std::optional<AuthoredControlBinding> {
        return AuthoredControlBinding{descriptor.animatable,QString::fromStdString(descriptor.label),
          [this,id=descriptor.id] {std::vector<core::AnimationPropertyAddress> addresses;
            for(const auto& owner:selected_)addresses.push_back({owner,id});return addresses;},descriptor.id};
      },.commit=[this](std::string_view id,const core::PropertyValue& value) {
        return editor_.properties.set_target_properties({{std::string(id),value}},selected_,"Edit Material");
      }}) {
  // The Materials dock: the action rail above the scrolling chip list.
  root_=new QWidget(parent);root_->setObjectName(QStringLiteral("MaterialsDock"));
  auto* root_layout=new QVBoxLayout(root_);
  root_layout->setContentsMargins(0,0,0,0);
  root_layout->setSpacing(0);
  root_layout->addWidget(create_rail(root_));
  panel_=page(root_,QStringLiteral("MaterialsPanel"));
  root_layout->addWidget(panel_,1);
  basic_=page(parent,QStringLiteral("MaterialBasic"));
  surface_=page(parent,QStringLiteral("MaterialSurface"));
  // Attribute tab pages stay hidden until a tab shows them.
  for (QScrollArea* tab : {basic_.data(), surface_.data()})
    tab->hide();
  list_=new QVBoxLayout(panel_->widget());list_->setAlignment(Qt::AlignTop);
  basic_form_=new QFormLayout(basic_->widget());basic_form_->setAlignment(Qt::AlignTop);
  surface_form_=new QFormLayout(surface_->widget());surface_form_->setAlignment(Qt::AlignTop);
  bind_attribute_help(panel_,QStringLiteral("surface_material.panel"));
  panel_->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(panel_,&QWidget::customContextMenuRequested,panel_,[this](QPoint point){context({},panel_->mapToGlobal(point));});
  gesture_.set_targets([this]{return selected_;});
  thumbnails_=std::make_unique<MaterialThumbnailStore>();thumbnails_->failed=failed_;
  procedural_thumbnails_=std::make_unique<MaterialObjectThumbnails>(panel_);
  auto* idle=new QTimer(panel_);idle->setInterval(100);
  QObject::connect(idle,&QTimer::timeout,panel_,[this]{thumbnail_idle();});idle->start();
}
MaterialControls::~MaterialControls() { refresh_.reset();delete basic_;delete surface_;delete root_; }
QWidget* MaterialControls::panel() const {return root_;}
QWidget* MaterialControls::basic() const {return basic_;}
QWidget* MaterialControls::surface() const {return surface_;}
void MaterialControls::select(const core::Uuid& id,Qt::KeyboardModifiers modifiers) {
  // A single click picks Materials for the rail and Apply, and switches an open Node Graph to
  // the clicked Material; the object selection and Attributes stay as they are. A
  // double-click inspects (inspect()).
  gesture_.commit();
  select_resource_chip(picked_,id,modifiers);
  if(const auto ref=material_graph_ref(editor_.session.document(),id);ref && node_graph_show())
    node_graph_show()(*ref);
  changed_();
}
void MaterialControls::inspect(const core::Uuid& id) {
  gesture_.commit();
  const auto& doc=editor_.session.document();
  if(std::ranges::find(picked_,id)==picked_.end())picked_={id};
  // A Material object opens its graph only: the object selection stays (select it in the
  // Object Manager to show its inspector).
  if(core::is_material(doc,id)) {
    selected_.clear();
    editor_.materials.inspect_materials({});
  } else {
    // Attributes shows the picked document Materials; the object selection stays.
    selected_.clear();
    for(const auto& picked:picked_)if(doc.surface_materials.find(picked))selected_.push_back(picked);
    (void)editor_.constraints.select_tags({});
    editor_.materials.inspect_materials(selected_);
  }
  object_selection_=editor_.session.selection();
  session_=editor_.session.document_session_generation();
  open_graph(id);
  changed_();
}
std::optional<core::PropertyValue> MaterialControls::default_value(std::string_view id) const {
  // Surface values are Surface Output parameters with their own node defaults; the Material
  // itself has only its name.
  if(id=="surface_material.name")return std::string("Material");
  return {};
}
int MaterialControls::thumbnail_cache_bytes() const {return thumbnails_->bytes();}
void MaterialControls::thumbnail_idle() {
  if(!panel_->isVisible())return;
  const auto& doc=editor_.session.displayed_document();
  for(auto* grid:grids_) {
    const auto id=hovered_material(*panel_);const auto found=std::ranges::find(grid->chips(),id,&SwatchChip::id);
    grid->highlight(found==grid->chips().end()?-1:int(found-grid->chips().begin()));
  }
  for(auto* grid:grids_)for(std::size_t i=0;i<grid->chips().size();++i) {
    const auto& chip=grid->chips()[i];
    if(!grid->visibleRegion().intersects(grid->chipRect(int(i)))) {grid->setThumbnail(int(i),{});continue;}
    if(editor_.timeline.playing())continue;
    if(core::is_material(doc,chip.id)) {
      // A Material object's live thumbnail: its evaluated Base Color (procedural-materials.md 9).
      const auto image=procedural_thumbnails_->lookup(editor_.frame.scene(),chip.id,64);
      if(!image.isNull())grid->setThumbnail(int(i),image);
      continue;
    }
    if(!core::gltf_rendering_available())continue;
    const auto* item=doc.surface_materials.find(chip.id);if(!item || !item->graph)continue;
    const auto* reference=doc.raster.find_image(item->reference);
    // The Material graph supplies the look (its Surface Output and program), so edits in the
    // graph or the Surface tab change the key and redraw the thumbnail.
    core::ResolvedSurfaceMaterial resolved;
    resolved.material=chip.id;
    resolved.surface=core::new_surface_material();
    (void)core::apply_shader_graph(doc,chip.id,double(editor_.timeline.current_frame()),resolved);
    const auto key=MaterialThumbnailStore::key(resolved,QString::fromStdString(item->source_revision+(reference?reference->digest:std::string{})));
    const auto image=thumbnails_->lookup(key);
    if(!image.isNull()) {
      grid->setThumbnail(int(i),image);
      continue;
    }
    // Keep the last thumbnail until the new one is ready. While a value is being
    // dragged, render none: each one draws and reads back on the GPU the canvas
    // presents with, which stalled scrubbing. The drag's commit renders the result.
    if(editor_.session.transaction_active())continue;
    if(chip.thumbnail.isNull())grid->setThumbnail(int(i),image);
    thumbnails_->request(key,std::move(resolved));
  }
}
void MaterialControls::refresh() {
  const auto& doc=editor_.session.document();
  // A new document, or the user selecting objects or tracks, returns Attributes to them.
  // The picked Materials stay, so Apply can put them on the new selection.
  if(session_!=editor_.session.document_session_generation())picked_.clear();
  if(session_!=editor_.session.document_session_generation() || object_selection_!=editor_.session.selection() ||
      editor_.timeline.timeline_selection().inspect_tracks)selected_.clear();
  object_selection_=editor_.session.selection();
  session_=editor_.session.document_session_generation();
  // A new or duplicated Material is picked and scrolled into view, not inspected; an open
  // Node Graph switches to it like a single click.
  const bool reveal=material_selection_generation_!=editor_.materials.selection_generation();
  if(reveal) {
    material_selection_generation_=editor_.materials.selection_generation();
    picked_={editor_.materials.selected_material()};
    if(const auto ref=material_graph_ref(doc,picked_.front());ref && node_graph_show())
      node_graph_show()(*ref);
  }
  std::erase_if(selected_,[&](const auto& id){return !doc.surface_materials.find(id);});
  std::erase_if(picked_,[&](const auto& id){return !doc.surface_materials.find(id) && !core::is_material(doc,id);});
  editor_.materials.inspect_materials(selected_);
  sync_rail();
  std::vector<core::Uuid> groups;
  for(const auto& item:doc.surface_materials.all().items)
    if(!item.reference.empty() && std::ranges::find(groups,item.reference)==groups.end())groups.push_back(item.reference);
  groups.push_back({});
  const auto procedural=material_objects(doc);
  if(!procedural.empty())groups.push_back(procedural_group());
  procedural_thumbnails_->retain(procedural);
  if(groups!=groups_) {
    while(auto* item=list_->takeAt(0)){delete item->widget();delete item;}
    grids_.clear();groups_=groups;
    for(const auto& group:groups_) {
      const auto* image=doc.raster.find_image(group);
      // Imported references and Material objects keep a group title; document
      // Materials sit under the rail without one.
      if(image || group==procedural_group()) {
        auto* title=new QLabel(image?QString::fromStdString(image->name):QStringLiteral("Procedural"),panel_->widget());
        if(group==procedural_group())bind_attribute_help(title,QStringLiteral("surface_material.procedural"));
        list_->addWidget(title);
      }
      auto* grid=new SwatchChipGrid({.hovered=[this,index=grids_.size()](int chip) {
         const auto& chips=grids_[index]->chips();
         hover_material(*panel_,chip>=0 && std::size_t(chip)<chips.size()?chips[std::size_t(chip)].id:core::Uuid{});
       },.clicked=[this,index=grids_.size()](int chip,Qt::KeyboardModifiers modifiers) {
        const auto& chips=grids_[index]->chips();
        if(chip>=0 && std::size_t(chip)<chips.size())select(chips[std::size_t(chip)].id,modifiers);
      },.activated=[this,index=grids_.size()](int chip) {
        const auto& chips=grids_[index]->chips();
        if(chip>=0 && std::size_t(chip)<chips.size())inspect(chips[std::size_t(chip)].id);
      },.context=[this,index=grids_.size()](int chip,QPoint point) {
        const auto& chips=grids_[index]->chips();
        context(chip>=0 && std::size_t(chip)<chips.size()?chips[std::size_t(chip)].id:core::Uuid{},point);
      },.help=group==procedural_group()?QStringLiteral("surface_material.procedural"):QString{}},false,panel_->widget());
      bind_attribute_help(grid,group==procedural_group()?QStringLiteral("surface_material.procedural"):QStringLiteral("surface_material.item"));
      list_->addWidget(grid);grids_.push_back(grid);
    }
  }
  const auto& shown=editor_.session.displayed_document();
  for(std::size_t group=0;group<groups_.size();++group) {
    std::vector<SwatchChip> chips;
    if(groups_[group]==procedural_group())for(const auto& id:procedural) {
      const auto* object=doc.object_of(id);
      chips.push_back({SwatchChip::Source::material,id,core::Color{128,128,128,255},
        QString::fromStdString(object && !object->name.empty()?object->name:std::string("Material")),core::SwatchType::global,
        false,false,std::ranges::find(picked_,id)!=picked_.end()});
    }
    for(const auto& item:doc.surface_materials.all().items)if(item.reference==groups_[group]) {
      // The chip shows the Surface Output's Base Color as the shown frame has it (keyed
      // values); a Material created since the last evaluation shows its authored value.
      const auto* graph=shown.surface_materials.graph(item.id);
      if(!graph)graph=doc.surface_materials.graph(item.id);
      const auto* output=graph?core::shader_surface_output(*graph):nullptr;
      const auto* value=output?core::graph_shader_value(*output,core::kShaderBaseColor):nullptr;
      const auto* base=value?std::get_if<core::Color>(value):nullptr;
      const auto color=base?core::color_in_space(*base,core::ColorSpace::srgb):core::Color{153,153,153,255};
      const bool animated=std::ranges::any_of(doc.base_animation_tracks(),[&](const auto& track){return track.owner==item.id && !track.keys.empty();});
      chips.push_back({SwatchChip::Source::material,item.id,color,QString::fromStdString(item.name),core::SwatchType::global,
        animated,false,std::ranges::find(picked_,item.id)!=picked_.end()});
    }
    const auto& previous=grids_[group]->chips();
    for(auto& chip:chips)if(const auto old=std::ranges::find(previous,chip.id,&SwatchChip::id);old!=previous.end())chip.thumbnail=old->thumbnail;
    grids_[group]->setChips(std::move(chips),list_view_,true);
  }
  if(reveal && !picked_.empty())QTimer::singleShot(0,panel_,[this] {
    if(picked_.empty())return;
    for(auto* parent=panel_->parentWidget();parent;parent=parent->parentWidget())
      if(auto* dock=qobject_cast<QDockWidget*>(parent)) {
        dock->show();dock->raise();break;
      }
    // A new document-material group can change the scroll content's minimum
    // height. Resolve that pending layout before mapping the new chip to it.
    list_->activate();
    panel_->widget()->adjustSize();
    for(auto* grid:grids_)for(std::size_t i=0;i<grid->chips().size();++i)if(grid->chips()[i].id==picked_.front()) {
      const auto point=grid->mapTo(panel_->widget(),grid->chipRect(int(i)).center());
      panel_->ensureVisible(point.x(),point.y(),24,24);return;
    }
  });
  if(selected_.empty())return;
  (void)refresh_graph_surface();
  InspectorRefresh::refresh_animation(basic_);InspectorRefresh::refresh_animation(surface_);
}

// Every selected Material has a graph: Basic keeps the name, Surface shows the Surface
// Output's unconnected inputs and settings, edited at their graph addresses on every
// selected Material (shader-graph.md 10.2, 10.5). Returns false otherwise.
bool MaterialControls::refresh_graph_surface() {
  const auto& doc=editor_.session.document();
  struct Output final {core::NodeGraphRef ref;const core::PropertyGraphNode* node;};
  std::vector<Output> outputs;
  for(const auto& id:selected_) {
    const auto* graph=doc.surface_materials.graph(id);
    const auto* node=graph?core::shader_surface_output(*graph):nullptr;
    if(!node){graph_structure_.clear();graph_rows_.clear();return false;}
    outputs.push_back({core::NodeGraphRef{id,graph->id},node});
  }
  const auto* type=core::graph_shader_type(core::PropertyGraphNodeKind::shader_output);
  if(!type)return false;
  // Rebuild only on a new selection or a changed connection; values refresh in place.
  std::vector<std::string> structure;
  for(const auto& output:outputs) {
    structure.push_back(output.ref.owner.text());
    for(const auto& input:output.node->inputs)structure.push_back(input?input->text():std::string{});
    // Texture sources show in the rows' texture buttons.
    for(const auto& node:doc.surface_materials.graph(output.ref.owner)->nodes)
      if(node.texture_source.kind!=core::GraphTextureSourceKind::none)
        structure.push_back(node.id.text()+std::to_string(int(node.texture_source.kind))+node.texture_source.target.text()+
                            node.texture_source.channel);
  }
  if(structure!=graph_structure_) {
    graph_structure_=std::move(structure);graph_rows_.clear();
    clear_form(basic_form_);clear_form(surface_form_);
    const std::array<std::string_view,1> prefixes{"surface_material.name"};
    for(const auto& descriptor:editor_.properties.common_properties({},prefixes,&selected_))
      if(descriptor.id=="surface_material.name")rows_.add_text(*basic_form_,descriptor);
    const auto addresses=[this,outputs](std::string_view field) {
      std::vector<core::AnimationPropertyAddress> result;
      for(const auto& output:outputs) {
        const auto node=output.node->id;
        const auto more=graph_node_card_addresses(editor_,output.ref,[node](const core::Uuid& id){return id==node;},node,field);
        result.insert(result.end(),more.begin(),more.end());
      }
      return result;
    };
    const auto count=core::graph_native_input_count(core::PropertyGraphNodeKind::shader_output);
    const auto add_row=[&](QFormLayout* form,QWidget* owner,std::size_t index) {
      const auto& spec=type->properties[index];
      auto* row=new NodeGraphNativeRow(editor_,*outputs.front().node,spec,"Surface Output",addresses,changed_,failed_,owner);
      row->setObjectName(QStringLiteral("materialSurfaceRow_%1").arg(QString::fromStdString(spec.id)));
      // A connected input shows as connected, as on its node card; mixed: edits the rest.
      const auto port=count+index;
      const bool connected=std::ranges::all_of(outputs,[port](const Output& output) {
        return port<output.node->inputs.size() && output.node->inputs[port];
      });
      if(connected) {
        row->setEnabled(false);
        row->setToolTip(QStringLiteral("Connected in the Material graph; edit the node that drives it."));
      }
      form->addRow(row);
      graph_rows_.push_back(row);
      if(std::ranges::find(kSurfaceTextureInputs,std::string_view(spec.id))!=kSurfaceTextureInputs.end())
        form->addRow(surface_texture_button(spec.id,spec.label));
    };
    // The main inputs first, the rest in folded sections, as on the Surface Output card.
    std::vector<bool> placed(type->properties.size());
    for(const auto& section:node_graph_surface_sections()) {
      QFormLayout* form=surface_form_;
      QWidget* owner=surface_->widget();
      if(!section.title.empty()) {
        auto* body=new QWidget(surface_->widget());
        form=new QFormLayout(body);
        form->setContentsMargins(0,0,0,0);
        const auto title=QString::fromUtf8(section.title.data(),qsizetype(section.title.size()));
        auto* group=new CollapsibleAttributeSection(title,body,surface_->widget());
        group->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
        const auto folded=surface_folds_.find(title);
        group->setDefaultExpanded(false);
        if(folded!=surface_folds_.end())group->setExpanded(folded->second);
        bind_attribute_help(group->findChild<QToolButton*>("attributeSectionHeader"),
                            QString::fromUtf8(section.help.data(),qsizetype(section.help.size())));
        QObject::connect(group->findChild<QToolButton*>("attributeSectionHeader"),&QToolButton::toggled,group,
                [this,title](bool expanded){surface_folds_[title]=expanded;});
        surface_form_->addRow(group);
        owner=body;
      }
      for(const auto property:section.properties) {
        const auto at=std::ranges::find(type->properties,property,&core::NativeGraphProperty::id);
        if(at==type->properties.end())continue;
        const auto index=std::size_t(at-type->properties.begin());
        placed[index]=true;
        add_row(form,owner,index);
      }
      // Normal is a socket without a value; its button adds a Normal Map with its texture.
      if(section.title.empty())form->addRow(surface_texture_button(core::kShaderNormalSocket,"Normal"));
    }
    for(std::size_t index=0;index<placed.size();++index)if(!placed[index])add_row(surface_form_,surface_->widget(),index);
  }
  for(const auto& row:graph_rows_)if(row)static_cast<NodeGraphNativeRow*>(row.data())->refresh();
  return true;
}
// A Surface row's texture button (shader-graph.md 10.2): choosing an image, artboard, group or
// Material object channel creates the texture node (and a Normal Map for Normal), wires it and
// selects it; an input already driven by a texture node changes that node's source. None
// disconnects the input.
QWidget* MaterialControls::surface_texture_button(std::string_view input,std::string_view label) {
  const auto& doc=editor_.session.document();
  GraphTexturePickerOptions options;
  options.help=QStringLiteral("shader_graph.surface.texture");
  options.label=QStringLiteral("%1 Texture").arg(QString::fromUtf8(label.data(),qsizetype(label.size())));
  options.tooltip=QStringLiteral("Choose a texture for %1").arg(QString::fromUtf8(label.data(),qsizetype(label.size())));
  options.none_tooltip=QStringLiteral("Disconnect this input");
  options.failed=failed_;
  for(const auto& id:selected_) {
    const auto* graph=doc.surface_materials.graph(id);
    const auto* output=graph?core::shader_surface_output(*graph):nullptr;
    if(!output)continue;
    const auto port=input==core::kShaderNormalSocket?std::size_t{0}:core::graph_property_port(*output,input);
    std::optional<core::GraphTextureSource> source;
    if(port<output->inputs.size() && output->inputs[port]) {
      // The texture node driving it, directly or through a Normal Map.
      const auto* driver=&*std::ranges::find(graph->nodes,*output->inputs[port],&core::PropertyGraphNode::id);
      if(driver->kind==core::PropertyGraphNodeKind::shader_normal_map) {
        const auto color=core::graph_property_port(*driver,"shader.normal_color");
        const auto next=color<driver->inputs.size()?driver->inputs[color]:std::nullopt;
        const auto found=next?std::ranges::find(graph->nodes,*next,&core::PropertyGraphNode::id):graph->nodes.end();
        driver=found==graph->nodes.end()?nullptr:&*found;
      }
      if(driver && core::graph_shader_texture(driver->kind))source=driver->texture_source;
    }
    const auto shown=source.value_or(core::GraphTextureSource{});
    if(options.current && *options.current!=shown)options.mixed=true;
    else if(!options.current)options.current=shown;
  }
  options.apply=[this,input=std::string(input)](core::GraphTextureSource source,const core::ImageIntent* prepared) {
    gesture_.commit();
    std::vector<core::Uuid> created;
    const auto result=editor_.materials.set_surface_texture(selected_,input,std::move(source),prepared,&created);
    if(!result.ok){failed_(QString::fromStdString(result.message));return;}
    changed_();
    // Select the texture node so its mapping and Interpretation are at hand. Deferred: the
    // selection rebuilds Attributes, which owns this picker.
    if(selected_.size()==1 && created.size()==1) {
      const auto material=selected_.front();
      QTimer::singleShot(0,surface_,[this,material,node=created.front()] {
        const auto* graph=editor_.session.document().surface_materials.graph(material);
        if(graph)(void)editor_.session.select_graph_nodes(core::GraphNodeSelection{{material,graph->id},{node}});
      });
    }
  };
  return graph_texture_source_picker(editor_,std::move(options),surface_->widget());
}
void MaterialControls::clear_selection() {
  selected_.clear();
  editor_.materials.inspect_materials({});
}
}

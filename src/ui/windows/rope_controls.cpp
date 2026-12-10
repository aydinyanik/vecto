#include "rope_controls.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "collapsible_attribute_section.hpp"

namespace vecto::ui::windows {
namespace {
// Units live in the value so related rows fit side by side.
QString rope_suffix(double core::RopeIntent::* member) {
  if(member==&core::RopeIntent::stretchiness)return QStringLiteral(" %");
  if(member==&core::RopeIntent::mass_per_length)return QStringLiteral(" kg/m");
  if(member==&core::RopeIntent::bend_frequency)return QStringLiteral(" Hz");
  return {};
}
}

RopeControls::RopeControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent,
    std::function<std::optional<core::Uuid>(QPoint)> object_at_global)
  :QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  auto* outer=new QVBoxLayout(this);outer->setContentsMargins(4,4,4,4);outer->setSpacing(4);outer->setAlignment(Qt::AlignTop);
  // Grouped like FLIP Fluid: rest-curve sampling, material response, then pins.
  auto* layout=add_attribute_group(outer,"Rope",this).column;
  auto* material=add_attribute_group(outer,"Material",this).column;
  auto* pins=add_attribute_group(outer,"Pins",this).column;
  add_=button("Add Rope","rope.add",[this]{return editor_.physics.add_ropes();},layout);
  enabled_=new MixedStateCheckBox("Enabled",this);enabled_->setObjectName("rope.enabled");layout->addWidget(enabled_);
  bind_check_default(enabled_, true);
  connect(enabled_,&QCheckBox::clicked,this,[this](bool on){finish(editor_.physics.edit_ropes([=](auto& r){r.enabled=on;}));});
  self_collision_=new MixedStateCheckBox("Self-collision",this);self_collision_->setObjectName("rope.self_collision");self_collision_->setAccessibleName("Rope self-collision");layout->addWidget(self_collision_);
  bind_check_default(self_collision_, false);
  connect(self_collision_,&QCheckBox::clicked,this,[this](bool value){if(!refreshing_)finish(editor_.physics.edit_ropes([=](auto& r){r.self_collision=value;}));});
  pair_property_rows(layout,enabled_,self_collision_);
  for(const auto& f:core::kRopeNumbers) {
    const bool sampling=f.member==&core::RopeIntent::diameter||f.member==&core::RopeIntent::segment_length||
        f.member==&core::RopeIntent::chord_error||f.member==&core::RopeIntent::smoothing;
    const auto suffix=rope_suffix(f.member);
    auto* row=ui::make_numeric_field(QString::fromUtf8(f.label),core::RopeIntent{}.*f.member,{.object_name=f.id,
        .accessible_name=QString::fromUtf8(f.label)+(suffix.isEmpty()?QString{}:QStringLiteral(" (%1)").arg(suffix.trimmed())),
        .minimum=f.low,.maximum=f.high,.decimals=3,.step=f.step,.fine=f.step*.1,
        .keyboard_tracking=false},this);(sampling?layout:material)->addWidget(row);
    auto* field=row->editor();numbers_.push_back(field);field->setSuffix(suffix);
    field->setToolTip("Constant during simulation; edits rebuild from the rest Curve. Shift: fine, Ctrl: coarse.");
    if(f.member==&core::RopeIntent::bend_frequency)
      field->setToolTip("Bending frequency in Hz for a 1 m rope. Constant during simulation; edits rebuild from the rest Curve. Shift: fine, Ctrl: coarse.");
    if(f.member==&core::RopeIntent::stretchiness) {
      field->setToolTip("0: firm, 100: soft. Material stretchiness is independent of Max segment length. Can be animated.");
      stretch_key_=authored_property_key(editor_,f.id,changed_,failed_,field,row);
      row->setLeadingWidget(stretch_key_);
    }
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,member=f.member](double v){
      if(refreshing_)return;
      if(!numeric_edit_.begin("Rope Attributes"))return;
      const auto result=member==&core::RopeIntent::stretchiness
          ?editor_.properties.stream_properties({{core::kRopeStretchiness,v}}):editor_.physics.edit_ropes([=](auto& r){r.*member=v;});
      if(!result.ok)failed_(QString::fromStdString(result.message));changed_();
    });
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{numeric_edit_.commit();});
    field->setEditingCanceledCallback([this]{numeric_edit_.cancel();});
  }
  // kRopeNumbers order: diameter, segment, chord error, stretchiness, mass, drags, friction,
  // restitution, smoothing, bend frequency, bend damping.
  const auto row_of=[this](std::size_t i){return numbers_[i]->parentWidget();};
  pair_property_rows(layout,row_of(0),row_of(1));
  pair_property_rows(layout,row_of(2),row_of(9));
  pair_property_rows(material,row_of(3),row_of(4));
  pair_property_rows(material,row_of(7),row_of(8));
  pair_property_rows(material,row_of(5),row_of(6));
  pair_property_rows(material,row_of(10),row_of(11));
  button("Use Current Stroke Thickness","rope.stroke_thickness",[this]{return editor_.physics.edit_ropes([this](auto& r){r.diameter=core::rope_stroke_diameter(editor_.session.document(),r.owner).value_or(-1.);});},layout);
  summary_=new QLabel(this);summary_->setWordWrap(true);layout->addWidget(summary_);
  button("Reset Simulation","rope.reset",[this]{return editor_.physics.reset_simulation();},layout);
  button("Create Endpoint Pin Set","rope.endpoints",[this]{return editor_.physics.create_rope_endpoint_pins();},pins);
  pins->addWidget(new QLabel("World pin sets",this));
  pins_=new QVBoxLayout;pins->addLayout(pins_);
  picker_=pinPicker({});picker_->setObjectName("rope.pin_picker");pins->addWidget(picker_);
  add_pin_=new QPushButton("+ Add pin set",this);add_pin_->setObjectName("rope.pin_add");pins->addWidget(add_pin_);
  connect(add_pin_,&QPushButton::clicked,this,[this]{pin_draft_=true;refresh();});
  attachments_=new RopeAttachmentControls(editor_,changed_,failed_,object_at_global,this);pins->addWidget(attachments_);
  refresh();
}

void RopeControls::refresh() {
  if(numeric_edit_)return;refreshing_=true;
  std::vector<const core::RopeIntent*> values;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* r=editor_.session.document().physics.rope(id))values.push_back(r);
  setVisible(!values.empty());add_->setVisible(values.size()!=editor_.session.inspected_selection().ordered.size());
  for(std::size_t i=0;i<numbers_.size();++i){auto* n=numbers_[i];const auto m=core::kRopeNumbers[i].member;
    if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      n->setLengthUnit(i<3||m==&core::RopeIntent::smoothing?std::optional{board->settings.unit}:std::nullopt);
    if(const auto suffix=rope_suffix(m);!suffix.isEmpty())n->setSuffix(suffix);
    const auto value=[&](const core::RopeIntent* r) {
      const auto* shown=m==&core::RopeIntent::stretchiness?editor_.session.displayed_document().physics.rope(r->owner):r;
      return (shown?shown:r)->*m;
    };
    const bool mixed=!values.empty()&&std::ranges::any_of(values,[&](const auto* r){return value(r)!=value(values[0]);});
    set_numeric_mixed(*n,mixed,values.empty()?std::nullopt:std::optional{value(values[0])});n->setEnabled(!values.empty());}
  if(stretch_key_)stretch_key_->refresh();
  {QSignalBlocker block(enabled_);const bool mixed=!values.empty()&&std::ranges::any_of(values,[&](const auto* r){return r->enabled!=values[0]->enabled;});
    enabled_->setCheckState(mixed?Qt::PartiallyChecked:!values.empty()&&values[0]->enabled?Qt::Checked:Qt::Unchecked);enabled_->setEnabled(!values.empty());}
  refreshPins(values.size()==1&&editor_.session.inspected_selection().ordered.size()==1?values[0]:nullptr);
  {QSignalBlocker block(self_collision_);const bool mixed=!values.empty()&&std::ranges::any_of(values,[&](const auto* r){return r->self_collision!=values[0]->self_collision;});
    self_collision_->setCheckState(mixed?Qt::PartiallyChecked:!values.empty()&&values[0]->self_collision?Qt::Checked:Qt::Unchecked);self_collision_->setEnabled(!values.empty());}
  attachments_->refresh();
  std::size_t segments{},pins{};double mass{};
  for(const auto& d:editor_.frame.physics_definitions())for(const auto& r:d.ropes)
    if(std::ranges::find(editor_.session.inspected_selection().ordered,r.owner)!=editor_.session.inspected_selection().ordered.end()) {
      segments+=r.bodies.size();pins+=std::ranges::count(r.pinned,true);for(const auto& b:r.bodies)mass+=editor_.frame.physics_mass(b).value_or(0.);
    }
  summary_->setText(QStringLiteral("%1 segments · %2 World pins · %3 kg").arg(segments).arg(pins).arg(mass,0,'g',5));
  for(const auto* r:values) {
    const auto width=core::rope_stroke_diameter(editor_.session.document(),r->owner);
    if(!width){summary_->setText(summary_->text()+"\nVariable, multiple or transformed strokes may differ from the constant physical thickness.");break;}
    if(*width>r->diameter+1e-6){summary_->setText(summary_->text()+"\nThe visible stroke is wider than the physical diameter.");break;}
  }
  if(const auto& warning=editor_.evaluation.evaluation_warning();warning&&!warning->detail.empty())
    summary_->setText(summary_->text()+"\n"+QString::fromStdString(warning->detail));
  refreshing_=false;
}

std::vector<core::SelectionSetRef> RopeControls::pinReferences(const core::RopeIntent& rope) {
  std::vector<core::SelectionSetRef> refs;
  for(const auto& tag:rope.pin_tags)refs.push_back({rope.owner,"points/"+tag.text()});
  for(const auto& key:rope.pin_outputs)refs.push_back({rope.owner,key});
  return refs;
}

bool RopeControls::acceptsPin(const core::SelectionSetRef& ref) const {
  if(editor_.session.inspected_selection().ordered.size()!=1||editor_.session.inspected_selection().ordered[0]!=ref.owner)return false;
  if(ref.key.starts_with("points/"))return findTag(core::Uuid{ref.key.substr(7)})!=nullptr;
  const auto* loom=editor_.session.document().find_generate_modifier(ref.owner);
  return loom&&loom->kind==core::GenerateModifierKind::point_loom&&ref.key.starts_with("generated/")&&
    !selection_set_name(editor_.session.document(),ref,true).isEmpty();
}

auto RopeControls::pinPicker(std::optional<core::SelectionSetRef> assigned) -> PinPicker* {
  auto* row=new PinPicker({[this,assigned](std::optional<core::SelectionSetRef> id){
    if(editor_.session.inspected_selection().ordered.size()!=1||(id&&!acceptsPin(*id)))return;
    const auto* rope=editor_.session.document().physics.rope(editor_.session.inspected_selection().ordered[0]);if(!rope)return;
    if(!assigned&&!id){pin_draft_=false;refresh();return;}
    auto refs=pinReferences(*rope);
    if(assigned&&std::ranges::find(refs,*assigned)==refs.end())return;
    if(id&&id!=assigned&&std::ranges::find(refs,*id)!=refs.end()) {
      failed_("This pin set is already assigned.");return;
    }
    if(assigned){if(id)*std::ranges::find(refs,*assigned)=*id;else std::erase(refs,*assigned);}
    else if(id)refs.push_back(*id);
    const auto result=editor_.physics.edit_ropes([=](auto& r){
      r.pin_tags.clear();r.pin_outputs.clear();
      for(const auto& ref:refs)if(ref.key.starts_with("points/"))r.pin_tags.push_back(core::Uuid{ref.key.substr(7)});
        else r.pin_outputs.push_back(ref.key);
    });
    if(result.ok)pin_draft_=false;finish(result);
  },[this](const core::SelectionSetRef& ref){
    if(ref.key.starts_with("points/"))if(const auto* t=findTag(core::Uuid{ref.key.substr(7)}))
      return QStringLiteral("%1 (%2 points)").arg(QString::fromStdString(t->name)).arg(t->members.size());
    const auto name=selection_set_name(editor_.session.document(),ref);
    return name.isEmpty()?QStringLiteral("Deleted pin set (inactive)"):name;
  },{},[this](const QMimeData* mime)->std::optional<core::SelectionSetRef>{
    if(const auto ref=selection_set_from_mime(mime);ref&&acceptsPin(*ref))return ref;
    if(!mime||!mime->hasFormat("application/x-vecto-point-tag-reference"))return {};
    const auto parts=QString::fromUtf8(mime->data("application/x-vecto-point-tag-reference")).split('|');
    if(parts.size()!=2)return {};
    core::SelectionSetRef ref{core::Uuid{parts[0].toStdString()},"points/"+parts[1].toStdString()};return acceptsPin(ref)?std::optional{ref}:std::nullopt;
  },[this](const QModelIndex& row)->std::optional<core::SelectionSetRef>{
    const auto ref=selection_set_from_index(row);return ref&&acceptsPin(*ref)?ref:std::nullopt;
  }},this);
  row->setLabels("World pin set","Choose pin set...","Pick or drop a point selection set from this Curve or Point Loom. Members are pinned at simulation start.","Remove pin set assignment");
  row->setClearWhenEmpty(!assigned);row->setReference(assigned);return row;
}

void RopeControls::refreshPins(const core::RopeIntent* rope) {
  const auto owner=rope?std::optional{rope->owner}:std::nullopt;
  const auto tags=rope?pinReferences(*rope):std::vector<core::SelectionSetRef>{};
  if(owner!=pin_owner_||tags!=pin_tags_) {
    pin_draft_=tags.empty();pin_owner_=owner;pin_tags_=tags;pin_rows_.clear();
    while(auto* item=pins_->takeAt(0)){if(auto* w=item->widget()){w->hide();w->setObjectName({});w->deleteLater();}delete item;}
    for(const auto& id:tags){auto* row=pinPicker(id);row->setObjectName("rope.pin."+QString::fromStdString(id.key.starts_with("points/")?id.key.substr(7):id.key));pins_->addWidget(row);pin_rows_.push_back(row);}
  }
  for(std::size_t i=0;i<tags.size();++i)pin_rows_[i]->setReference(tags[i]);
  picker_->setEnabled(rope!=nullptr);picker_->setReference({});picker_->setVisible(!rope||pin_draft_);
  add_pin_->setVisible(rope&&!pin_draft_);
}

QPushButton* RopeControls::button(QString label,QString id,std::function<core::ActionResult()> action,QVBoxLayout* layout) {auto* b=new QPushButton(label,this);b->setObjectName(id);b->setAccessibleName(label);layout->addWidget(b);connect(b,&QPushButton::clicked,this,[this,action]{finish(action());});return b;}

const core::PointSelectionTag* RopeControls::findTag(const core::Uuid& id) const {
  if(editor_.session.inspected_selection().ordered.size()!=1)return nullptr;
  const auto* p=editor_.session.document().find_path(editor_.session.inspected_selection().ordered[0]);if(!p)return nullptr;
  const auto t=std::ranges::find(p->point_selection_tags,id,&core::PointSelectionTag::id);return t==p->point_selection_tags.end()?nullptr:&*t;
}

void RopeControls::finish(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();refresh();}

}  // namespace vecto::ui::windows

#include "surface_map_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "fx_source_picker.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {
SurfaceMapEffectControls::SurfaceMapEffectControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent)
    : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("SurfaceMapEffectControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
  const auto glass=[](const S& s) {return s.mode==core::SurfaceMapMode::refraction;};
  const auto reflection=[](const S& s) {return s.mode==core::SurfaceMapMode::reflection;};
  const auto assigned=[](const S& s) {return s.source==core::SurfaceMapSource::object;};
  add(combo("Mode","mode",&S::mode,&P::mode,{"Refraction","Reflection"}));
  setToolTip("Refraction uses the incoming luminance as relief. Reflection reads incoming normal-map RGB. FX Opacity mixes with that stack input, including normal RGB.");
  add(combo("Normal Convention","convention",&S::convention,&P::convention,{"OpenGL (+Y)","DirectX (-Y)"}),reflection);
  add(combo("Source","source",&S::source,&P::source,{"Artwork Behind","Image / Live Object"}));
  add(source_picker(false),assigned);
  auto* edges=combo("Image Edges","edge",&S::edge,&P::edge,{"Transparent","Clamp","Repeat","Mirror"});
  edges->setToolTip("Tiling at assigned source-frame edges. Artwork Behind is transparent beyond the current compositing layer.");add(edges);
  add(number("IOR","ior",&S::ior,&P::ior,1,3,.01),glass);
  add(number("Thickness","thickness",&S::thickness,&P::thickness,0,10000,1),glass);
  add(number("Height Strength","height_strength",&S::height_strength,&P::height_strength,0,100,.1),glass);
  add(number("Smoothing","smoothing",&S::smoothing,&P::smoothing,.1,100,.1),glass);
  add(number("Dispersion","dispersion",&S::dispersion,&P::dispersion,0,1,.01),glass);
  auto* frost=number("Roughness","roughness",&S::roughness,&P::roughness,0,100,.1);
  frost->setToolTip("Frosted source sampling in owner-local units; the glass silhouette and holes stay sharp. Fields can open clear areas.");add(frost);
  add(new AttributeGroupTitle("Mapping",this));
  add(number("Source Rotation","rotation",&S::rotation,&P::rotation,-36000,36000,1));
  add(number("Source Scale","scale",&S::scale,&P::scale,.01,100,.01));
  add(pair("Source Offset",number("X","offset_x",&S::offset_x,&P::offset_x,-10000,10000,1),
      number("Y","offset_y",&S::offset_y,&P::offset_y,-10000,10000,1)));
  add(pair("Flip",check("X","flip_x",&S::flip_x,&P::flip_x),check("Y","flip_y",&S::flip_y,&P::flip_y)));
  auto* frame=pair("Source Frame",number("W","frame_width",&S::frame_width,&P::frame_width,1,10000,1),
      number("H","frame_height",&S::frame_height,&P::frame_height,1,10000,1));
  frame->setToolTip("Fixed capture frame centered on the source object's origin, in document units. Deformation is not automatically fitted away.");add(frame,assigned);
  add(new AttributeGroupTitle("Reflection",this));
  add(source_picker(true),glass);
  add(number("Reflection Amount","reflection_amount",&S::reflection_amount,&P::reflection_amount,0,1,.01));
  add(number("Reflection Rotation","reflection_rotation",&S::reflection_rotation,&P::reflection_rotation,-36000,36000,1),glass);
  add(number("Reflection Scale","reflection_scale",&S::reflection_scale,&P::reflection_scale,.01,100,.01),glass);
  add(pair("Reflection Offset",number("X","reflection_offset_x",&S::reflection_offset_x,&P::reflection_offset_x,-10000,10000,1),
      number("Y","reflection_offset_y",&S::reflection_offset_y,&P::reflection_offset_y,-10000,10000,1)),glass);
  add(pair("Reflection Frame",number("W","reflection_frame_width",&S::reflection_frame_width,&P::reflection_frame_width,1,10000,1),
      number("H","reflection_frame_height",&S::reflection_frame_height,&P::reflection_frame_height,1,10000,1)),glass);
  add(new AttributeGroupTitle("Reflection Response",this));setup_response();hide();
}
SurfaceMapEffectControls::~SurfaceMapEffectControls() {
  destroying_=true;if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SurfaceMapEffectControls::gestureActive() const {return static_cast<bool>(gesture_) || (response_ && response_->gestureActive());}
void SurfaceMapEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::surface_map;setVisible(active_);if (active_) refresh();
}
auto SurfaceMapEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t:gesture_?gesture_.effects():selected_(core::EffectType::surface_map)) {
    if (std::ranges::any_of(result,[&](const auto& value) {return value.selection==t;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);if (!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==core::EffectType::surface_map)
      result.push_back({t,found->surface_map,found->surface_source,found->surface_reflection_source});
  }return result;
}
std::vector<core::AnimationPropertyAddress> SurfaceMapEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}
void SurfaceMapEffectControls::bind(QWidget* field,const char* name) {
  const auto id=std::string("surface_map.")+name;field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}
core::EffectProperties SurfaceMapEffectControls::properties(const P& patch) {core::EffectProperties p;p.surface_map=patch;return p;}
void SurfaceMapEffectControls::add(QWidget* widget,std::function<bool(const S&)> predicate) {
  layout_->addWidget(widget);if (predicate) visibility_.push_back({widget,std::move(predicate)});
}
QWidget* SurfaceMapEffectControls::row(const char* label,QWidget* field) {
  auto* widget=new QWidget(this);auto* layout=new QHBoxLayout(widget);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  auto* caption=new QLabel(label,widget);caption->setBuddy(field);layout->addWidget(caption);layout->addWidget(field,1);return widget;
}
QWidget* SurfaceMapEffectControls::pair(const char* label,QWidget* x,QWidget* y) {
  auto* widget=new QWidget(this);auto* layout=new QHBoxLayout(widget);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  layout->addWidget(x,1);layout->addWidget(y,1);return row(label,widget);
}
QWidget* SurfaceMapEffectControls::number(const char* label,const char* name,double S::* member,
    std::optional<double> P::* edit,double low,double high,double step) {
  auto* wrapper=ui::make_numeric_field(label,S{}.*member,{.accessible_name=QStringLiteral("Surface Map ")+name,
      .minimum=low,.maximum=high,.decimals=3,.step=step},this);
  auto* field=wrapper->editor();bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().settings.*member;
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;}),first);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit](double value) {
    if (refreshing_) return;P patch;patch.*edit=value;stream(properties(patch));
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {commit();});field->setEditingCanceledCallback([this] {cancel();});
  return wrapper;
}
QWidget* SurfaceMapEffectControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member);field->setAccessibleName(name);bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().settings.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
    const QSignalBlocker blocker(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState value) {
    if (refreshing_ || value==Qt::PartiallyChecked) return;P p;p.*edit=value==Qt::Checked;apply(properties(p));
  });return field;
}
QWidget* SurfaceMapEffectControls::source_picker(bool reflection) {
  const auto name=reflection?"reflection_object":"source_object";
  auto* field=make_fx_source_picker(editor_,this,name,reflection?"Reflection Image / Object":"Source Image / Object",
      reflection?&core::EffectProperties::surface_reflection_source:&core::EffectProperties::surface_source,
      [this](const auto& p) { apply(p); });
  bind(field,name);
  updates_.push_back([field,reflection](const Entries& entries) {
    const auto first=reflection?entries.front().reflection:entries.front().source;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return (reflection?t.reflection:t.source)!=first;});
    field->setReference(first);field->setMixed(mixed);
  });return row(reflection?"Reflection Image / Object":"Image / Object",field);
}
bool SurfaceMapEffectControls::begin() {
  return gesture_.begin_effects("Edit Surface Map",[this]() -> const Entries& {return gesture_start_=targets();});
}
bool SurfaceMapEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),p))) return false;
  previewed_();return true;
}
void SurfaceMapEffectControls::apply(const core::EffectProperties& p) {if (refreshing_) return;if (gesture_) commit();if (stream(p)) commit();}
void SurfaceMapEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void SurfaceMapEffectControls::commit() {gesture_.commit();}
void SurfaceMapEffectControls::cancel() {gesture_.cancel();}
void SurfaceMapEffectControls::refresh_values() {
  if (gestureActive()) return;const auto entries=targets();if (entries.empty()) return;
  for (const auto& update:updates_) update(entries);
  for (const auto& [widget,predicate]:visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) {return predicate(t.settings);}));
  bindings_.refresh();
}
void SurfaceMapEffectControls::refresh() {
  if (!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}
#include "surface_map_response_controls.inc"
} // namespace vecto::ui::windows

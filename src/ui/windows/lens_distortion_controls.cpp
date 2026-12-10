#include "lens_distortion_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view s) { return QString::fromUtf8(s.data(),qsizetype(s.size())); }
}
LensDistortionControls::LensDistortionControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("LensDistortionControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  auto* root=new QVBoxLayout(this);root->setContentsMargins(0,0,0,0);root->setSpacing(5);
  // Lens is the shared page title; folded optical models precede the Output group.
  root->addWidget(section(core::LensSection::basic));
  for (const auto [kind,label]:{std::pair{core::LensSection::optics,"Optical Coefficients"},
      {core::LensSection::anamorphic,"Anamorphic"},{core::LensSection::fisheye,"Fisheye"}}) {
    auto* group=new CollapsibleAttributeSection(label,section(kind),this);group->setExpanded(false);root->addWidget(group);
  }
  root->addWidget(new AttributeGroupTitle("Output",this));root->addWidget(section(core::LensSection::output));
  hide();
}
LensDistortionControls::~LensDistortionControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool LensDistortionControls::gestureActive() const { return static_cast<bool>(gesture_); }
void LensDistortionControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) gesture_.release();
  if (gesture_) return;
  active_=effect && effect->type==core::EffectType::lens_distortion;setVisible(active_);if (active_) refresh();
}
auto LensDistortionControls::targets() const -> Entries {
  Entries result;
  for (const auto& target:gesture_?gesture_.effects():selected_(core::EffectType::lens_distortion)) {
    const auto* effects=editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found=std::ranges::find(*effects,target.effect,&core::EffectEntry::id);
    if (found!=effects->end() && found->type==core::EffectType::lens_distortion) result.push_back({target,*found});
  }
  return result;
}
void LensDistortionControls::bind(QWidget* field,std::string name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
    return result;
  }},[this] {refresh();changed_();},failed_,this);
}
QWidget* LensDistortionControls::control(const core::LensDistortionProperty& p,bool optical_alias) {
  const auto mixed=[&p](const Entries& entries) {
    const double first=p.read(entries.front().entry.lens_distortion);
    return std::ranges::any_of(entries,[&](const auto& t) {return p.read(t.entry.lens_distortion)!=first;});
  };
  QWidget* result{};
  if (!p.choices.empty()) {
    auto* field=new QComboBox(this);field->setObjectName(text(p.id));field->setAccessibleName(text(p.label));
    for (const auto choice:p.choices) field->addItem(text(choice));
    field->setPlaceholderText(QString(QChar(0x2014)));bind(field,std::string(p.id));
    updates_.push_back([field,&p,mixed](const Entries& entries) {
      const QSignalBlocker blocker(field);const bool m=mixed(entries);
      field->setProperty("vectoMixed",m);field->setCurrentIndex(m?-1:int(p.read(entries.front().entry.lens_distortion)));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,&p](int value) {if (value>=0) edit(p,value,false);});
    bind_property_default(field,int(p.default_value),[this,&p](int value) {edit(p,value,false);});
    result=new QWidget(this);auto* row=new QHBoxLayout(result);row->setContentsMargins(0,0,0,0);row->setSpacing(5);
    auto* label=new QLabel(text(p.label),result);label->setBuddy(field);row->addWidget(label);row->addWidget(field,1);
  } else {
    const double scale=optical_alias?1:p.display_scale;
    const auto label=optical_alias?(p.id.ends_with("k1")?QStringLiteral("K1"):QStringLiteral("K2")):text(p.label);
    auto* wrapper=ui::make_numeric_field(label,p.default_value*scale,
        {.object_name=text(p.id)+(optical_alias?".optical":""),.accessible_name=QStringLiteral("Lens Distortion ")+label,
         .minimum=p.minimum*scale,.maximum=p.maximum*scale,.decimals=scale==1 && p.step<1?4:2,.step=optical_alias?.01:p.step},this);
    auto* field=wrapper->editor();if (scale==100) field->setSuffix("%");
    if (p.id=="lens_distortion.axis_angle" || p.id=="lens_distortion.fov") field->setSuffix(QString(QChar(0x00b0)));
    if (p.id=="lens_distortion.k1") field->setToolTip("Negative: Barrel. Positive: Pincushion. This is the K1 coefficient.");
    if (p.id=="lens_distortion.k2") field->setToolTip("Outer curvature / moustache distortion. This is the K2 coefficient.");
    bind(field,std::string(p.id));
    updates_.push_back([field,&p,mixed,scale](const Entries& entries) {
      set_numeric_mixed(*field,mixed(entries),p.read(entries.front().entry.lens_distortion)*scale);
    });
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,&p,scale](double value) {edit(p,value/scale,true);});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gesture_.commit();});
    field->setEditingCanceledCallback([this] {gesture_.cancel();});result=wrapper;
  }
  if (p.id=="lens_distortion.fov" || p.id=="lens_distortion.projection")
    updates_.push_back([result](const Entries& entries) {result->setEnabled(std::ranges::any_of(entries,[](const auto& t) {
      return t.entry.lens_distortion.model==core::LensModel::fisheye;
    }));});
  return result;
}
QWidget* LensDistortionControls::section(core::LensSection kind) {
  auto* result=new QWidget(this);auto* root=new QVBoxLayout(result);root->setContentsMargins(0,0,0,0);root->setSpacing(5);
  const auto properties=core::lens_distortion_properties();
  if (kind==core::LensSection::optics) {root->addWidget(control(properties[0],true));root->addWidget(control(properties[1],true));}
  for (std::size_t i=0;i<properties.size();++i) {
    const auto& p=properties[i];if (p.section!=kind) continue;
    auto* widget=control(p);
    if (p.id=="lens_distortion.center_x") {
      auto* row=new QWidget(result);auto* layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
      layout->addWidget(widget,1);layout->addWidget(control(properties[++i]),1);widget=row;
    }
    root->addWidget(widget);
  }
  return result;
}
void LensDistortionControls::edit(const core::LensDistortionProperty& property,double value,bool streaming) {
  if (refreshing_) return;
  if (gesture_.stale()) gesture_.release();
  if (!streaming && gesture_) gesture_.commit();
  core::EffectProperties p;property.patch(p.lens_distortion.emplace(),std::clamp(value,property.minimum,property.maximum));
  if (gesture_.begin_effects("Edit Lens Distortion",[this] {return targets();}) && gesture_.submit_effects(p)) {
    if (streaming) previewed_();else gesture_.commit();
  }
}
void LensDistortionControls::finish(const core::ActionResult& result) {
  refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void LensDistortionControls::refresh_values() {
  if (gesture_.stale()) gesture_.release();
  if (gesture_) return;
  const auto entries=targets();if (entries.empty()) return;
  const QScopedValueRollback guard(refreshing_,true);for (const auto& update:updates_) update(entries);bindings_.refresh();
}
void LensDistortionControls::refresh() {
  if (gesture_.stale()) gesture_.release();
  if (!active_ || gesture_) return;
  const QScopedValueRollback guard(refreshing_,true);std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
}
} // namespace vecto::ui::windows

#include "coordinate_space_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {return QString::fromUtf8(value.data(),qsizetype(value.size()));}
}
CoordinateSpaceControls::CoordinateSpaceControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("CoordinateSpaceControls"); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop); setup(); hide();
}
CoordinateSpaceControls::~CoordinateSpaceControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool CoordinateSpaceControls::gestureActive() const {return static_cast<bool>(gesture_);}
void CoordinateSpaceControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::coordinate_space;
  setVisible(active_); if (active_) refresh();
}
auto CoordinateSpaceControls::targets() const -> Entries {
  Entries result;
  for (const auto& target:gesture_?gesture_.effects():selected_(core::EffectType::coordinate_space)) {
    const auto* effects=editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found=std::ranges::find(*effects,target.effect,&core::EffectEntry::id);
    if (found!=effects->end() && found->type==core::EffectType::coordinate_space) result.push_back({target,*found});
  }
  return result;
}
void CoordinateSpaceControls::bind(QWidget* field,const std::string& name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
    return result;
  }},[this] {refresh();changed_();},failed_,this);
}
QWidget* CoordinateSpaceControls::row(const QString& label,QWidget* field) {
  auto* result=new QWidget(this); auto* layout=new QHBoxLayout(result);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  auto* caption=new QLabel(label,result);caption->setBuddy(field);
  layout->addWidget(caption);layout->addWidget(field,1);return result;
}
QWidget* CoordinateSpaceControls::control(const core::CoordinateProperty& p) {
  const auto mixed=[&p](const Entries& entries) {
    const auto first=p.read(entries.front().entry.coordinate_space);
    return std::ranges::any_of(entries,[&](const auto& t) {return p.read(t.entry.coordinate_space)!=first;});
  };
  if (p.boolean) {
    auto* field=new MixedStateCheckBox(text(p.label),this,p.default_value!=0);
    field->setObjectName(text(p.id));field->setAccessibleName(text(p.label));bind(field,std::string(p.id));
    updates_.push_back([field,&p,mixed](const Entries& entries) {
      const QSignalBlocker blocker(field);
      field->setCheckState(mixed(entries)?Qt::PartiallyChecked:p.read(entries.front().entry.coordinate_space)!=0?Qt::Checked:Qt::Unchecked);
    });
    connect(field,&QCheckBox::checkStateChanged,this,[this,&p](Qt::CheckState state) {
      if (state!=Qt::PartiallyChecked) edit(p,state==Qt::Checked?1:0,false);
    });
    return field;
  }
  if (!p.choices.empty()) {
    auto* field=new QComboBox(this);
    for (const auto choice:p.choices) field->addItem(text(choice));
    field->setObjectName(text(p.id));field->setAccessibleName(text(p.label));
    field->setPlaceholderText(QString(QChar(0x2014)));bind(field,std::string(p.id));
    updates_.push_back([field,&p,mixed](const Entries& entries) {
      const bool is_mixed=mixed(entries);const QSignalBlocker blocker(field);
      field->setProperty("vectoMixed",is_mixed);field->setCurrentIndex(is_mixed?-1:int(p.read(entries.front().entry.coordinate_space)));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,&p](int value) {
      if (value>=0) edit(p,value,false);
    });
    bind_property_default(field,int(p.default_value),[this,&p](int value) {edit(p,value,false);});
    return row(text(p.label),field);
  }
  auto* wrapper=ui::make_numeric_field(text(p.label),p.default_value*p.display_scale,
      {.object_name=text(p.id),.accessible_name=QStringLiteral("Coordinate Space ")+text(p.label),
       .minimum=p.minimum*p.display_scale,.maximum=p.maximum*p.display_scale,.decimals=p.integral?0:2,
       .step=p.step,.fine=p.integral?std::optional<double>{1.}:std::nullopt},this);
  auto* field=wrapper->editor();if (p.display_scale==100) field->setSuffix("%");
  bind(field,std::string(p.id));
  updates_.push_back([field,&p,mixed](const Entries& entries) {
    set_numeric_mixed(*field,mixed(entries),p.read(entries.front().entry.coordinate_space)*p.display_scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,&p](double value) {
    value/=p.display_scale;edit(p,p.integral?std::round(value):value,true);
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gesture_.commit();});
  field->setEditingCanceledCallback([this] {gesture_.cancel();});return wrapper;
}
QWidget* CoordinateSpaceControls::reference() {
  const auto submit=[this](std::optional<core::Uuid> source) {core::EffectProperties p;p.coordinate_space_source=source;apply(p);};
  auto* field=make_object_reference_picker(editor_,this,"coordinate_space.source","Path / Curve source",submit);
  bind(field,"coordinate_space.source");
  updates_.push_back([field](const Entries& entries) {
    const auto first=entries.front().entry.coordinate_space_source;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.entry.coordinate_space_source!=first;});
    field->setReference(first);field->setMixed(mixed);
  });
  return row("Path / Curve",field);
}
void CoordinateSpaceControls::setup() {
  const auto properties=core::coordinate_properties();
  for (std::size_t i=0;i<properties.size();++i) {
    const auto* p=&properties[i];
    // Mapping is the shared FX page title; later sections get their own group title.
    if (i>0 && p->section!=properties[i-1].section) {
      const auto label=p->section==core::CoordinateSection::mapping?"Mapping":
          p->section==core::CoordinateSection::transition?"Transition":"Pieces";
      auto* heading=new AttributeGroupTitle(label,this);layout_->addWidget(heading);
      if (p->section==core::CoordinateSection::pieces)
        visibility_.push_back({heading,[](const auto& s) {return s.artwork==core::CoordinateArtwork::pieces;}});
    }
    auto* widget=control(*p);
    if ((p->id.ends_with("_x") || p->id.ends_with("_real")) && i+1<properties.size()) {
      auto* pair=new QWidget(this);auto* layout=new QHBoxLayout(pair);
      layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
      layout->addWidget(widget,1);layout->addWidget(control(properties[++i]),1);widget=pair;
    }
    layout_->addWidget(widget);
    visibility_.push_back({widget,[p](const auto& s) {return core::coordinate_property_visible(*p,s);}});
    if (p->id=="coordinate_space.space") {
      auto* source=reference();layout_->addWidget(source);
      visibility_.push_back({source,[](const auto& s) {return s.space==core::CoordinateSpace::path;}});
    }
  }
}
void CoordinateSpaceControls::edit(const core::CoordinateProperty& property,double value,bool streaming) {
  core::EffectProperties p;property.patch(p.coordinate_space.emplace(),std::clamp(value,property.minimum,property.maximum));
  apply(p,streaming);
}
bool CoordinateSpaceControls::begin() {return gesture_.begin_effects("Edit Coordinate Space",[this] {return targets();});}
void CoordinateSpaceControls::apply(const core::EffectProperties& p,bool streaming) {
  if (refreshing_) return;
  if (!streaming && gesture_) gesture_.commit();
  if (begin() && gesture_.submit_effects(p)) {if (streaming) previewed_();else gesture_.commit();}
}
void CoordinateSpaceControls::finish(const core::ActionResult& result) {
  refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void CoordinateSpaceControls::refresh_values() {
  if (gesture_) return;const auto entries=targets();if (entries.empty()) return;
  const QScopedValueRollback guard(refreshing_,true);
  for (const auto& update:updates_) update(entries);
  for (const auto& [widget,predicate]:visibility_)
    widget->setVisible(std::ranges::any_of(entries,[&](const auto& t) {return predicate(t.entry.coordinate_space);}));
  bindings_.refresh();
}
void CoordinateSpaceControls::refresh() {
  if (!active_ || gesture_) return;const QScopedValueRollback guard(refreshing_,true);
  std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
}
} // namespace vecto::ui::windows

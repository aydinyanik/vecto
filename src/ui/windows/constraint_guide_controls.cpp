#include "constraint_guide_controls.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics.hpp"

namespace vecto::ui::windows {

ConstraintGuideControls::ConstraintGuideControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(changed),failed_(failed) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
  for(int i=0;i<10;++i) {
    const auto& spec=specs_[i];auto* row=ui::make_numeric_field(spec.label,spec.initial,{.object_name=QString("constraint.")+spec.id,
        .minimum=spec.low,.maximum=spec.high,.decimals=3,.step=spec.step,.keyboard_tracking=false},this);rows_[i]=row;
    layout->addWidget(row);auto* field=row->editor();fields_[i]=field;
    field->setEditingCanceledCallback([this]{gesture_.cancel();});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{gesture_.commit();});
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,i](double value){
      if(refreshing_)return;
      if(!gesture_.begin("Constraint Attributes"))return;
      const auto result=editor_.physics.edit_physics_constraints([&](auto& c){number(c.settings,i)=value/display_scale(c,i);});
      if(!result.ok)failed_(QString::fromStdString(result.message));changed_();
    });
  }
  pair_property_rows(layout, rows_[2], rows_[3]);
  pair_property_rows(layout, rows_[4], rows_[5]);
  compliant_=new MixedStateCheckBox("Compliant weld",this);compliant_->setObjectName("constraint.compliant");
  bind_check_default(compliant_, false);
  // Weld: the Compliant toggle heads the stiffness rows it enables.
  compliant_->setAccessibleName(compliant_->text());layout->insertWidget(layout->indexOf(rows_[6]),compliant_);
  pair_property_rows(layout, rows_[6], rows_[7]);
  pair_property_rows(layout, rows_[8], rows_[9]);
  connect(compliant_,&QCheckBox::clicked,this,[this](bool value){
    if(refreshing_)return;
    const auto result=editor_.physics.edit_physics_constraints([&](auto& c){c.settings.compliant=value;});
    if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();
  });
  rest_=new QPushButton("Set length from authored pose",this);rest_->setObjectName("constraint.set_rest");
  rest_->setAccessibleName(rest_->text());layout->addWidget(rest_,0,Qt::AlignLeft);
  connect(rest_,&QPushButton::clicked,this,[this]{const auto result=editor_.physics.set_constraint_rest_lengths();
    if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();});
  refresh();
}

void ConstraintGuideControls::refresh() {
  if(gesture_)return;refreshing_=true;
  std::vector<const core::PhysicsConstraintIntent*> values;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* c=editor_.session.document().physics.find_physics_constraint(id))values.push_back(c);
  const bool same=!values.empty()&&std::ranges::all_of(values,[&](const auto* c){return c->settings.kind==values.front()->settings.kind;});
  setVisible(same&&values.front()->settings.kind!=core::ConstraintKind::hinge);
  if(!same){refreshing_=false;return;}
  const auto& first=values.front()->settings;const auto kind=first.kind;
  const bool editable=std::ranges::any_of(values,[&](const auto* c){return !editor_.session.document().effective_lock(c->id,core::LockScope::transform);});
  using K=core::ConstraintKind;
  const bool soft=kind==K::spring||kind==K::suspension||(kind==K::weld&&std::ranges::any_of(values,[](const auto* c){return c->settings.compliant;}));
  for(int i=0;i<10;++i) {
    const bool visible=i==0?(kind==K::distance||kind==K::spring):i==1?kind==K::tether:
        i<6?(kind==K::slider||kind==K::suspension):i<8?soft:kind==K::weld&&soft;
    rows_[i]->setVisible(visible);fields_[i]->setEnabled(editable);
    const QSignalBlocker blocker(fields_[i]);
    const auto& spec=specs_[i];
    if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      fields_[i]->setLengthUnit(is_length(i)?std::optional{board->settings.unit}:std::nullopt);
    double low=spec.low*display_scale(*values.front(),i),high=spec.high*display_scale(*values.front(),i);
    for(const auto* c:values) {
      low=std::max(low,spec.low*display_scale(*c,i));high=std::min(high,spec.high*display_scale(*c,i));
    }
    fields_[i]->setRange(low,high);
    fields_[i]->setDefaultValue(std::clamp(spec.initial*display_scale(*values.front(),i),low,high));
    const double step=is_length(i)?1:spec.step;
    fields_[i]->setSingleStep(step);fields_[i]->setScrubStep(step);fields_[i]->setScrubModifierSteps(step/10,step*10);
    const double v=number(first,i)*display_scale(*values.front(),i);
    const bool mixed=std::ranges::any_of(values,[&](const auto* c){return std::abs(number(c->settings,i)*display_scale(*c,i)-v)>1e-9;});
    set_numeric_mixed(*fields_[i],mixed,mixed?std::nullopt:std::optional{v});
  }
  compliant_->setVisible(kind==K::weld);compliant_->setEnabled(editable);
  const bool mixed=std::ranges::any_of(values,[&](const auto* c){return c->settings.compliant!=first.compliant;});
  compliant_->setCheckState(mixed?Qt::PartiallyChecked:first.compliant?Qt::Checked:Qt::Unchecked);
  rest_->setVisible(kind==K::distance||kind==K::spring||kind==K::tether);rest_->setEnabled(editable);
  refreshing_=false;
}

double& ConstraintGuideControls::number(core::ConstraintSettings& s,int i) {
  switch(i){case 0:return s.rest_length;case 1:return s.maximum_length;case 2:return s.axis.x;case 3:return s.axis.y;
    case 4:return s.lower_translation;case 5:return s.upper_translation;case 6:return s.frequency;case 7:return s.damping;
    case 8:return s.angular_frequency;default:return s.angular_damping;}
}

double ConstraintGuideControls::number(const core::ConstraintSettings& s,int i) {auto copy=s;return number(copy,i);}

bool ConstraintGuideControls::is_length(int i) {return i==0||i==1||i==4||i==5;}

double ConstraintGuideControls::display_scale(const core::PhysicsConstraintIntent& c,int i) const {
  if(!is_length(i))return 1;
  const auto* board=editor_.session.document().owning_artboard(c.id);
  const auto* world=board?editor_.session.document().physics.physics_world(board->id):nullptr;
  return world?world->units_per_meter:core::PhysicsWorldIntent{}.units_per_meter;
}

}  // namespace vecto::ui::windows

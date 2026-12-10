#include "constraint_motor_controls.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/physics.hpp"

namespace vecto::ui::windows {

ConstraintMotorControls::ConstraintMotorControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(changed),failed_(failed) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Motor"),this));
  mode_=new QComboBox(this);mode_->addItems({"Motor Off","Motor Speed","Motor Target"});
  mode_->setPlaceholderText("—");mode_->setObjectName("motor.mode");mode_->setAccessibleName("Motor mode");layout->addWidget(mode_);
  bind_property_reset(mode_, [this, value = core::MotorSettings{}.mode] {
    report(editor_.physics.edit_physics_constraints([&](auto& c) { c.motor.mode = value; }));
    refresh();
  });
  connect(mode_,&QComboBox::currentIndexChanged,this,[this](int value){if(refreshing_||value<0)return;
    report(editor_.physics.edit_physics_constraints([&](auto& c){if(c.version<3&&c.settings.kind==core::ConstraintKind::slider)c.motor.speed_cap=1;c.version=std::max(c.version,3u);c.motor.mode=static_cast<core::MotorMode>(value);}));refresh();});
  for(std::size_t i=0;i<6;++i) {
    auto* row=new ui::NumericField("Motor",0,this);rows_[i]=row;layout->addWidget(row);
    auto* field=row->editor();fields_[i]=field;
    const auto property=std::string(core::kMotorProperties[i]);field->setObjectName(QString::fromStdString(property));
    auto* key=authored_property_key(editor_,property,changed_,failed_,field,row);keys_[i]=key;row->setLeadingWidget(key);
    field->setDecimals(3);field->setKeyboardTracking(false);
    field->setEditingCanceledCallback([this]{gesture_.cancel();});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{gesture_.commit();});
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,property](double value){
      if(refreshing_)return;
      if(!gesture_.begin("Motor Attributes"))return;
      report(editor_.physics.edit_motor_number(property,value,true));
    });
  }
  status_=new QLabel(this);status_->setObjectName("motor.telemetry");status_->setAccessibleName("Motor measurements");
  status_->setWordWrap(true);layout->addWidget(status_);
  refresh();
}

void ConstraintMotorControls::refresh() {
  if(gesture_)return;refreshing_=true;
  std::vector<const core::PhysicsConstraintIntent*> values;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* c=editor_.session.document().physics.find_physics_constraint(id))values.push_back(c);
  const bool same=!values.empty()&&std::ranges::all_of(values,[&](const auto* c){return core::supports_motor(c->settings.kind)&&c->settings.kind==values.front()->settings.kind;});
  setVisible(same);if(!same){refreshing_=false;return;}
  const auto& first=*values.front();const bool linear=first.settings.kind==core::ConstraintKind::slider;
  const bool editable=std::ranges::any_of(values,[&](const auto* c){return !editor_.session.document().effective_lock(c->id,core::LockScope::transform);});
  const bool mixed_mode=std::ranges::any_of(values,[&](const auto* c){return c->motor.mode!=first.motor.mode;});
  mode_->setCurrentIndex(mixed_mode?-1:int(first.motor.mode));mode_->setEnabled(editable);
  const bool target=mixed_mode||first.motor.mode==core::MotorMode::target;
  const bool speed=mixed_mode||first.motor.mode==core::MotorMode::speed;
  const std::array<QString,6> labels{linear?"Speed (units/s)":"Speed (°/s)",linear?"Target":"Target (°)",
      linear?"Force cap (N)":"Torque cap (N·m)","Gain (1/s)","Velocity feedback",linear?"Speed cap (units/s)":"Speed cap (°/s)"};
  for(std::size_t i=0;i<6;++i) {
    const auto p=core::kMotorProperties[i];const auto [lo,hi]=core::motor_range(first.settings.kind,p);
    const bool visible=i==0?speed:i==2?(target||speed):target;
    rows_[i]->setVisible(visible);fields_[i]->setFieldLabel(labels[i]);fields_[i]->setAccessibleName(labels[i]);
    fields_[i]->setEnabled(editable);const QSignalBlocker blocker(fields_[i]);
    double low=lo*scale(first,i),high=hi*scale(first,i);
    for(const auto* c:values){low=std::max(low,lo*scale(*c,i));high=std::min(high,hi*scale(*c,i));}
    fields_[i]->setRange(low,high);
    const double step=i==3||i==4?.1:1;
    fields_[i]->setSingleStep(step);fields_[i]->setScrubStep(step);fields_[i]->setScrubModifierSteps(step/10,step*10);
    core::MotorSettings defaults;if(linear)defaults.speed_cap=1;
    fields_[i]->setDefaultValue(std::clamp(*core::motor_number(defaults,p)*scale(first,i),low,high));
    const auto displayed=[&](const auto& c){
      double v=*core::motor_number(c.motor,p);
      if(const auto* track=editor_.session.document().find_base_animation_track(c.id,p))if(const auto sampled=core::sample_track(*track,editor_.timeline.current_frame()))
        if(const auto* number=std::get_if<double>(&*sampled))v=std::clamp(*number,lo,hi);
      return v*scale(c,i);
    };
    const double v=displayed(first);const bool mixed=std::ranges::any_of(values,[&](const auto* c){return std::abs(displayed(*c)-v)>1e-9;});
    set_numeric_mixed(*fields_[i],mixed,mixed?std::nullopt:std::optional{v});keys_[i]->refresh();
    if(linear && i==1) if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      fields_[i]->setLengthUnit(board->settings.unit);
  }
  QString status=QStringLiteral("%1 constraint(s). ").arg(values.size());
  const auto* board=editor_.session.document().owning_artboard(first.id);
  const auto* world=board?editor_.session.document().physics.physics_world(board->id):nullptr;
  if(world&&editor_.timeline.current_frame()<=world->start_frame)status+="Initial pose";
  else if(editor_.frame.physics_pending())status+="Catching up; measurements are stale.";
  else {
    const auto& states=editor_.frame.physics_motors();const auto state=std::ranges::find(states,first.id,&core::PhysicsMotorState::id);
    if(state==states.end())status+=first.motor.mode==core::MotorMode::off?"Motor Off":"No active motor measurement";
    else status+=QStringLiteral("%1 · position %2 %3 · speed %4 %3/s · command %5 %3/s · load %6 %7")
        .arg(!state->enabled?"Off":state->stalled?"Stalled at cap":state->saturated?"At power cap":"Driving")
        .arg(state->position*scale(first,1),0,'f',2).arg(linear?"units":"°")
        .arg(state->velocity*scale(first,0),0,'f',2).arg(state->command*scale(first,0),0,'f',2)
        .arg(state->load,0,'f',3).arg(linear?"N":"N·m");
  }
  status_->setText(status);refreshing_=false;
}

double ConstraintMotorControls::scale(const core::PhysicsConstraintIntent& c,std::size_t i) const {
  if(c.settings.kind!=core::ConstraintKind::slider||(i!=0&&i!=1&&i!=5))return 1;
  const auto* board=editor_.session.document().owning_artboard(c.id);const auto* world=board?editor_.session.document().physics.physics_world(board->id):nullptr;
  return world?world->units_per_meter:100;
}

void ConstraintMotorControls::report(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();}

}  // namespace vecto::ui::windows

#include "constraint_connection_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

ConstraintConnectionControls::ConstraintConnectionControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(changed),failed_(failed) {
  setObjectName("ConstraintConnectionControls");auto* layout=new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0);layout->setAlignment(Qt::AlignTop);
  const char* labels[]{"Target X","Target Y","Drive cap (N)","Frequency (Hz)","Damping",
    "Break force (N)","Break torque (N·m)","Hold (s)"};
  const double steps[]{1,1,1,.1,.01,1,.1,.01};
  core::PhysicsConstraintIntent defaults;defaults.settings.kind=core::ConstraintKind::target_spring;
  // Break settings are low-frequency: they are built inside a closed fold; the
  // reaction summary below it stays visible.
  QWidget* breaks{};QVBoxLayout* break_rows{};
  auto* fold=new CollapsibleAttributeSection(QStringLiteral("Connection"),[&](QWidget* section){
    breaks=new QWidget(section);break_rows=new QVBoxLayout(breaks);
    break_rows->setContentsMargins(0,0,0,0);break_rows->setSpacing(4);return breaks;
  },this);
  fold->setObjectName(QStringLiteral("constraintConnectionFold"));fold->setDefaultExpanded(false);
  for(std::size_t i=0;i<rows_.size();++i) {
    const bool breaking=i>=5;
    const auto property=core::kConstraintNumbers[i];
    const auto [lo,hi]=core::constraint_range(property);
    auto* row=ui::make_numeric_field(labels[i],*core::constraint_number(defaults,property),{
        .object_name=QString::fromUtf8(property.data(),int(property.size())),.minimum=lo,.maximum=hi,.decimals=3,
        .step=steps[i],.keyboard_tracking=false},breaking?breaks:this);rows_[i]=row;(breaking?break_rows:layout)->addWidget(row);
    auto* field=row->editor();
    keys_[i]=authored_property_key(editor_,std::string(property),changed_,failed_,field,row);row->setLeadingWidget(keys_[i]);
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,property](double v){if(!refreshing_&&begin())report(editor_.physics.edit_constraint_property(property,v));});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{finish();});field->setEditingCanceledCallback([this]{cancel();});
  }
  pair_property_rows(layout,rows_[0],rows_[1]);
  pair_property_rows(layout,rows_[3],rows_[4]);
  layout->removeWidget(rows_[2]);layout->addWidget(rows_[2]); // Drive cap follows Frequency/Damping.
  layout->addWidget(fold);
  for(std::size_t i=0;i<flags_.size();++i) {
    auto* flag=new MixedStateCheckBox(i?"Break on torque":"Break on force",breaks);flags_[i]=flag;break_rows->insertWidget(int(i),flag);
    flag->setObjectName(QString::fromUtf8(core::kConstraintFlags[i].data()));flag->setAccessibleName(flag->text());bind_check_default(flag,false);
    flag_keys_[i]=authored_property_key(editor_,std::string(core::kConstraintFlags[i]),changed_,failed_,flag,this);
    connect(flag,&QCheckBox::clicked,this,[this,i](bool b){if(!refreshing_)report(editor_.physics.edit_constraint_property(core::kConstraintFlags[i],b));});
  }
  pair_property_rows(break_rows,flags_[0],flags_[1]);
  pair_property_rows(break_rows,rows_[5],rows_[6]);
  status_=new QLabel(this);status_->setWordWrap(true);status_->setObjectName("constraint.reaction");layout->addWidget(status_);
  rows_[7]->editor()->setToolTip("Continuous overload required before breaking, measured in fixed physics ticks. Reset restores the connection.");
  refresh();
}

void ConstraintConnectionControls::refresh() {
  if(gesture_)return;refreshing_=true;
  std::vector<const core::PhysicsConstraintIntent*> values;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* c=editor_.session.document().physics.find_physics_constraint(id))values.push_back(c);
  setVisible(!values.empty());if(values.empty()){refreshing_=false;return;}
  const bool target=std::ranges::all_of(values,[](const auto* c){return c->settings.kind==core::ConstraintKind::target_spring;});
  for(std::size_t i=0;i<rows_.size();++i) {
    rows_[i]->setVisible(i>=5||target);if(i<5&&!target)continue;
    const auto p=core::kConstraintNumbers[i];const auto displayed=[&](const auto& c){
      double n=*core::constraint_number(c,p);if(const auto* t=editor_.session.document().find_base_animation_track(c.id,p);t&&t->enabled)
        if(const auto v=core::sample_track(*t,editor_.timeline.current_frame()))if(const auto* d=std::get_if<double>(&*v))n=*d;
      const auto [lo,hi]=core::constraint_range(p);return std::clamp(n,lo,hi);
    };
    const double n=displayed(*values.front());const bool mixed=std::ranges::any_of(values,[&](const auto* c){return std::abs(displayed(*c)-n)>1e-9;});
    set_numeric_mixed(*rows_[i]->editor(),mixed,mixed?std::nullopt:std::optional{n});keys_[i]->refresh();
    rows_[i]->setEnabled(!editor_.properties.animation_property_targets(p).empty());
  }
  for(std::size_t i=0;i<flags_.size();++i) {
    const auto p=core::kConstraintFlags[i];const auto displayed=[&](const auto& c){
      bool b=*core::constraint_flag(c,p);if(const auto* t=editor_.session.document().find_base_animation_track(c.id,p);t&&t->enabled)
        if(const auto v=core::sample_track(*t,editor_.timeline.current_frame()))if(const auto* f=std::get_if<bool>(&*v))b=*f;return b;
    };
    const bool b=displayed(*values.front()),mixed=std::ranges::any_of(values,[&](const auto* c){return displayed(*c)!=b;});
    flags_[i]->setCheckState(mixed?Qt::PartiallyChecked:b?Qt::Checked:Qt::Unchecked);flag_keys_[i]->refresh();
    flags_[i]->setEnabled(!editor_.properties.animation_property_targets(p).empty());
  }
  const auto& states=editor_.frame.physics_constraints();
  const auto state=std::ranges::find(states,values.front()->id,&core::PhysicsConstraintState::id);
  if(editor_.frame.physics_pending())status_->setText("Catching up; reactions are stale");
  else if(state==states.end())status_->setText("Initial connection");
  else status_->setText(QStringLiteral("%1 · %2 N · %3 N·m · overload %4 s · drive %5%")
    .arg(state->break_tick<0?QStringLiteral("Connected"):QStringLiteral("Broken at tick %1").arg(state->break_tick))
    .arg(state->force,0,'f',3).arg(state->torque,0,'f',3).arg(state->overload_seconds,0,'f',3).arg(state->drive_strength*100,0,'f',1));
  refreshing_=false;
}

bool ConstraintConnectionControls::begin() {return gesture_.begin("Edit Constraint");}

void ConstraintConnectionControls::finish() {gesture_.commit();}

void ConstraintConnectionControls::cancel() {gesture_.cancel();}

void ConstraintConnectionControls::report(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();}

}  // namespace vecto::ui::windows

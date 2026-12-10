#include "clone_hinge_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/physics_commands.hpp"

namespace vecto::ui::windows {

CloneHingeControls::CloneHingeControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,
    std::function<std::optional<core::Uuid>(QPoint)> sampler,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
  layout->setAlignment(Qt::AlignTop);
  setToolTip(QStringLiteral("Connect consecutive clones (live)"));
  cloner_=new ObjectReferencePicker({[this](auto id){
    const auto* g=id?editor_.session.document().find_generate_modifier(*id):nullptr;
    if(!g||g->kind!=core::GenerateModifierKind::cloner){failed_("Pick a Cloner");return;}
    finish(editor_.physics.edit_physics_constraints([&](auto& h){h.cloner=id;}));},
    [this](const auto& id){return QString::fromStdString(std::string(editor_.session.document().name_of(id)));},std::move(sampler)},this);
  cloner_->setLabels("Cloner","Pick a Cloner","Pick a Cloner from canvas or Object Manager","Choose another Cloner");layout->addWidget(cloner_);
  for(int i=0;i<2;++i) {
    layout->addWidget(new QLabel(i?"To next clone's attachment":"From each clone's attachment",this));
    roles_[i]=new QComboBox(this);roles_[i]->setObjectName(i?"clone_hinge.incoming":"clone_hinge.outgoing");roles_[i]->setAccessibleName(i?"Incoming attachment role":"Outgoing attachment role");layout->addWidget(roles_[i]);
    bind_property_reset(roles_[i], [this, i] {
      finish(editor_.physics.edit_physics_constraints([&](auto& h) {
        (i ? h.incoming_role : h.outgoing_role).reset();
      }));
    });
    connect(roles_[i],&QComboBox::currentIndexChanged,this,[this,i](int n){if(refreshing_||n<0)return;
      const auto role=selected_attachment_role(roles_[i]);finish(editor_.physics.edit_physics_constraints([&](auto& h){(i?h.incoming_role:h.outgoing_role)=role;}));});
    pins_[i]=new MixedStateCheckBox(i?"Pin last attachment to World":"Pin first attachment to World",this);
    pins_[i]->setObjectName(i?"clone_hinge.pin_last":"clone_hinge.pin_first");
    bind_property_reset(pins_[i], [this, i] {
      const core::PhysicsConstraintIntent defaults;
      finish(editor_.physics.edit_physics_constraints([&](auto& h) {
        (i ? h.pin_last : h.pin_first) = i ? defaults.pin_last : defaults.pin_first;
      }));
    });
    connect(pins_[i],&QCheckBox::clicked,this,[this,i](bool checked){if(!refreshing_)finish(editor_.physics.edit_physics_constraints([&](auto& h){(i?h.pin_last:h.pin_first)=checked;}));});
  }
  for(auto* pin:pins_)layout->addWidget(pin);
}

void CloneHingeControls::refresh(const core::PhysicsConstraintIntent& h,bool single,bool eligible) {
  refreshing_=true;setVisible(h.cloner.has_value());setEnabled(single&&eligible);cloner_->setReference(h.cloner);
  populate_attachment_roles(roles_[0],editor_.session.document(),h.outgoing_role,!single);
  populate_attachment_roles(roles_[1],editor_.session.document(),h.incoming_role,!single);
  pins_[0]->setChecked(h.pin_first);pins_[1]->setChecked(h.pin_last);refreshing_=false;
}

void CloneHingeControls::finish(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();}

}  // namespace vecto::ui::windows

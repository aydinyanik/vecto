#include "physics_force_controls.hpp"
#include "inspector_refresh.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/particles_3d.hpp"
#include "attribute_tooltips.hpp"

namespace vecto::ui::windows {

PhysicsForceControls::PhysicsForceControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,
    QWidget* parent,std::function<std::optional<core::Uuid>(QPoint)> pick)
  :QWidget(parent),editor_(editor),changed_(changed),failed_(failed) {
  setObjectName("PhysicsForceControls");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);layout->setAlignment(Qt::AlignTop);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Force"),this));
  kind_=new QComboBox(this);kind_->setObjectName("force.kind");kind_->setAccessibleName("Force kind");kind_->setPlaceholderText("—");
  for(unsigned i=0;i<core::kForceKindCount;++i)kind_->addItem(QString::fromUtf8(core::force_kind_name(core::ForceKind(i)).data()));layout->addWidget(kind_);
  kind_key_=authored_property_key(editor_,std::string(core::kForceKind),changed_,failed_,kind_,this);
  connect(kind_,&QComboBox::activated,this,[this](int i){if(refreshing_)return;
    report(editor_.physics.edit_force_property(core::kForceKind,std::int64_t(i)));refresh();});
  scope_=new QComboBox(this);scope_->addItems({"Explicit targets","All eligible bodies in this artboard"});
  scope_->setAccessibleName("Force target scope");scope_->setObjectName("force.scope");scope_->setPlaceholderText("—");layout->addWidget(scope_);
  bind_combo_default(scope_,int(core::PhysicsForceIntent{}.all_bodies));
  scope_key_=authored_property_key(editor_,std::string(core::kForceAllBodies),changed_,failed_,scope_,this);
  connect(scope_,&QComboBox::activated,this,[this](int i){if(!refreshing_){report(editor_.physics.edit_force_property(core::kForceAllBodies,i==1));refresh();}});
  // The kind's own rows follow under its heading; their per-kind visibility is unchanged.
  body_title_=new AttributeGroupTitle(QStringLiteral("Force Settings"),this);layout->addWidget(body_title_);
  local_=new MixedStateCheckBox("Direction in force-local axes",this);local_->setObjectName("force.local");
  local_key_=authored_property_key(editor_,std::string(core::kForceLocalDirection),changed_,failed_,local_,this);
  connect(local_,&QCheckBox::clicked,this,[this](bool b){if(!refreshing_){report(editor_.physics.edit_force_property(core::kForceLocalDirection,b));refresh();}});
  static constexpr const char* labels[]{"Magnitude","Direction X","Direction Y","Wind X (m/s)","Wind Y (m/s)",
    "Drag rate (1/s)","Acceleration cap (m/s²)","Speed","Evolution",
    "Core radius","Range","Radial (m/s², +in/−out)","Event frame","Angular impulse (N·m·s)",
    "Direction Z","Wind Z (m/s)"};
  const core::PhysicsForceIntent defaults;
  for(std::size_t i=0;i<core::kForceProperties.size();++i) {
    if(i==7||i==8)continue; // Speed and Evolution use the shared noise control.
    const auto [low,high]=core::force_range(defaults.kind,core::kForceProperties[i]);
    const double step=i==0||i==12?1:(i==9||i==10)?.01:.1;
    auto* row=ui::make_numeric_field(labels[i],value(defaults,i),{.object_name=QStringLiteral("force.number.%1").arg(i),
        .minimum=low,.maximum=high,.decimals=3,.step=step,.keyboard_tracking=false},this);rows_[i]=row;
    auto* field=row->editor();numbers_[i]=field;
    auto* key=authored_property_key(editor_,std::string(core::kForceProperties[i]),changed_,failed_,field,row);keys_[i]=key;row->setLeadingWidget(key);
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,i](double n){if(refreshing_||!begin())return;report(editor_.physics.edit_force_number(core::kForceProperties[i],n));});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{finish();});field->setEditingCanceledCallback([this]{cancel();});
  }
  // One arrangement serves every kind: a kind shows at most one companion beside
  // its magnitude (impulse angular or vortex radial).
  const auto line=[layout](std::initializer_list<QWidget*> widgets) {
    if(widgets.size()==1){layout->addWidget(*widgets.begin());return;}
    auto* row=new QHBoxLayout;row->setContentsMargins(0,0,0,0);row->setSpacing(4);
    for(auto* widget:widgets)row->addWidget(widget);
    layout->addLayout(row);
  };
  line({rows_[12]});line({rows_[0],rows_[13],rows_[11]});
  line({rows_[1],rows_[2]});line({rows_[14]});layout->addWidget(local_);
  line({rows_[3],rows_[4]});line({rows_[15]});
  line({rows_[9],rows_[10]});line({rows_[5],rows_[6]});
  numbers_[9]->setToolTip("Smooth the force to zero at its origin; radius in the artboard display unit.");
  numbers_[10]->setToolTip("Smooth falloff to zero at this distance, independent of force scale.");
  numbers_[11]->setToolTip("Independent vortex radial acceleration: positive inward, negative outward.");
  numbers_[12]->setToolTip("Fire once at the next fixed physics tick at or after this frame. Animated timing is sampled each tick; retiming does not rearm a fired clip. Reset defaults to the current frame.");
  numbers_[13]->setToolTip("One-shot angular impulse on rigid bodies: positive clockwise, negative counterclockwise. Ropes receive only the linear impulse.");
  bind_combo_default(kind_, static_cast<int>(defaults.kind));
  bind_combo_default(scope_, defaults.all_bodies ? 1 : 0);
  bind_check_default(local_, defaults.local_direction);
  turbulence_mode_=new QComboBox(this);turbulence_mode_->setObjectName("force.turbulence_mode");
  turbulence_mode_->setAccessibleName("Turbulence mode");turbulence_mode_->setPlaceholderText("—");
  for(const auto name:core::kTurbulenceModeNames)turbulence_mode_->addItem(QString::fromUtf8(name.data(),qsizetype(name.size())));
  bind_combo_default(turbulence_mode_,int(defaults.turbulence_mode));layout->addWidget(turbulence_mode_);
  turbulence_mode_key_=authored_property_key(editor_,std::string(core::kForceTurbulenceMode),changed_,failed_,turbulence_mode_,this);
  connect(turbulence_mode_,&QComboBox::activated,this,[this](int i){
    if(!refreshing_){report(editor_.physics.edit_force_property(core::kForceTurbulenceMode,std::int64_t(i)));refresh();}});
  // Turbulence noise controls are built with the first Turbulence force.
  noise_host_=new QWidget(this);auto* noise_layout=new QVBoxLayout(noise_host_);
  noise_layout->setContentsMargins(0,0,0,0);layout->addWidget(noise_host_);
  targets_=new QListWidget(this);targets_->setObjectName("force.targets");targets_->setAccessibleName("Explicit force targets");
  targets_->setFixedHeight(90);layout->addWidget(new AttributeGroupTitle(QStringLiteral("Targets"),this));layout->addWidget(targets_);
  picker_=new ObjectReferencePicker({[this](auto id){if(!id)return;
    const auto* body=editor_.session.document().physics.rigid_body(*id);
    const auto* rope=editor_.session.document().physics.rope(*id);
    if((!body||!body->enabled||body->mode!=core::RigidBodyMode::dynamic)&&(!rope||!rope->enabled)&&
        !core::particle_physics_owner(editor_.session.document(),*id)&&
        !core::is_particle_3d_target(editor_.session.document(),*id)){failed_("Choose a Dynamic rigid body, Rope, Particle System or Particle Group");return;}
    change([&](auto& f){if(std::ranges::none_of(f.targets,[&](const auto& t){return t.owner==*id;}))f.targets.push_back({*id});});},
    [this](const auto& id){return QString::fromStdString(std::string(editor_.session.document().name_of(id)));},pick},this);
  picker_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  picker_->setObjectName("force.add_target");picker_->setLabels("Add force target","Drop target here",attribute_tooltip("physics.force.add_target"),"Clear picker");layout->addWidget(picker_);
  auto* remove=new QPushButton("Remove selected target",this);layout->addWidget(remove,0,Qt::AlignLeft);
  connect(remove,&QPushButton::clicked,this,[this]{const auto id=target_id();if(id)change([&](auto& f){std::erase_if(f.targets,[&](const auto& t){return t.owner==*id;});});});
  application_=new QComboBox(this);application_->setObjectName("force.application");application_->setAccessibleName("Selected target application site");
  application_->addItems({"Center / whole rope","Local point (rigid body)","Selected anchors / rope spans"});layout->addWidget(application_);
  application_->setPlaceholderText("—");
  application_key_=component_key(editor_,"Target application",[this]{return target_addresses("application");},changed_,failed_,this,application_);
  bind_combo_default(application_,int(core::ForceTarget{}.application));
  connect(application_,&QComboBox::activated,this,[this](int i){edit_target_value("application",std::int64_t(i));});
  tag_=new QComboBox(this);tag_->setObjectName("force.tag");tag_->setAccessibleName("Selected target point selection tag");layout->addWidget(tag_);
  bind_property_reset(tag_, [this] { edit_target([](auto& target) { target.tag.reset(); }); });
  connect(tag_,&QComboBox::activated,this,[this](int){const auto s=tag_->currentData().toString().toStdString();edit_target([&](auto& t){t.tag=s.empty()?std::nullopt:std::optional{core::Uuid{s}};});});
  std::array<QWidget*,3> site_rows{};
  for(int i=0;i<3;++i) {
    auto* row=ui::make_numeric_field(i==0?"Local X":i==1?"Local Y":"Target multiplier",i==2?1:0,{
        .object_name=QStringLiteral("force.site.%1").arg(i),.minimum=i==2?0:-1e6,.maximum=i==2?10:1e6,.decimals=3,
        .step=.1,.keyboard_tracking=false},this);layout->addWidget(row);site_rows[i]=row;
    auto* field=row->editor();site_[i]=field;
    site_keys_[i]=component_key(editor_,field->accessibleName(),[this,i]{return target_addresses(site_field(i));},changed_,failed_,row,field);
    row->setLeadingWidget(site_keys_[i]);
    connect(field,&QDoubleSpinBox::valueChanged,this,[this,i](double n){if(refreshing_||!begin())return;edit_target_value(site_field(i),n);});
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{finish();});field->setEditingCanceledCallback([this]{cancel();});
  }
  pair_property_rows(layout,site_rows[0],site_rows[1]);
  connect(targets_,&QListWidget::currentRowChanged,this,[this]{refresh_target();});
  layout->addWidget(new QLabel("Excluded bodies / ropes",this));
  exclusions_=new QListWidget(this);exclusions_->setObjectName("force.exclusions");exclusions_->setAccessibleName("Force exclusions");
  exclusions_->setFixedHeight(65);layout->addWidget(exclusions_);
  auto* exclude=new ObjectReferencePicker({[this](auto id){if(id)change([&](auto& f){
    if(std::ranges::find(f.exclusions,*id)==f.exclusions.end())f.exclusions.push_back(*id);});},
    [this](const auto& id){return QString::fromStdString(std::string(editor_.session.document().name_of(id)));},pick},this);
  exclude->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  exclude->setObjectName("force.add_exclusion");exclude->setLabels("Exclude from force","Drop exclusion here","Drop or pick a body or Rope to exclude","Clear picker");layout->addWidget(exclude);
  auto* remove_exclusion=new QPushButton("Remove selected exclusion",this);layout->addWidget(remove_exclusion,0,Qt::AlignLeft);
  connect(remove_exclusion,&QPushButton::clicked,this,[this]{if(const auto* item=exclusions_->currentItem()) {
    const core::Uuid id{item->data(Qt::UserRole).toString().toStdString()};change([&](auto& f){std::erase(f.exclusions,id);});}});
  refresh();
}

void PhysicsForceControls::ensure_noise() {
  if(noise_)return;
  auto* layout=static_cast<QVBoxLayout*>(noise_host_->layout());
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Noise"),noise_host_));
  noise_=new NoiseSettingsControl({[this]{return begin();},[this](const auto& n){
    if(noise_->editingW())report(editor_.physics.edit_force_number(core::kForceProperties[8],n.w));
    else if(noise_->editingSpeed())report(editor_.physics.edit_force_number(core::kForceProperties[7],n.speed));
    else {
      auto patch=noise_->changedProperties();
      // The sampled Edge output constrains its metric; that companion is not
      // another authored edit or an implicit key.
      if(patch.cellular_output)patch.cellular_metric.reset();
#define NOISE_FIELD(MEMBER,LOW,HIGH) if(patch.MEMBER)report(editor_.physics.edit_force_property(std::string(core::kForceNoisePrefix)+#MEMBER,core::noise_animation_value(*patch.MEMBER)));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    }},[this]{finish();},[this]{cancel();}},noise_host_,false);
  layout->addWidget(noise_);
  noise_remap_=new NodeProfileTabs(editor_,{{"force-noise-remap",QStringLiteral("Noise Remap"),
      QStringLiteral("X: noise value (−1 to 1). Y: remapped noise value (−1 to 1). Double-click to add a point.")}},
      QStringLiteral("ForceNoiseRemapTabs"),changed_,failed_,noise_host_);
  layout->addWidget(noise_remap_);
  noise_->requireW();
  noise_->speedEditor()->setDefaultValue(core::PhysicsForceIntent{}.noise.speed);
  bind_noise_animation(*noise_,editor_,[this](std::string_view field){
    std::vector<core::AnimationPropertyAddress> addresses;
    if(field=="use_w")return addresses;
    const auto property=field=="w"?std::string(core::kForceProperties[8]):field=="speed"?std::string(core::kForceProperties[7]):std::string(core::kForceNoisePrefix)+std::string(field);
    for(const auto& id:editor_.properties.animation_property_targets(property))
      if(editor_.session.document().physics.find_physics_force(id))addresses.push_back({id,property});
    return addresses;
  },changed_,failed_);
}

void PhysicsForceControls::refresh() {
  if(gesture_)return;refreshing_=true;
  auto values=selected();setVisible(!values.empty());if(values.empty()){refreshing_=false;return;}
  const auto& first=*values.front();
  const bool spatial_particles=std::ranges::any_of(values,[&](const auto* force){
    return std::ranges::any_of(force->targets,[&](const auto& target){
      if(core::is_particle_3d_target(editor_.session.displayed_document(),target.owner))return true;
      const auto* generator=editor_.session.displayed_document().find_generate_modifier(target.owner);
      return generator&&generator->kind==core::GenerateModifierKind::particle_system&&
          generator->particles.dimension==core::ParticleDimension::spatial;
    });
  });
  double rate_limit=30;for(const auto* f:values)if(const auto* board=editor_.session.document().owning_artboard(f->id))
    if(const auto* world=editor_.session.document().physics.physics_world(board->id))rate_limit=std::min(rate_limit,world->tick_rate/4.0);
  const bool turbulence=std::ranges::any_of(values,[](auto* f){return f->kind==core::ForceKind::turbulence;});
  if(turbulence)ensure_noise();
  if(noise_)noise_->speedEditor()->setRange(-rate_limit,rate_limit);
  const auto has=[&](core::ForceKind kind){return std::ranges::any_of(values,[&](auto* f){return f->kind==kind;});};
  const bool impulse=has(core::ForceKind::impulse);
  const bool directional=has(core::ForceKind::directional)||has(core::ForceKind::acceleration)||impulse;
  const bool spatial=has(core::ForceKind::attractor)||has(core::ForceKind::vortex);
  local_->setVisible(directional);
  const auto mixed=[&](auto get){return std::ranges::any_of(values,[&](auto* f){return get(*f)!=get(first);});};
  const bool mixed_kinds=mixed([](auto& f){return f.kind;});
  kind_->setCurrentIndex(mixed_kinds?-1:int(first.kind));
  const auto kind_name=QString::fromUtf8(core::force_kind_name(first.kind).data(),qsizetype(core::force_kind_name(first.kind).size()));
  body_title_->setText((mixed_kinds?QStringLiteral("Force Settings"):kind_name).toUpper());
  body_title_->setAccessibleName(mixed_kinds?QStringLiteral("Force Settings"):kind_name);
  kind_key_->refresh();
  turbulence_mode_->setVisible(turbulence);
  turbulence_mode_->setCurrentIndex(mixed([](auto& f){return f.turbulence_mode;})?-1:int(first.turbulence_mode));
  turbulence_mode_key_->refresh();
  scope_->setCurrentIndex(mixed([](auto& f){return f.all_bodies;})?-1:int(first.all_bodies));
  local_->setCheckState(mixed([](auto& f){return f.local_direction;})?Qt::PartiallyChecked:first.local_direction?Qt::Checked:Qt::Unchecked);
  scope_key_->refresh();local_key_->refresh();
  for(std::size_t i=0;i<core::kForceProperties.size();++i) {
    if(i==7||i==8)continue;
    const bool pending = InspectorRefresh::preserve_pending_input(numbers_[i], editor_);
    if(i==0 && !pending) {
      auto [lo,hi]=core::force_range(first.kind,core::kForceProperties[i]);
      for(const auto* f:values){const auto range=core::force_range(f->kind,core::kForceProperties[i]);lo=std::max(lo,range.first);hi=std::min(hi,range.second);}
      numbers_[i]->setRange(lo,hi);
      numbers_[i]->setDefaultValue(first.kind==core::ForceKind::directional||first.kind==core::ForceKind::wind||first.kind==core::ForceKind::drag?10:1);
      const double step=first.kind==core::ForceKind::impulse?.1:1;
      numbers_[i]->setSingleStep(step);numbers_[i]->setScrubStep(step);numbers_[i]->setScrubModifierSteps(step/10,step*10);
    }
    if(i==12)numbers_[i]->setDefaultValue(editor_.timeline.current_frame());
    if (!pending) set_numeric_mixed(*numbers_[i],mixed([&](auto& f){return value(f,i);}),value(first,i));
    keys_[i]->refresh();
    rows_[i]->setVisible(i==0?(directional||spatial||has(core::ForceKind::torque)||has(core::ForceKind::turbulence)):
      i<3?directional:i<5?has(core::ForceKind::wind):i==5?(has(core::ForceKind::wind)||has(core::ForceKind::drag)):
      i==6?(spatial||has(core::ForceKind::wind)||has(core::ForceKind::drag)):
      i<11?spatial:i==11?has(core::ForceKind::vortex):i==14?directional&&spatial_particles:i==15?has(core::ForceKind::wind)&&spatial_particles:impulse);
  }
  const auto* magnitude_label=first.kind==core::ForceKind::torque?"Torque (N·m)":first.kind==core::ForceKind::directional?"Force (N)":
    first.kind==core::ForceKind::impulse?"Linear impulse (N·s)":first.kind==core::ForceKind::vortex?"Spin (m/s², +CW/−CCW)":first.kind==core::ForceKind::attractor?"Attraction (m/s², +in/−out)":"Acceleration (m/s²)";
  numbers_[0]->setFieldLabel(magnitude_label);numbers_[0]->setAccessibleName(magnitude_label);
  if(noise_) {
    noise_host_->setVisible(turbulence);
    noise_->setVisible(turbulence);
    noise_remap_->refresh();
    if(!turbulence)noise_remap_->setVisible(false);
    std::vector<core::ScalarNoiseSettings> noise_values;for(auto* f:values)noise_values.push_back(f->noise);noise_->setMixedSettings(noise_values);
  }
  const auto old=target_id();targets_->clear();
  for(const auto& t:first.targets) {
    const auto name=editor_.session.document().name_of(t.owner);
    auto* item=new QListWidgetItem(name.empty()?"Missing target":QString::fromUtf8(name.data(),int(name.size())),targets_);
    item->setData(Qt::UserRole,QString::fromStdString(t.owner.text()));if(old==t.owner)targets_->setCurrentItem(item);
  }
  if(targets_->currentRow()<0&&targets_->count())targets_->setCurrentRow(0);
  targets_->setEnabled(!first.all_bodies);picker_->setEnabled(!first.all_bodies);
  exclusions_->clear();for(const auto& id:first.exclusions) {
    const auto name=editor_.session.document().name_of(id);auto* item=new QListWidgetItem(name.empty()?"Missing exclusion":QString::fromUtf8(name.data(),int(name.size())),exclusions_);
    item->setData(Qt::UserRole,QString::fromStdString(id.text()));
  }
  refreshing_=false;refresh_target();
}

double PhysicsForceControls::value(const core::PhysicsForceIntent& f,std::size_t i) {return *core::force_number(f,core::kForceProperties[i]);}

std::vector<const core::PhysicsForceIntent*> PhysicsForceControls::selected() const {
  std::vector<const core::PhysicsForceIntent*> v;for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* f=editor_.session.displayed_document().physics.find_physics_force(id))v.push_back(f);return v;
}

std::optional<core::Uuid> PhysicsForceControls::target_id() const {const auto* item=targets_->currentItem();return item?std::optional{core::Uuid{item->data(Qt::UserRole).toString().toStdString()}}:std::nullopt;}

std::string_view PhysicsForceControls::site_field(int i) {return i==0?"point_x":i==1?"point_y":"multiplier";}

std::vector<core::AnimationPropertyAddress> PhysicsForceControls::target_addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;const auto id=target_id();if(!id)return result;
  const auto property=core::force_target_property(*id,field);
  for(const auto& owner:editor_.properties.animation_property_targets(property))
    if(core::animation_base_value(editor_.session.document(),owner,property))result.push_back({owner,property});
  return result;
}

void PhysicsForceControls::edit_target_value(std::string_view field,core::AnimationValue value) {
  const auto id=target_id();if(refreshing_||!id)return;
  report(editor_.physics.edit_force_property(core::force_target_property(*id,field),std::move(value)));refresh();
}

void PhysicsForceControls::refresh_target() {
  if(refreshing_||gesture_)return;refreshing_=true;const auto id=target_id();const auto values=selected();
  const core::ForceTarget* target{};
  if(id&&!values.empty()&&!values.front()->all_bodies)for(const auto& t:values.front()->targets)if(t.owner==*id)target=&t;
  application_->setEnabled(target);tag_->setEnabled(target);for(auto* n:site_)n->setEnabled(target);
  tag_->clear();tag_->addItem("Choose tag",QString{});
  if(target) {
    std::vector<const core::ForceTarget*> targets;
    for(const auto* force:values)for(const auto& t:force->targets)if(t.owner==*id)targets.push_back(&t);
    const auto mixed=[&](auto get){return std::ranges::any_of(targets,[&](auto* t){return get(*t)!=get(*target);});};
    application_->setCurrentIndex(mixed([](auto& t){return t.application;})?-1:int(target->application));
    if(const auto* path=editor_.session.document().find_path(target->owner))for(const auto& t:path->point_selection_tags)tag_->addItem(QString::fromStdString(t.name),QString::fromStdString(t.id.text()));
    if(target->tag)tag_->setCurrentIndex(tag_->findData(QString::fromStdString(target->tag->text())));
    for(int i=0;i<3;++i) {
      const auto value=[&](const auto& t){return i==0?t.point.x:i==1?t.point.y:t.multiplier;};
      if (!InspectorRefresh::preserve_pending_input(site_[i], editor_))
        set_numeric_mixed(*site_[i],mixed(value),value(*target));
    }
    const bool local=std::ranges::any_of(targets,[](auto* t){return t->application==core::ForceApplication::local_point;});
    site_[0]->setEnabled(local);site_[1]->setEnabled(local);
    tag_->setEnabled(std::ranges::any_of(targets,[](auto* t){return t->application==core::ForceApplication::selected_anchors;}));
    if(values.front()->kind==core::ForceKind::torque||core::particle_physics_owner(editor_.session.document(),target->owner)||
        core::is_particle_3d_target(editor_.session.document(),target->owner)) {
      application_->setEnabled(false);tag_->setEnabled(false);site_[0]->setEnabled(false);site_[1]->setEnabled(false);
    }
  }
  application_key_->refresh();for(auto* key:site_keys_)key->refresh();
  refreshing_=false;
}

void PhysicsForceControls::edit_target(const std::function<void(core::ForceTarget&)>& edit) {const auto id=target_id();if(!id)return;change([&](auto& f){for(auto& t:f.targets)if(t.owner==*id)edit(t);});}

void PhysicsForceControls::change(const std::function<void(core::PhysicsForceIntent&)>& edit) {if(refreshing_)return;report(editor_.physics.edit_physics_forces(edit));refresh();}

bool PhysicsForceControls::begin() {return gesture_.begin("Force Attributes");}

void PhysicsForceControls::finish() {gesture_.commit();}

void PhysicsForceControls::cancel() {gesture_.cancel();}

void PhysicsForceControls::report(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();}

}  // namespace vecto::ui::windows

#include "physics_controls.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

void PhysicsControls::set_preview(std::function<void()> callback) { preview_ = std::move(callback); }

PhysicsControls::PhysicsControls(core::EditorServices& editor, std::function<void()> changed,
                std::function<void(QString)> failed, QWidget* parent,
                std::function<std::optional<core::Uuid>(QPoint)> object_at_global, bool staged)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("physicsAttributes"));
  auto* outer = new QVBoxLayout(this); outer->setContentsMargins(0,0,0,0);
  outer->setAlignment(Qt::AlignTop); outer->setSizeConstraint(QLayout::SetMinimumSize);
  const auto child_changed = [this] {
    if (editor_.session.transaction_active() && preview_) preview_(); else changed_();
  };
  // Each component is one construction stage, in layout order; refresh() builds any still pending.
  build_.add([this, outer, child_changed, object_at_global] {
    ropes_=new RopeControls(editor_,child_changed,failed_,this,object_at_global);outer->addWidget(ropes_);
  });
  build_.add([this, outer, child_changed, object_at_global] {
    add_fluid_=new QPushButton(QStringLiteral("Add FLIP Fluid"),this);outer->addWidget(add_fluid_);
    add_fluid_->setObjectName(QStringLiteral("AddFluidTag"));
    connect(add_fluid_,&QPushButton::clicked,this,[this]{finish(editor_.physics.add_fluids());});
    add_granular_=new QPushButton(QStringLiteral("Add Granular"),this);outer->addWidget(add_granular_);
    add_granular_->setObjectName(QStringLiteral("AddGranularTag"));
    connect(add_granular_,&QPushButton::clicked,this,[this]{finish(editor_.physics.add_granular());});
    fluid_=new GenerateControls(editor_,changed_,child_changed,failed_,this);
    fluid_->set_fluid_page(true);fluid_->set_object_picker(object_at_global);
    fluid_->setMinimumHeight(380);outer->addWidget(fluid_);
  });
  build_.add([this, outer, child_changed] {
    attachments_=new AttachmentControls(editor_,child_changed,failed_,this);outer->addWidget(attachments_);
  });
  build_.add([this, outer, child_changed] { build_body(outer, child_changed); });
  auto* replay_timer = new QTimer(this);
  connect(replay_timer, &QTimer::timeout, this, [this] {
    if (editor_.frame.physics_pending()) {
      const auto generation = editor_.frame.scene().generation;
      const auto before = editor_.evaluation.evaluation_warning();
      const auto result = editor_.timeline.set_current_frame(editor_.timeline.current_frame());
      const auto& after = editor_.evaluation.evaluation_warning();
      const bool warning_changed = before.has_value() != after.has_value() ||
          (before && (before->owner != after->owner || before->detail != after->detail ||
                      before->stale_cache != after->stale_cache));
      // Polling must continue while hidden, but an unchanged pending result
      // needs no presentation or inspector work.
      if (!result.ok || generation != editor_.frame.scene().generation ||
          !editor_.frame.physics_pending() || warning_changed) preview(result);
    }
  });
  replay_timer->start(16);
  if (!staged) refresh();
}

void PhysicsControls::build_body(QVBoxLayout* outer, const std::function<void()>& child_changed) {
  body_controls_=new QWidget(this);outer->addWidget(body_controls_);
  auto* body_layout = new QVBoxLayout(body_controls_);
  body_layout->setContentsMargins(4,4,4,4); body_layout->setSpacing(4);
  // Rows follow the FLIP Fluid grouping: tag actions and mode stay unfolded on
  // top, related numbers share a row inside the collapsible groups below.
  QVBoxLayout* layout = body_layout;
  auto button = [&](QString name, auto action) {
    auto* control = new QPushButton(name, this); control->setAccessibleName(name);
    layout->addWidget(control);
    connect(control, &QPushButton::clicked, this, [this, action] { finish(action()); });
    return control;
  };
  add_body_ = button(QStringLiteral("Add Rigid Body"), [this] { return editor_.physics.add_rigid_bodies(); });
  add_soft_ = button(QStringLiteral("Add Soft Body"), [this] {
    // A mixed selection succeeds with a status warning naming skipped primitive kinds.
    auto result = editor_.physics.add_soft_bodies();
    if (result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
    return result;
  });
  make_static_ = button(QStringLiteral("Make Static Collider"), [this] { return editor_.physics.add_rigid_bodies(true); });
  pair_property_rows(layout, add_body_, add_soft_);
  auto flag = [&](const char* label, bool core::RigidBodyIntent::* member, const char* name) {
    auto* control = new MixedStateCheckBox(QString::fromUtf8(label), this);
    control->setObjectName(QString::fromUtf8(name));
    control->setAccessibleName(control->text()); layout->addWidget(control);
    bind_check_default(control, core::RigidBodyIntent{}.*member);
    flags_.push_back({control, member});
    keys_.push_back(authored_property_key(editor_,control->objectName().toStdString(),changed_,failed_,control,this));
    connect(control, &QCheckBox::clicked, this, [this, member](bool value) {
      if (!refreshing_) finish(editor_.physics.edit_rigid_bodies([=](auto& body) { body.*member = value; }));
    });
    return control;
  };
  flag("Enabled", &core::RigidBodyIntent::enabled, "physics.enabled");
  auto* form_host = new QWidget(this); layout->addWidget(form_host);
  body_form_ = new QFormLayout(form_host); body_form_->setContentsMargins(0,0,0,0);
  body_form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  mode_ = new QComboBox(this); mode_->addItems({QStringLiteral("Dynamic"), QStringLiteral("Static"), QStringLiteral("Kinematic")});
  mode_->setObjectName(QStringLiteral("physics.mode"));
  bind_combo_default(mode_, 0);
  mode_->setAccessibleName(QStringLiteral("Rigid body mode")); body_form_->addRow(QStringLiteral("Mode"), mode_);
  shape_ = new QComboBox(this);
  shape_->addItems({QStringLiteral("Filled Region"), QStringLiteral("Convex Hull (fills holes)"), QStringLiteral("Soft Body")});
  bind_combo_default(shape_, 0);
  shape_->setObjectName(QStringLiteral("physics.collision_shape"));
  shape_->setAccessibleName(QStringLiteral("Collision shape mode")); body_form_->addRow(QStringLiteral("Shape"), shape_);
  keys_.push_back(authored_property_key(editor_,"physics.collision_shape",changed_,failed_,shape_,this));
  connect(shape_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    finish(editor_.physics.edit_rigid_bodies([=](auto& body) {
      body.collision_shape = index == 2 ? core::CollisionShapeMode::soft_body : index == 0 ? core::CollisionShapeMode::filled_region : core::CollisionShapeMode::convex_hull;
      if(index==2)body.mode=core::RigidBodyMode::dynamic;
    }));
  });
  mass_ = new QLabel(this); mass_->setAccessibleName(QStringLiteral("Computed rigid body mass in kilograms"));
  layout->addWidget(mass_);
  connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    finish(editor_.physics.edit_rigid_bodies([=](auto& body) {
      body.mode = index == 2 ? core::RigidBodyMode::kinematic : index == 0 ? core::RigidBodyMode::dynamic : core::RigidBodyMode::static_body;
    }));
  });
  auto* material = add_attribute_group(body_layout, QStringLiteral("Material"), this).column;
  auto* dynamics = add_attribute_group(body_layout, QStringLiteral("Dynamics"), this).column;
  auto* collision = add_attribute_group(body_layout, QStringLiteral("Collision"), this).column;
  const auto soft_group = add_attribute_group(body_layout, QStringLiteral("Soft Body"), this);
  soft_group_ = soft_group.section;
  // kPhysicsNumbers order: material 0-2, motion 3-8, collision 9 and 14-15, Soft Body 10-13.
  for (std::size_t i = 0; i < core::kPhysicsNumbers.size(); ++i) {
    const auto& field = core::kPhysicsNumbers[i];
    auto* column = i < 3 ? material : i < 9 ? dynamics : i == 9 || i >= 14 ? collision : soft_group.column;
    auto* control = number(QString::fromUtf8(field.id), QString::fromUtf8(field.label),
        QString::fromUtf8(field.units), field.minimum, field.maximum, field.initial, field.normal, 3, column);
    numbers_.push_back(control);
    control->setScrubModifierSteps(field.fine, field.coarse);
    if(field.member==&core::RigidBodyIntent::soft_resolution||core::particle_physics_integral(field.id))control->setDecimals(0);
    connect(control, &QDoubleSpinBox::valueChanged, this, [this, member = field.member, id = field.id](double value) {
      if (!start_number()) return;
      if (member == &core::RigidBodyIntent::gravity_scale)
        stream(editor_.physics.edit_physics_number("physics.gravity_scale", value));
      else if(core::soft_body_number(id))stream(editor_.physics.edit_physics_number(id,value));
      else stream(editor_.physics.edit_rigid_bodies([=](auto& body) {
        if(member!=&core::RigidBodyIntent::soft_resolution||body.collision_shape==core::CollisionShapeMode::soft_body)body.*member=value;
      }));
    });
  }
  pair_property_rows(material, numbers_[1]->parentWidget(), numbers_[2]->parentWidget());
  pair_property_rows(dynamics, numbers_[3]->parentWidget(), numbers_[4]->parentWidget());
  pair_property_rows(dynamics, numbers_[6]->parentWidget(), numbers_[7]->parentWidget());
  pair_property_rows(collision, numbers_[14]->parentWidget(), numbers_[15]->parentWidget());
  pair_property_rows(soft_group.column, numbers_[10]->parentWidget(), numbers_[11]->parentWidget());
  layout = dynamics;
  auto* fixed_rotation = flag("Fixed rotation", &core::RigidBodyIntent::fixed_rotation, "physics.fixed_rotation");
  auto* allow_sleep = flag("Allow sleep", &core::RigidBodyIntent::allow_sleep, "physics.allow_sleep");
  pair_property_rows(dynamics, fixed_rotation, allow_sleep);
  flag("Bullet", &core::RigidBodyIntent::bullet, "physics.bullet");
  particle_collisions_=new MixedStateCheckBox(QStringLiteral("Particle-particle collisions"),this);
  particle_collisions_->setObjectName("particle.particle_collisions");
  particle_collisions_->setAccessibleName(particle_collisions_->text());collision->addWidget(particle_collisions_);
  bind_check_default(particle_collisions_,core::ParticleIntent{}.particle_collisions);
  keys_.push_back(authored_property_key(editor_,"particle.particle_collisions",changed_,failed_,particle_collisions_,this));
  connect(particle_collisions_,&QCheckBox::clicked,this,[this](bool value){
    if(!refreshing_)finish(editor_.properties.set_properties({{"particle.particle_collisions",value}},"Edit Particle Collisions"));
  });
  mesh_visible_=new QCheckBox(QStringLiteral("Show triangulation"),this);
  mesh_visible_->setObjectName(QStringLiteral("physics.mesh.visible"));soft_group.column->addWidget(mesh_visible_);
  connect(mesh_visible_,&QCheckBox::toggled,this,[this](bool value){if(!refreshing_){editor_.physics.set_physics_mesh_visible(value);changed_();}});
  mesh_counts_=new QLabel(this);mesh_counts_->setObjectName(QStringLiteral("physics.mesh.counts"));soft_group.column->addWidget(mesh_counts_);
  breakable_ = new BreakableControls(editor_, child_changed, failed_, this); body_layout->addWidget(breakable_);
  layout = add_attribute_group(body_layout, QStringLiteral("Bake"), this).column;
  auto* bake = new QPushButton(QStringLiteral("Bake / Re-bake Physics…"), this);
  bake_=bake;
  bake->setAccessibleName(QStringLiteral("Bake Physics to Transform Keys")); layout->addWidget(bake);
  connect(bake, &QPushButton::clicked, this, [this] { show_physics_bake(editor_, changed_, this); });
  unbake_ = button(QStringLiteral("Unbake Physics"), [this] { return editor_.physics.unbake_physics(); });
  unbake_->setObjectName(QStringLiteral("physics.unbake"));
  pair_property_rows(layout, bake_, unbake_);
  bake_state_=new QLabel(this); bake_state_->setWordWrap(true);
  bake_state_->setObjectName(QStringLiteral("physics.bake.status"));
  bake_state_->setAccessibleName(QStringLiteral("Physics bake status")); layout->addWidget(bake_state_);
  body_layout->addStretch();
  constrain_property_content(this);
}

void PhysicsControls::refresh() {
  build_.finish();
  if (gesture_) return;
  attachments_->refresh();ropes_->refresh();
  const auto& doc=editor_.session.document();
  const bool has_fluid=std::ranges::any_of(editor_.session.inspected_selection().ordered,[&](const auto& id){return doc.physics.fluid(id)!=nullptr;});
  const auto untagged=[&](const auto& id){return !doc.physics.fluid(id)&&!doc.physics.rigid_body(id)&&!doc.physics.rope(id);};
  const bool fluid_target=std::ranges::any_of(editor_.session.inspected_selection().ordered,[&](const auto& id){return untagged(id)&&doc.physics.fluid_owner_kind(id);});
  add_fluid_->setVisible(fluid_target);add_granular_->setVisible(fluid_target);fluid_->setVisible(has_fluid);
  if(has_fluid)fluid_->refresh();
  const bool has_body=std::ranges::any_of(editor_.session.inspected_selection().ordered,[&](const auto& id){return doc.physics.rigid_body(id)!=nullptr;});
  body_controls_->setVisible(has_body);
  refreshing_ = true;
  std::vector<const core::RigidBodyIntent*> bodies;
  for (const auto& owner : editor_.session.inspected_selection().ordered)
    if (const auto* body = editor_.session.displayed_document().physics.rigid_body(owner)) bodies.push_back(body);
  const bool particles=std::ranges::any_of(editor_.session.inspected_selection().ordered,[&](const auto& owner){return core::particle_physics_owner(doc,owner);});
  particle_collisions_->setVisible(particles);
  std::optional<bool> collision_value;bool collision_mixed{};
  for(const auto& owner:editor_.session.inspected_selection().ordered)if(core::particle_physics_owner(doc,owner)) {
    const bool value=editor_.session.displayed_document().find_generate_modifier(owner)->particles.particle_collisions;
    if(collision_value&&*collision_value!=value)collision_mixed=true;else collision_value=value;
  }
  {const QSignalBlocker block(particle_collisions_);particle_collisions_->setCheckState(collision_mixed?Qt::PartiallyChecked:
      collision_value.value_or(true)?Qt::Checked:Qt::Unchecked);}
  const bool all_tagged = !bodies.empty() && bodies.size() == editor_.session.inspected_selection().ordered.size();
  std::size_t baked_count{},stale_count{};
  for (const auto* body:bodies) if (const auto* bake=editor_.session.document().physics.physics_bake(body->owner)) {
    ++baked_count; stale_count+=bake->stale;
  }
  if (unbake_) unbake_->setEnabled(baked_count!=0);
  if (bake_state_) {
    bake_state_->setVisible(baked_count != 0);
    bake_state_->setText(QStringLiteral("%1 baked · %2 need update").arg(baked_count).arg(stale_count));
  }
  add_body_->setVisible(!all_tagged);
  make_static_->setVisible(!all_tagged&&!particles);
  const bool soft=std::ranges::any_of(bodies,[](const auto* b){return b->collision_shape==core::CollisionShapeMode::soft_body;});
  soft_group_->setVisible(soft);mesh_visible_->setVisible(soft);mesh_visible_->setChecked(editor_.physics.physics_mesh_visible());mesh_counts_->setVisible(soft);
  std::size_t vertices{},triangles{},instances{};
  for(const auto& world:editor_.frame.physics_definitions())for(const auto& mesh:world.soft_bodies)
    if(std::ranges::any_of(bodies,[&](const auto* b){return b->owner==mesh.cloner.value_or(mesh.owner);})) {
      vertices+=mesh.mesh.vertices.size();triangles+=mesh.mesh.triangles.size();++instances;
    }
  mesh_counts_->setText(QStringLiteral("%1 vertices · %2 triangles · %3 bodies").arg(qulonglong(vertices)).arg(qulonglong(triangles)).arg(qulonglong(instances)));
  add_soft_->setVisible(!all_tagged&&!particles);
  const bool breakable=std::ranges::any_of(bodies,[&](const auto* b){
    return b->fracture.enabled||editor_.session.document().find_base_animation_track(b->owner,core::kFractureEnabled);});
  bake_->setEnabled(!bodies.empty()&&!soft&&!particles&&!breakable);
  bake_->setToolTip(soft?QStringLiteral("Soft Body deformation cannot be baked to Transform keys"):
      breakable?QStringLiteral("Breakable fragments cannot be baked to Transform keys"):QString{});
  breakable_->refresh();
  const bool dynamic = std::ranges::any_of(bodies, [](const auto* body) { return body->mode == core::RigidBodyMode::dynamic; });
  double mass = 0; bool mass_available = !bodies.empty();
  for (const auto* body : bodies) {
    const auto value = editor_.frame.physics_mass(body->owner);
    if (value) mass += *value; else mass_available = false;
  }
  mass_->setText(mass_available ? QStringLiteral("Computed mass: %1 kg%2").arg(mass,0,'g',6)
      .arg(bodies.size() > 1 ? QStringLiteral(" total") : QString{}) : QStringLiteral("Computed mass: —"));
  // No bodies, or differing values, show the mixed dash.
  body_form_->setRowVisible(mode_, !particles);
  mode_->setEnabled(!bodies.empty()&&!soft&&!particles);
  set_combo_mixed(*mode_, bodies.empty() || !std::ranges::all_of(bodies, [&](const auto* body) { return body->mode == bodies.front()->mode; }),
      bodies.empty() ? -1 : bodies.front()->mode == core::RigidBodyMode::kinematic ? 2 : bodies.front()->mode == core::RigidBodyMode::dynamic ? 0 : 1);
  shape_->setEnabled(!bodies.empty());
  if(particles&&shape_->count()==3)shape_->removeItem(2);
  else if(!particles&&shape_->count()==2)shape_->addItem(QStringLiteral("Soft Body"));
  set_combo_mixed(*shape_, bodies.empty() || !std::ranges::all_of(bodies, [&](const auto* body) { return body->collision_shape == bodies.front()->collision_shape; }),
      bodies.empty() ? -1 : bodies.front()->collision_shape == core::CollisionShapeMode::soft_body ? 2 : bodies.front()->collision_shape == core::CollisionShapeMode::filled_region ? 0 : 1);
  shape_->setToolTip(particles?QStringLiteral("Collision proxies are captured at birth; supports Step keys and Auto Key"):
      QStringLiteral("Changes rebuild the simulation's rest topology; not keyframeable"));
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    auto* control = numbers_[i]; const auto member = core::kPhysicsNumbers[i].member;
    const bool material=core::soft_body_number(core::kPhysicsNumbers[i].id)!=nullptr;
    const bool topology=member==&core::RigidBodyIntent::soft_resolution;
    const bool particle_applicable=core::particle_physics_number(core::kPhysicsNumbers[i].id)!=nullptr;
    control->parentWidget()->setVisible(particles?particle_applicable:(i>=14?false:material||topology?soft:true));
    std::vector<const core::RigidBodyIntent*> targets;
    for(const auto* b:bodies)if((!material&&!topology)||b->collision_shape==core::CollisionShapeMode::soft_body)targets.push_back(b);
    const auto value_of = [&](const auto* body) {
      const auto* track = editor_.session.document().find_base_animation_track(body->owner, core::kPhysicsNumbers[i].id);
      if (track) if (const auto sample = core::sample_track(*track, editor_.timeline.current_frame()))
        if (const auto* value = std::get_if<double>(&*sample)) return *value;
      return body->*member;
    };
    const bool mixed = !targets.empty() && std::ranges::any_of(targets, [&](const auto* body) { return value_of(body) != value_of(targets.front()); });
    set_numeric_mixed(*control, mixed, targets.empty() ? std::nullopt : std::optional{value_of(targets.front())});
    control->setEnabled(!targets.empty() && (!particles||particle_applicable) && (i == 1 || i == 2 || member == &core::RigidBodyIntent::collision_tolerance || dynamic));
    control->setToolTip(control->isEnabled() ? (particles||material||member == &core::RigidBodyIntent::gravity_scale ? QStringLiteral("Sampled each fixed tick; supports keyframes and Auto Key") : QStringLiteral("Constant simulation input; Auto Key unavailable")) : QStringLiteral("Requires an eligible Dynamic body"));
    if(topology)control->setToolTip(QStringLiteral("Lower values reduce the rest mesh density. Collision tolerance controls curved-boundary detail. Editing rebuilds the mesh and restarts simulation; not keyframeable."));
    if(particles&&member==&core::RigidBodyIntent::collision_tolerance)
      control->setToolTip(QStringLiteral("Collision fidelity is sampled at birth; live particles retain their captured proxy. Supports keyframes and Auto Key."));
  }
  for (const auto& [control, member] : flags_) {
    const QSignalBlocker blocker(control);
    control->setEnabled(!bodies.empty() && (member == &core::RigidBodyIntent::enabled || dynamic));
    control->setToolTip(control->isEnabled() ? QString{} : QStringLiteral("Not applicable to Static bodies"));
    const bool mixed = !bodies.empty() && std::ranges::any_of(bodies, [&](const auto* b) { return b->*member != bodies.front()->*member; });
    control->setCheckState(mixed ? Qt::PartiallyChecked : !bodies.empty() && bodies.front()->*member ? Qt::Checked : Qt::Unchecked);
  }
  for (auto* key : keys_) key->refresh();
  refreshing_ = false;
}

ui::ScrubbableDoubleSpinBox* PhysicsControls::number(QString id, QString label, QString units, double low,
    double high, double initial, double step, int decimals, QVBoxLayout* layout) {
  auto* row = new ui::NumericField(label, initial, this); layout->addWidget(row);
  auto* field = row->editor();
  if (core::soft_body_number(id.toStdString()) || id == "physics.gravity_scale" || core::particle_physics_number(id.toStdString())) {
    auto* key = authored_property_key(editor_, id.toStdString(), changed_, failed_, field, row);
    row->setLeadingWidget(key); keys_.push_back(key);
  }
  field->setObjectName(id); field->setAccessibleName(label + " (" + units + ")");
  field->setRange(low, high); field->setDecimals(decimals); field->setSingleStep(step); field->setScrubStep(step);
  field->setKeyboardTracking(false); field->setValue(initial);
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  return field;
}

bool PhysicsControls::start_number() {
  return !refreshing_ && gesture_.begin("Physics Attributes");
}

void PhysicsControls::stream(const core::ActionResult& result) {
  if (gesture_.check(result)) { if (preview_) preview_(); else changed_(); }
}

void PhysicsControls::preview(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  if (preview_) preview_(); else changed_();
}

void PhysicsControls::finish(const core::ActionResult& result) { if (!result.ok) failed_(QString::fromStdString(result.message)); changed_(); refresh(); }

}  // namespace vecto::ui::windows

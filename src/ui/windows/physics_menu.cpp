#include "physics_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/fluid_intent.hpp"

namespace vecto::ui::windows {

PhysicsMenu::PhysicsMenu(core::EditorServices& editor, PhysicsMenuCallbacks callbacks, QWidget* parent)
  : QMenu(QStringLiteral("Physics"), parent), editor_(editor), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("PhysicsMenu"));
  // Body tags on the selection stay together; object creation, simulation
  // commands and view toggles follow in separated groups.
  rigid_ = command(*this, "Add Rigid Body", "PhysicsCommand0", [this] { return editor_.physics.add_rigid_bodies(); });
  soft_ = command(*this, "Add Soft Body", "PhysicsCommand5", [this] { return editor_.physics.add_soft_bodies(); });
  static_ = command(*this, "Make Static Collider", "PhysicsCommand1", [this] { return editor_.physics.add_rigid_bodies(true); });
  rope_ = command(*this, "Add Rope", "RopeCommand0", [this] { return editor_.physics.add_ropes(); }, true);
  fluid_ = command(*this, "Add FLIP Fluid", "FluidCommand0", [this] { return editor_.physics.add_fluids(); }, true);
  granular_ = command(*this, "Add Granular", "GranularCommand0", [this] { return editor_.physics.add_granular(); }, true);
  addSeparator();
  forces_ = addMenu(QStringLiteral("Forces"));
  for (unsigned i = 0; i < core::kForceKindCount; ++i) {
    const auto kind = static_cast<core::ForceKind>(i);
    command(*forces_, QString::fromUtf8(core::force_kind_name(kind).data()),
            QStringLiteral("CreatePhysicsForce%1").arg(i),
            [this, kind] { return editor_.physics.create_force(kind, creation_mode()); }, true);
  }
  constraints_ = addMenu(QStringLiteral("Constraints"));
  clones_ = command(*constraints_, "Connect Consecutive Clones", "ConnectConsecutiveClones",
                    [this] { return editor_.physics.connect_clones(); }, true);
  constraints_->addSeparator();
  for (auto kind : {core::ConstraintKind::hinge, core::ConstraintKind::distance,
                   core::ConstraintKind::spring, core::ConstraintKind::tether,
                   core::ConstraintKind::slider, core::ConstraintKind::weld,
                   core::ConstraintKind::suspension, core::ConstraintKind::target_spring}) {
    const auto name = QString::fromUtf8(core::constraint_name(kind).data());
    constraint_actions_.push_back({kind, command(*constraints_, "Create " + name, "CreatePhysics" + name,
        [this, kind] { return editor_.physics.create_constraint(kind, creation_mode()); }, true)});
  }
  pins_ = command(*this, "Create Rope Endpoint Pin Set", "RopeCommand1",
                  [this] { return editor_.physics.create_rope_endpoint_pins(); }, true);
  attachment_ = addAction(QStringLiteral("Assign Attachment Role..."));
  attachment_->setObjectName(QStringLiteral("AssignPhysicsAttachmentRole"));
  connect(attachment_, &QAction::triggered, this, [this] {
    callbacks_.changed(); callbacks_.show_attributes();
  });
  addSeparator();
  bake_ = addAction(QStringLiteral("Bake / Re-bake Physics to Transform Keys…"));
  bake_->setObjectName(QStringLiteral("BakePhysicsToTransformKeys"));
  connect(bake_, &QAction::triggered, this, [this] {
    show_physics_bake(editor_, callbacks_.changed, parentWidget());
  });
  unbake_ = command(*this, "Unbake Physics", "PhysicsCommand4", [this] { return editor_.physics.unbake_physics(); });
  reset_ = command(*this, "Reset Simulation", "PhysicsCommand3", [this] { return editor_.physics.reset_simulation(); });
  addSeparator();
  collision_ = addAction(QStringLiteral("Show Collision Shapes"));
  collision_->setObjectName(QStringLiteral("ShowCollisionShapes"));
  collision_->setCheckable(true);
  connect(collision_, &QAction::toggled, this, [this](bool value) {
    callbacks_.set_collision_shapes_visible(value);
  });
  mesh_ = addAction(QStringLiteral("Show Soft Body Triangulation"));
  mesh_->setObjectName(QStringLiteral("ShowSoftBodyTriangulation"));
  mesh_->setCheckable(true);
  connect(mesh_, &QAction::toggled, this, [this](bool value) {
    editor_.physics.set_physics_mesh_visible(value); callbacks_.changed();
  });
  for (auto* menu : {static_cast<QMenu*>(this), forces_, constraints_})
    connect(menu, &QMenu::aboutToShow, this, [this] { refresh_context(); });
  refresh_context();
}

void PhysicsMenu::refresh_context() {
  const auto& doc = editor_.session.document();
  const auto& selection = editor_.session.selection().ordered;
  const bool open = editor_.session.document_open() && doc.find_artboard(editor_.session.active_artboard_id());
  const bool editable = open && !editor_.session.transaction_active() && !editor_.session.text_edit();
  bool rigid{}, make_static{}, soft{}, rope{}, fluid{}, pins{}, attachment{}, bake{}, unbake{};
  bool invalid_pins{}, invalid_bake{};
  for (const auto& id : selection) {
    if (doc.effective_lock(id, core::LockScope::full_branch) ||
        doc.effective_lock(id, core::LockScope::transform)) continue;
    const auto* body = doc.physics.rigid_body(id);
    fluid |= !body&&!doc.physics.rope(id)&&!doc.physics.fluid(id)&&doc.physics.fluid_owner_kind(id);
    const bool body_eligible = core::physics_eligibility(doc, id).empty();
    rigid |= !body && body_eligible;
    make_static |= body_eligible && (!body || body->mode != core::RigidBodyMode::static_body);
    soft |= (!body || body->collision_shape != core::CollisionShapeMode::soft_body ||
             body->mode != core::RigidBodyMode::dynamic) && core::soft_body_eligibility(doc, id).empty();
    unbake |= doc.physics.physics_bake(id) != nullptr;
    if (const auto* group = doc.find_group(id)) attachment |= group->children.empty();
    if (const auto* existing_rope = doc.physics.rope(id)) {
      if (const auto* loom = doc.find_generate_modifier(id);
          loom && loom->kind == core::GenerateModifierKind::point_loom) {
        invalid_pins |= !core::generated_selection_enabled(*loom, "generated/first_and_last");
        pins |= std::ranges::find(existing_rope->pin_outputs, "generated/first_and_last") == existing_rope->pin_outputs.end();
      } else {
        const auto* path = doc.find_path(id);
        const bool valid = path && path->contours.size() == 1 && path->contours.front().anchors.size() >= 2;
        invalid_pins |= !valid; pins |= valid;
      }
    } else {
      core::RopeIntent intent; intent.owner = id;
      rope |= core::rope_eligibility(doc, intent).empty();
    }
    if (body && (body->enabled || doc.physics.physics_bake(id))) {
      const auto* board = doc.owning_artboard(id);
      // Opening a menu must not evaluate clones or run a simulation. The bake
      // dialog owns range, generated-output and animation-conflict validation.
      invalid_bake |= !body_eligible || body->collision_shape == core::CollisionShapeMode::soft_body ||
                      !board || !doc.physics.physics_world(board->id);
      bake = true;
    }
  }
  rigid_->setEnabled(editable && rigid);
  static_->setEnabled(editable && make_static);
  soft_->setEnabled(editable && soft);
  rope_->setEnabled(editable && rope);
  fluid_->setEnabled(editable && fluid);
  granular_->setEnabled(editable && fluid);
  pins_->setEnabled(editable && pins && !invalid_pins);
  attachment_->setEnabled(editable && attachment);
  bake_->setEnabled(editable && bake && !invalid_bake);
  unbake_->setEnabled(editable && unbake);
  reset_->setEnabled(editable && doc.physics.physics_world(editor_.session.active_artboard_id()));
  forces_->setEnabled(editable);
  for (auto* action : forces_->actions()) action->setEnabled(editable);

  core::PhysicsConstraintIntent intent;
  const bool hinge = editable && editor_.physics.prepare_physics_constraint(
      core::ConstraintKind::hinge, creation_mode(), intent).ok;
  const bool cloner = hinge && intent.cloner.has_value();
  const bool distance = hinge && editor_.physics.prepare_physics_constraint(
      core::ConstraintKind::distance, creation_mode(), intent).ok;
  for (const auto& [kind, action] : constraint_actions_) {
    const bool length = kind == core::ConstraintKind::distance || kind == core::ConstraintKind::spring ||
                        kind == core::ConstraintKind::tether;
    const bool target = kind != core::ConstraintKind::target_spring || cloner || selection.size() == 1;
    action->setEnabled((length ? distance : hinge) && target);
  }
  clones_->setEnabled(cloner);
  constraints_->setEnabled(hinge);

  bool has_physics{}, has_soft{};
  const auto active = [&](const auto& owner) {
    const auto* board = doc.owning_artboard(owner);
    return board && board->id == editor_.session.active_artboard_id();
  };
  for (const auto& body : doc.physics.rigid_bodies()) if (body.enabled && active(body.owner)) {
    has_physics = true; has_soft |= body.collision_shape == core::CollisionShapeMode::soft_body;
  }
  for (const auto& value : doc.physics.ropes()) has_physics |= value.enabled && active(value.owner);
  for (const auto& value : doc.physics.fluids()) has_physics |= value.enabled && active(value.owner);
  const QSignalBlocker collision_block(collision_), mesh_block(mesh_);
  collision_->setChecked(callbacks_.collision_shapes_visible());
  mesh_->setChecked(editor_.physics.physics_mesh_visible());
  collision_->setEnabled(open && (has_physics || collision_->isChecked()));
  mesh_->setEnabled(open && (has_soft || mesh_->isChecked()));
}

core::CreationMode PhysicsMenu::creation_mode() const { return callbacks_.creation_mode(); }

QAction* PhysicsMenu::command(QMenu& menu, const QString& label, const QString& name,
                 std::function<core::ActionResult()> execute, bool attributes) {
  auto* action = menu.addAction(label); action->setObjectName(name);
  connect(action, &QAction::triggered, this, [this, execute = std::move(execute), attributes] {
    const auto result = execute();
    callbacks_.changed(); callbacks_.status(QString::fromStdString(result.message));
    if (result.ok && attributes) callbacks_.show_attributes();
    refresh_context();
  });
  return action;
}

}  // namespace vecto::ui::windows

#include "creation_actions.hpp"

#include "../windows/attribute_tooltips.hpp"
#include "../windows/hierarchy_animation_menu.hpp"
#include "../windows/composition_commands.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/rig_bake_dialog.hpp"
#include "../windows/ui_icons.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <QtCore/QSettings>
#include <tuple>
#include <QtGui/QAction>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <optional>
#include <utility>

namespace vecto_desktop {

using namespace vecto::ui::windows;

namespace {
void tag_modifier_menu_entry(QAction* action, std::string_view prefix, std::string_view kind) {
  action->setProperty(kModifierMenuEntryProperty, QString::fromUtf8(prefix.data(), static_cast<qsizetype>(prefix.size())) +
      QString::fromUtf8(kind.data(), static_cast<qsizetype>(kind.size())));
}
}  // namespace

vecto::core::CreationMode current_creation_mode() {
  const auto modifiers = QApplication::keyboardModifiers();
  if (modifiers.testFlag(Qt::ShiftModifier)) return vecto::core::CreationMode::child;
  if (modifiers.testFlag(Qt::AltModifier)) return vecto::core::CreationMode::parent;
  if (modifiers.testFlag(Qt::ControlModifier)) return vecto::core::CreationMode::sibling;
  return vecto::core::CreationMode::selection_aware;
}

CreationActions::CreationActions(DesktopShell& shell, QWidget& window, Hooks hooks)
    : QObject(&window), shell_(shell), window_(window), editor_(shell.editor()), hooks_(std::move(hooks)) {
  create();
}

void CreationActions::create() {
  editor_.hierarchy.hierarchy_animation_prompt = [this](const vecto::core::HierarchyAnimationChoices& choices) {
    (void)editor_.timeline.set_playing(false);
    return vecto::ui::windows::choose_hierarchy_animation(&window_, choices);
  };
  const auto finish_creation = [this](const vecto::core::ActionResult& result) {
    if (!result.ok) {
      show_status(QString::fromStdString(result.message));
      return;
    }
    canvas().submit_scene();
    sync_panels();
  };

  create_rectangle_action_ = new QAction(QStringLiteral("Rectangle"), this);
  create_rectangle_action_->setObjectName(QStringLiteral("CreateRectangle"));
  create_rectangle_action_->setIcon(ui_icon(u"rail/shape-rectangle", kFlyoutIconSize));
  create_rectangle_action_->setToolTip(QStringLiteral(
      "Rectangle · Shift: child · Alt: parent · Ctrl: sibling"));
  connect(create_rectangle_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_node(vecto::core::NodeKind::rectangle, current_creation_mode()));
  });
  // Not a drawing tool: a Background has no size of its own and always fills its artboard.
  create_background_action_ = new QAction(QStringLiteral("Background"), this);
  create_background_action_->setObjectName(QStringLiteral("CreateBackground"));
  create_background_action_->setIcon(ui_icon(u"rail/shape-background", kFlyoutIconSize));
  create_background_action_->setToolTip(QStringLiteral(
      "Background · Fills the artboard behind its siblings and follows artboard resizes · "
      "Shift: child · Alt: parent · Ctrl: sibling"));
  connect(create_background_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_node(vecto::core::NodeKind::background, current_creation_mode()));
  });

  create_point_cloud_action_ = new QAction(QStringLiteral("Manual Point Cloud"), this);
  create_point_cloud_action_->setObjectName(QStringLiteral("CreatePointCloud"));
  create_point_cloud_action_->setIcon(ui_icon(u"spray-can", {18, 18}));
  create_point_cloud_action_->setToolTip(QStringLiteral(
      "Manual Point Cloud · Shift: child · Alt: parent · Ctrl: sibling"));
  connect(create_point_cloud_action_, &QAction::triggered, this,
          [this, finish_creation] {
    finish_creation(editor_.creation.create_point_cloud(current_creation_mode()));
  });

  // An empty 3D Spline; the Pen then draws into it (docs/features/splines-3d.md 6).
  create_spline_3d_action_ = new QAction(ui_icon(u"spline", {18, 18}), QStringLiteral("3D Spline"), this);
  create_spline_3d_action_->setObjectName(QStringLiteral("CreateSpline3D"));
  create_spline_3d_action_->setToolTip(vecto::ui::windows::attribute_action_tooltip(QStringLiteral("CreateSpline3D")));
  connect(create_spline_3d_action_, &QAction::triggered, this, [this, finish_creation] {
    const auto result = editor_.creation.create_node(vecto::core::NodeKind::spline_3d, current_creation_mode());
    finish_creation(result);
    if (result.ok) canvas().activate_pen_tool();
  });
  create_paint_layer_action_ = new QAction(ui_icon(u"paintbrush", {18, 18}), QStringLiteral("Paint Layer"), this);
  create_paint_layer_action_->setObjectName(QStringLiteral("CreatePaintLayer"));
  create_paint_layer_action_->setToolTip(QStringLiteral("Paint Layer · Shift: child · Alt: parent · Ctrl: sibling"));
  connect(create_paint_layer_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.paint_layers.create_paint_layer(current_creation_mode()));
  });
  create_drawing_layer_action_ = new QAction(ui_icon(u"paintbrush", {18, 18}), QStringLiteral("Drawing Layer"), this);
  create_drawing_layer_action_->setObjectName(QStringLiteral("CreateDrawingLayer"));
  create_drawing_layer_action_->setToolTip(QStringLiteral("Drawing Layer (frame-by-frame cels) · Shift: child · Alt: wrap selection as drawings · Ctrl: sibling"));
  connect(create_drawing_layer_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.drawing_layers.create_drawing_layer(current_creation_mode()));
  });
  create_bone_action_ = new QAction(ui_icon(u"bone", {18, 18}), QStringLiteral("Bone"), this);
  create_bone_action_->setObjectName(QStringLiteral("CreateBone"));
  create_bone_action_->setToolTip(QStringLiteral(
      "Bone · then drag on the canvas from its base to its tip · Shift: child at the parent Bone's tip · "
      "Ctrl: sibling · Alt (or selected artwork): wrap the selection as cutout artwork · "
      "Alt-drag a joint to grow a child Bone from it"));
  connect(create_bone_action_, &QAction::triggered, this, [this, finish_creation] {
    auto mode = current_creation_mode();
    const auto& document = editor_.session.document();
    const auto& selected = editor_.session.selection().ordered;
    // With nothing or only Bones selected a new Bone is drawn on its own; selected artwork
    // is wrapped as a cutout, as before.
    if (mode == vecto::core::CreationMode::selection_aware &&
        std::ranges::all_of(selected, [&](const auto& id) { return vecto::core::bone_of(document, id) != nullptr; }))
      mode = vecto::core::CreationMode::normal;
    if (mode != vecto::core::CreationMode::parent && mode != vecto::core::CreationMode::selection_aware) {
      canvas().arm_bone_draw(mode);
      return;
    }
    const auto result = editor_.drawing_layers.create_bone(mode);
    // Creating Bones is rigging: Setup Mode places them in the rest pose.
    if (result.ok) (void)editor_.drawing_layers.set_rig_setup_mode(true);
    finish_creation(result);
  });
  const auto rig_action = [&](QAction*& action, const char* name, const char* title, const char* tip,
                              vecto::core::ActionResult (vecto::core::DrawingLayerCommands::*command)()) {
    action = new QAction(QString::fromLatin1(title), this);
    action->setObjectName(QString::fromLatin1(name));
    action->setToolTip(QString::fromLatin1(tip));
    connect(action, &QAction::triggered, this, [this, finish_creation, command] { finish_creation((editor_.drawing_layers.*command)()); });
  };
  // A Poses tag on the selected rig root (rigging Stage 10c).
  add_poses_action_ = new QAction(QStringLiteral("Add Poses"), this);
  add_poses_action_->setObjectName(QStringLiteral("AddPosesTag"));
  add_poses_action_->setToolTip(QStringLiteral(
      "Add a Poses tag to the selected rig root: capture poses of its hierarchy and blend them with keyable weights."));
  connect(add_poses_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.constraints.add_tags(vecto::core::ObjectConstraintKind::poses));
  });
  // A selected root Bone and an end Bone below it add the chain at once; otherwise the canvas
  // asks for the missing Bones.
  add_rig_chain_action_ = new QAction(QStringLiteral("Add IK"), this);
  add_rig_chain_action_->setObjectName(QStringLiteral("AddRigChain"));
  add_rig_chain_action_->setToolTip(QStringLiteral(
      "Add an IK chain with an End Target at the tip. Select a root Bone and an end Bone below it, or pick them on the canvas."));
  connect(add_rig_chain_action_, &QAction::triggered, this, [this, finish_creation] {
    const auto& selected = editor_.session.selection().ordered;
    if (selected.size() == 2)
      if (const auto pair = vecto::core::rig_chain_pair(editor_.session.document(), selected[0], selected[1])) {
        finish_creation(editor_.drawing_layers.add_rig_chain(pair->first, pair->second));
        return;
      }
    canvas().activate_rig_chain_pick();
  });
  rig_action(add_bend_target_action_, "AddBendTarget", "Add Bend Target", "Add a Bend Target that chooses the side the chain bends to",
             &vecto::core::DrawingLayerCommands::add_bend_target);
  rig_action(remove_rig_chain_action_, "RemoveRigChain", "Remove IK", "Remove the selected Bones' IK chains (targets are kept)",
             &vecto::core::DrawingLayerCommands::remove_rig_chain);
  // Bind to Bones picks the method; Bind With chooses it.
  const auto bind_action = [&](QAction*& action, const char* name, const char* title, const char* tip,
                               std::optional<vecto::core::RigBindingMethod> method, bool hierarchy = false) {
    action = new QAction(QString::fromLatin1(title), this);
    action->setObjectName(QString::fromLatin1(name));
    action->setToolTip(QString::fromLatin1(tip));
    connect(action, &QAction::triggered, this, [this, finish_creation, method, hierarchy] {
      finish_creation(editor_.drawing_layers.bind_to_bones(method, hierarchy));
    });
  };
  bind_action(bind_to_bones_action_, "BindToBones", "Bind to Bones",
              "Bend the selected artwork along the selected Bones: one parent-to-child line of Bones binds with Curve "
              "Follow, others Weighted (one IK Bone binds its whole chain). Delete the Rig Binding to unbind.",
              std::nullopt);
  bind_action(bind_hierarchy_action_, "BindToHierarchy", "Bind to Hierarchy",
              "Bend the selected artwork along the selected Bones and every Bone below them: select the artwork and "
              "the root Bone to bind the whole rig",
              std::nullopt, true);
  bind_action(bind_mesh_action_, "BindToBonesMesh", "Mesh",
              "Bend a shape-keeping mesh of the selected artwork, each selected Bone holding it along its length: "
              "no weights to paint", vecto::core::RigBindingMethod::mesh);
  bind_action(bind_weighted_action_, "BindToBonesWeighted", "Weighted",
              "Blend each selected Bone's motion by automatic weights, which you can paint",
              vecto::core::RigBindingMethod::weighted);
  bind_action(bind_curve_action_, "BindToBonesCurveFollow", "Curve Follow",
              "Bend the artwork along one parent-to-child line of Bones", vecto::core::RigBindingMethod::curve_follow);
  rig_action(replace_bound_artwork_action_, "ReplaceBoundArtwork", "Replace Bound Artwork",
             "Select the bound artwork, then its redrawn replacement: the binding moves over, painted weights carry over when both sit in one place, and the old artwork is hidden",
             &vecto::core::DrawingLayerCommands::replace_bound_artwork);
  rig_action(transfer_rig_weights_action_, "TransferRigWeights", "Transfer Weights",
             "Select the source bound artwork, then the target: matching parts take the source's painted weights (same Bones, same placement)",
             &vecto::core::DrawingLayerCommands::transfer_rig_weights);
  rig_action(rebind_rig_action_, "RebindRig", "Rebind",
             "Capture the selected Rig Bindings again at the current pose; painted weights are kept",
             &vecto::core::DrawingLayerCommands::rebind_rig);
  // Rig presets and templates (rigging Stage 11c).
  using vecto::core::RigPreset;
  for (const auto& [preset, title, tip] : std::initializer_list<std::tuple<RigPreset, const char*, const char*>>{
           {RigPreset::smooth_limb, "Smooth Limb", "Two Bones with IK and a Bend Target for a rubber-hose arm or leg. Fits and binds the selected artwork; Shift hangs it from the selected Bone."},
           {RigPreset::structured_limb, "Structured Limb", "Upper, lower and hand or foot Bones with IK whose hand follows the target, and defined joints. Fits and binds the selected artwork."},
           {RigPreset::tail, "Tail", "Six tapering Bones with a Spring Chain that swings and settles. Fits and binds the selected artwork."},
           {RigPreset::hair_strand, "Hair Strand", "Five Bones with a soft, heavy Spring Chain for hair, ears or cloth. Fits and binds the selected artwork."},
           {RigPreset::biped, "Biped", "Spine, head, arms and legs with IK hands and feet and their targets; left and right edit symmetrically. With character artwork selected it fits the artwork for placing the joints."},
           {RigPreset::quadruped, "Quadruped", "Spine, neck, head, tail and four IK legs with paws. With character artwork selected it fits the artwork for placing the joints."},
           {RigPreset::tentacles, "Creature", "A body with six tentacles that swing with Spring Chains. With artwork selected it fits the artwork for placing the joints."},
           {RigPreset::face, "Face", "Head, jaw, brows and eyes with Jaw Open, Brows Up and Blink poses driven by sliders; left and right edit symmetrically. With artwork selected it fits the artwork."}}) {
    if (preset == RigPreset::biped) rig_preset_actions_.push_back(nullptr);
    auto* action = new QAction(QString::fromLatin1(title), this);
    action->setObjectName(QStringLiteral("RigPreset") + QString::fromLatin1(title).remove(QLatin1Char(' ')));
    action->setToolTip(QString::fromLatin1(tip));
    connect(action, &QAction::triggered, this, [this, finish_creation, preset] {
      const auto* earlier = editor_.drawing_layers.rig_guide();
      const auto previous = earlier ? earlier->rig : vecto::core::Uuid{};
      finish_creation(editor_.drawing_layers.create_rig_preset(preset, current_creation_mode()));
      if (const auto* guide = editor_.drawing_layers.rig_guide(); guide && guide->rig != previous)
        show_status(QStringLiteral("Drag the labelled joints onto the artwork, then turn off Setup Mode to bind it"));
    });
    rig_preset_actions_.push_back(action);
  }
  rig_preset_actions_.push_back(nullptr);
  for (const auto& [behavior, title, tip] : std::initializer_list<std::tuple<vecto::core::RigBehavior, const char*, const char*>>{
           {vecto::core::RigBehavior::stretch, "Stretch Character", "Let the selected rig's IK limbs stretch to reach (up to 150%) and its Bones keep their area while stretching."},
           {vecto::core::RigBehavior::soft, "Soft Character", "Smooth the selected rig's joints and turn on Delta Mush for its Weighted bindings."}}) {
    auto* action = new QAction(QString::fromLatin1(title), this);
    action->setObjectName(QStringLiteral("RigBehavior") + QString::fromLatin1(title).remove(QLatin1Char(' ')));
    action->setToolTip(QString::fromLatin1(tip));
    connect(action, &QAction::triggered, this, [this, finish_creation, behavior] {
      finish_creation(editor_.drawing_layers.apply_rig_behavior(behavior));
    });
    rig_preset_actions_.push_back(action);
  }
  // Mirror Rig (rigging Stage 11a): across the parent's centre, or in place.
  mirror_rig_action_ = new QAction(QStringLiteral("Mirror Rig"), this);
  mirror_rig_action_->setObjectName(QStringLiteral("MirrorRig"));
  mirror_rig_action_->setToolTip(QStringLiteral(
      "Copy the selected rig parts mirrored across their parent's centre (an arm to the other side of the body). "
      "Left/Right names swap; keys, constraints, poses and bindings follow."));
  connect(mirror_rig_action_, &QAction::triggered, this,
          [this, finish_creation] { finish_creation(editor_.drawing_layers.mirror_rig(vecto::core::RigMirrorAxis::parent)); });
  mirror_rig_in_place_action_ = new QAction(QStringLiteral("Mirror Rig in Place"), this);
  mirror_rig_in_place_action_->setObjectName(QStringLiteral("MirrorRigInPlace"));
  mirror_rig_in_place_action_->setToolTip(QStringLiteral(
      "Copy the selected rig parts mirrored across their own centre, for a facing-the-other-way variant."));
  connect(mirror_rig_in_place_action_, &QAction::triggered, this,
          [this, finish_creation] { finish_creation(editor_.drawing_layers.mirror_rig(vecto::core::RigMirrorAxis::selection)); });
  // Live symmetry (rigging Stage 11d).
  rig_action(make_symmetric_action_, "MakeSymmetric", "Make Symmetric",
             "Pair the selected rig parts with their other side by L/R name and mirror the selection onto it; "
             "afterwards setup edits on either side mirror live",
             &vecto::core::DrawingLayerCommands::make_symmetric);
  rig_action(break_symmetry_action_, "BreakSymmetry", "Break Symmetry",
             "Stop mirroring edits between the selected rig parts (and everything under them) and their other side",
             &vecto::core::DrawingLayerCommands::break_symmetry);
  reset_rig_weights_action_ = new QAction(QStringLiteral("Reset Weights"), this);
  reset_rig_weights_action_->setObjectName(QStringLiteral("ResetRigWeights"));
  reset_rig_weights_action_->setToolTip(QStringLiteral("Replace the selected Weighted Rig Bindings' weights with automatic weights"));
  connect(reset_rig_weights_action_, &QAction::triggered, this,
          [this, finish_creation] { finish_creation(editor_.drawing_layers.reset_rig_weights()); });
  const auto mirror_weights_action = [&](QAction*& action, const char* name, const char* label, bool to_right) {
    action = new QAction(QString::fromLatin1(label), this);
    action->setObjectName(QString::fromLatin1(name));
    action->setToolTip(QStringLiteral(
        "Copy the selected Weighted Rig Bindings' weights from one side of the root Bone's vertical line to the other, each Bone onto its partner"));
    connect(action, &QAction::triggered, this,
            [this, finish_creation, to_right] { finish_creation(editor_.drawing_layers.mirror_rig_weights(to_right)); });
  };
  mirror_weights_action(mirror_rig_weights_right_action_, "MirrorRigWeightsLeftToRight", "Mirror Weights Left to Right", true);
  mirror_weights_action(mirror_rig_weights_left_action_, "MirrorRigWeightsRightToLeft", "Mirror Weights Right to Left", false);
  rig_action(capture_bone_rest_action_, "CaptureBoneRest", "Capture Rest", "Store the selected Bones' current FK pose as their rest pose",
             &vecto::core::DrawingLayerCommands::capture_bone_rest);
  rig_action(reset_bone_pose_action_, "ResetBonePose", "Reset Pose", "Return the selected Bones to their rest pose (keys when animated or Auto Key is on)",
             &vecto::core::DrawingLayerCommands::reset_bone_pose);
  rig_action(match_direct_action_, "MatchDirectToTarget", "Match FK to IK", "Set the chain's FK rotation and stretch to the IK pose (keys when animated or Auto Key is on)",
             &vecto::core::DrawingLayerCommands::match_direct_to_target);
  rig_action(match_target_action_, "MatchTargetToDirect", "Match IK to FK", "Move the End and Bend Targets to the FK pose (keys when animated or Auto Key is on)",
             &vecto::core::DrawingLayerCommands::match_target_to_direct);
  switch_to_target_action_ = new QAction(QStringLiteral("Switch to IK"), this);
  switch_to_target_action_->setObjectName(QStringLiteral("SwitchRigToTarget"));
  switch_to_target_action_->setToolTip(QStringLiteral("Move the targets to the FK pose, then set Strength to 100% (no pop)"));
  connect(switch_to_target_action_, &QAction::triggered, this, [this, finish_creation] { finish_creation(editor_.drawing_layers.switch_rig_chain(true)); });
  switch_to_direct_action_ = new QAction(QStringLiteral("Switch to FK"), this);
  switch_to_direct_action_->setObjectName(QStringLiteral("SwitchRigToDirect"));
  switch_to_direct_action_->setToolTip(QStringLiteral("Match the FK pose to the IK pose, then set Strength to 0% (no pop)"));
  connect(switch_to_direct_action_, &QAction::triggered, this, [this, finish_creation] { finish_creation(editor_.drawing_layers.switch_rig_chain(false)); });
  bake_rig_action_ = new QAction(QStringLiteral("Bake Transforms…"), this);
  bake_rig_action_->setObjectName(QStringLiteral("BakeRigTransforms"));
  bake_rig_action_->setToolTip(QStringLiteral("Bake the constrained pose of the selected constraints (or all) to Direct keys"));
  connect(bake_rig_action_, &QAction::triggered, this, [this] {
    vecto::ui::windows::show_rig_bake(editor_, vecto::ui::windows::RigBakeKind::transforms,
                                      [this] { canvas().submit_scene(); sync_panels(); }, &window_);
  });
  bake_rig_paths_action_ = new QAction(QStringLiteral("Bake Deformation to Paths…"), this);
  bake_rig_paths_action_->setObjectName(QStringLiteral("BakeRigPaths"));
  bake_rig_paths_action_->setToolTip(QStringLiteral(
      "Add an editable, keyed path copy of the selected bound artwork over a frame range; the bound artwork is hidden"));
  connect(bake_rig_paths_action_, &QAction::triggered, this, [this] {
    vecto::ui::windows::show_rig_bake(editor_, vecto::ui::windows::RigBakeKind::paths,
                                      [this] { canvas().submit_scene(); sync_panels(); }, &window_);
  });

  static constexpr std::array<const char*, 29> primitive_names{
      "Circle", "Arc", "Pie", "Star", "Polygon", "Donut", "Line", "Arrow",
      "Capsule", "Cross", "Spiral", "Gear", "Trapezoid", "Parallelogram",
      "Speech Bubble", "Heart", "Cloud", "Crescent", "Teardrop", "Tetromino", "Rose", "Maurer Rose", "Lissajous", "Hypocycloid", "Fractal Curve", "Pattern Grid", "QR Code", "Barcode", "Line Grid"};
  static constexpr std::array<const char16_t*, 29> primitive_icons{
      u"rail/shape-circle", u"rail/shape-arc", u"rail/shape-pie", u"rail/shape-star",
      u"rail/shape-polygon", u"rail/shape-donut", u"rail/shape-line", u"rail/shape-arrow",
      u"rail/shape-capsule", u"rail/shape-cross", u"rail/shape-spiral", u"rail/shape-gear",
      u"rail/shape-trapezoid", u"rail/shape-parallelogram", u"rail/shape-speech-bubble", u"rail/shape-heart",
      u"rail/shape-cloud", u"rail/shape-crescent", u"rail/shape-teardrop", u"rail/shape-tetromino",
      u"rail/shape-rose", u"rail/shape-maurer-rose", u"rail/shape-lissajous", u"rail/shape-hypocycloid",
      u"rail/shape-fractal-curve", u"rail/shape-pattern-grid", u"rail/shape-qr-code", u"rail/shape-barcode", u"rail/shape-line-grid"};
  for (std::size_t index = 0; index < primitive_actions_.size(); ++index) {
    auto* action = new QAction(QString::fromLatin1(primitive_names[index]), this);
    action->setObjectName(QStringLiteral("Create") + QString::fromLatin1(primitive_names[index]));
    action->setIcon(ui_icon(QStringView(primitive_icons[index]), kFlyoutIconSize));
    action->setToolTip(QString::fromLatin1(primitive_names[index]) +
        QStringLiteral(" · Shift: child · Alt: parent · Ctrl: sibling"));
    if (std::string_view(primitive_names[index]) == "Barcode") {
      action->setToolTip(vecto::ui::windows::attribute_tooltip(QStringLiteral("barcode.create")));
    }
    connect(action, &QAction::triggered, this, [this, index, finish_creation] {
      const auto kind = static_cast<vecto::core::NodeKind>(
          static_cast<unsigned>(vecto::core::NodeKind::circle) + index);
      finish_creation(editor_.creation.create_node(kind, current_creation_mode()));
    });
    primitive_actions_[index] = action;
  }

  create_filter_layer_action_ = new QAction(QStringLiteral("FX layer"), this);
  create_filter_layer_action_->setObjectName(QStringLiteral("CreateFilterLayer"));
  create_filter_layer_action_->setToolTip(QStringLiteral(
      "FX layer · Filters its children and what is behind it (Reach) · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_filter_layer_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_filter_layer(current_creation_mode()));
  });
  create_group_action_ = new QAction(QStringLiteral("Null"), this);
  create_group_action_->setObjectName(QStringLiteral("CreateGroup"));
  create_group_action_->setToolTip(QStringLiteral(
      "Null · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
  connect(create_group_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_group(current_creation_mode()));
  });

  create_instance_action_ = new QAction(QStringLiteral("Instance"), this);
  place_artboard_action_ = new QAction(QStringLiteral("Place Artboard…"), this);
  place_artboard_action_->setObjectName(QStringLiteral("PlaceArtboard"));
  connect(place_artboard_action_, &QAction::triggered, this, [this] {
    place_artboard_dialog(editor_, &window_, current_creation_mode(), [this] { canvas().submit_scene(); sync_panels(); },
        [this](QString error) { shell_.show_warning(error); });
  });
  create_pattern_action_ = new QAction(QStringLiteral("Pattern"), this);
  create_pattern_action_->setObjectName(QStringLiteral("CreatePattern"));
  create_pattern_action_->setIcon(ui_icon(u"pattern", {18, 18}));
  create_pattern_action_->setToolTip(QStringLiteral("Create a Pattern that repeats its children as a seamless tile. Wraps selected objects; with no selection, creates an empty Pattern. Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_pattern_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_pattern(current_creation_mode()));
  });
  create_layout_action_ = new QAction(QStringLiteral("Layout"), this);
  create_layout_action_->setObjectName(QStringLiteral("CreateLayout"));
  create_layout_action_->setIcon(ui_icon(u"grid", {18, 18}));
  create_layout_action_->setToolTip(QStringLiteral("Create a Layout. Wraps selected objects; with no selection, creates an empty Layout on the artboard. Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_layout_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_node(vecto::core::NodeKind::layout, current_creation_mode()));
  });
  create_instance_action_->setObjectName(QStringLiteral("CreateInstance"));
  create_instance_action_->setIcon(ui_icon(u"copy", {18, 18}));
  create_instance_action_->setToolTip(QStringLiteral(
      "Instance · Select one or more master objects; Ctrl+Alt-drag is the direct gesture"));
  connect(create_instance_action_, &QAction::triggered, this,
          [this, finish_creation] {
    finish_creation(editor_.creation.create_instance());
  });

  create_point_generator_action_ = new QAction(ui_icon(u"point-cloud",{18,18}),QStringLiteral("Point Generator"),this);
  create_point_generator_action_->setObjectName(QStringLiteral("CreatePointGenerator"));
  create_point_generator_action_->setToolTip(QStringLiteral("Generate points inside shapes or along curves · Shift: child · Alt: parent · Ctrl: sibling"));
  connect(create_point_generator_action_,&QAction::triggered,this,[this,finish_creation] {
    finish_creation(editor_.creation.create_point_generator(current_creation_mode()));
  });
  create_packing_action_ = new QAction(QStringLiteral("Packing"), this);
  create_packing_action_->setObjectName(QStringLiteral("CreatePacking"));
  create_packing_action_->setToolTip(QStringLiteral("Pack selected objects · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_packing_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::packing, current_creation_mode()));
  });
  create_cloner_action_ = new QAction(QStringLiteral("Cloner"), this);
  create_automata_action_ = new QAction(QStringLiteral("Automata"), this);
  create_automata_action_->setObjectName(QStringLiteral("CreateAutomata"));
  create_automata_action_->setToolTip(QStringLiteral("Simulate cells on a shared Cloner layout; use an Automata Data Field to drive Effectors."));
  connect(create_automata_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::automata, current_creation_mode()));
  });
  create_circle_packing_action_ = new QAction(QStringLiteral("Circle Packer"), this);
  create_circle_packing_action_->setObjectName(QStringLiteral("CreateCirclePacker"));
  create_circle_packing_action_->setToolTip(QStringLiteral("Pack circles inside a closed curve, respecting holes · Click: wrap selected target · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_circle_packing_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::circle_packing, current_creation_mode()));
  });
  create_halftone_action_ = new QAction(QStringLiteral("Halftone"), this);
  create_image_trace_action_ = new QAction(QStringLiteral("Image Trace"), this);
  create_image_trace_action_->setObjectName(QStringLiteral("CreateImageTrace"));
  create_image_trace_action_->setToolTip(QStringLiteral("Trace nested images into adaptive vector regions · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_image_trace_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::image_trace, current_creation_mode()));
  });
  create_halftone_action_->setObjectName(QStringLiteral("CreateHalftone"));
  create_halftone_action_->setToolTip(QStringLiteral("Vector halftone from processed source paint · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_halftone_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::halftone, current_creation_mode()));
  });
  create_speed_lines_action_ = new QAction(QStringLiteral("Speed Lines"), this);
  create_speed_lines_action_->setObjectName(QStringLiteral("CreateSpeedLines"));
  create_speed_lines_action_->setToolTip(QStringLiteral(
      "Anime focus lines, speed lines and manga flashes as editable vector shapes · Alt: wrap a guide path · Shift: child · Ctrl: sibling"));
  connect(create_speed_lines_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::speed_lines, current_creation_mode()));
  });
  create_maze_action_ = new QAction(QStringLiteral("Maze"), this);
  create_repeat_action_ = new QAction(QStringLiteral("Repeat"), this);
  create_repeat_action_->setObjectName(QStringLiteral("CreateRepeat"));
  create_repeat_action_->setToolTip(QStringLiteral(
      "Run the modifiers placed directly under Repeat several times · Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_repeat_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::repeat, current_creation_mode()));
  });
  create_transform_action_ = new QAction(QStringLiteral("Transform"), this);
  create_transform_action_->setObjectName(QStringLiteral("CreateTransformModifier"));
  create_transform_action_->setToolTip(QStringLiteral(
      "Move, rotate and scale the input as one piece, like the Transform FX; under Repeat it offsets each iteration "
      "· Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_transform_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::transform, current_creation_mode()));
  });
  create_particle_system_action_ = new QAction(QStringLiteral("Particle System"), this);
  create_particle_system_action_->setObjectName(QStringLiteral("CreateParticleSystem"));
  create_particle_system_action_->setToolTip(QStringLiteral("Emit 2D or 3D particles from vector shapes · Click: wrap selection as emitters · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_particle_system_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::particle_system, current_creation_mode()));
  });
  create_maze_action_->setObjectName(QStringLiteral("CreateMaze"));
  create_maze_action_->setToolTip(QStringLiteral("Carve seeded mazes inside shapes or adjoining tiles · Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_maze_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::maze, current_creation_mode()));
  });
  create_puzzle_action_ = new QAction(QStringLiteral("Puzzle"), this);
  create_puzzle_action_->setObjectName(QStringLiteral("CreatePuzzle"));
  create_puzzle_action_->setToolTip(QStringLiteral(
      "Cut the selection (vectors, images, text, effects) into jigsaw pieces · Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_puzzle_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::puzzle, current_creation_mode()));
  });
  create_maze_solution_action_ = new QAction(QStringLiteral("Maze Solution"), this);
  create_maze_solution_action_->setObjectName(QStringLiteral("CreateMazeSolution"));
  create_maze_solution_action_->setToolTip(QStringLiteral("Extract the selected Maze's live winning path as a stroke-only sibling. Add Trim to animate its reveal."));
  connect(create_maze_solution_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::maze_solution, current_creation_mode()));
  });
  create_morph_action_ = new QAction(QStringLiteral("Morph"), this);
  create_morph_action_->setObjectName(QStringLiteral("CreateMorph"));
  create_morph_action_->setToolTip(QStringLiteral("Morph ordered source children · Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_morph_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::morph, current_creation_mode()));
  });
  create_point_loom_action_ = new QAction(QStringLiteral("Point Loom"), this);
  create_point_loom_action_->setObjectName(QStringLiteral("CreatePointLoom"));
  create_point_loom_action_->setToolTip(QStringLiteral("Connect matching Point IDs, or the pivots of selected Nulls · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_point_loom_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::point_loom, current_creation_mode()));
  });
  create_trail_action_ = new QAction(QStringLiteral("Trail"), this);
  create_trail_action_->setObjectName(QStringLiteral("CreateTrail"));
  create_trail_action_->setToolTip(QStringLiteral("Trace animated pivots or points over time · Click: wrap selection · Shift: child · Alt: wrap · Ctrl: sibling"));
  connect(create_trail_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::trail, current_creation_mode()));
  });
  create_cloner_action_->setObjectName(QStringLiteral("CreateCloner"));
  create_cloner_action_->setToolTip(QStringLiteral(
      "Cloner · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
  connect(create_cloner_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_cloner(current_creation_mode()));
  });

  create_selection_object_action_ = new QAction(QStringLiteral("Selection Object"), this);
  create_selection_object_action_->setObjectName(QStringLiteral("CreateSelectionObject"));
  create_selection_object_action_->setToolTip(QStringLiteral("Create a non-rendering collection of objects matched by hierarchy paths and wildcards. Shift: child; Alt: parent; Ctrl: sibling."));
  connect(create_selection_object_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_selection_object(current_creation_mode()));
  });
  create_blend_action_ = new QAction(QStringLiteral("Blend"), this);
  create_dimension_action_ = new QAction(QStringLiteral("Live Dimension"), this);
  create_dimension_action_->setObjectName(QStringLiteral("CreateDimension"));
  create_dimension_action_->setToolTip(QStringLiteral("Click two canvas points, then position the live measurement"));
  connect(create_dimension_action_, &QAction::triggered, this, [this] { canvas().activate_dimension_tool(); });
  create_blend_action_->setObjectName(QStringLiteral("CreateBlend"));
  create_blend_action_->setIcon(ui_icon(u"blend", {18, 18}));
  create_blend_action_->setToolTip(QStringLiteral(
      "Blend · Select two or more geometry objects; parametric sources remain editable"));
  connect(create_blend_action_, &QAction::triggered, this, [this, finish_creation] {
    const auto result = editor_.creation.create_blend();
    finish_creation(result);
    if (result.ok)
      show_status(QStringLiteral(
          "Created Blend generator · reorder sources or assign Effectors"));
  });

  create_boolean_action_ = new QAction(QStringLiteral("Live Boolean"), this);
  create_boolean_action_->setObjectName(QStringLiteral("CreateBoolean"));
  create_boolean_action_->setToolTip(QStringLiteral(
      "Live Boolean · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
  connect(create_boolean_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_boolean(current_creation_mode()));
  });

  create_live_paint_action_ = new QAction(QStringLiteral("Live Fill"), this);
  create_live_paint_action_->setObjectName(QStringLiteral("CreateLivePaint"));
  create_live_paint_action_->setToolTip(QStringLiteral(
      "Live Fill · fill the area under its position, read from its children or its parent's shape · "
      "Click: wrap selection · Shift: child · "
      "Alt: wrap selection · Ctrl: sibling"));
  connect(create_live_paint_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_live_paint(current_creation_mode()));
  });

  create_bend_action_ = new QAction(QStringLiteral("Bend"), this);
  create_bend_action_->setObjectName(QStringLiteral("CreateBend"));
  create_bend_action_->setToolTip(QStringLiteral(
      "Bend · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
  connect(create_bend_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_bend(current_creation_mode()));
  });

  static constexpr std::array<const char*, 20> deformer_names{
      "Wave", "Twist", "Taper", "Envelope", "Perspective",
      "Grid Warp", "Noise", "Spline", "Curl", "Bulge / Pinch", "Circle Inversion", "Möbius Transformation",
      "Julia Distance Warp", "Spirograph", "Stroke Width", "Grid Snap", "Inflate / Deflate", "Angle Snap", "Slice Extend", "Fit to Curve"};
  for (std::size_t index = 0; index < additional_deformer_actions_.size(); ++index) {
    auto* action = new QAction(QString::fromUtf8(deformer_names[index]), this);
    QString action_name = QStringLiteral("Create") + QString::fromUtf8(deformer_names[index]);
    action_name.remove(u'-'); action_name.remove(u' '); action_name.remove(u'/');
    action->setObjectName(static_cast<vecto::core::DeformerKind>(index + 1) == vecto::core::DeformerKind::mobius
        ? QStringLiteral("CreateMobiusTransformation") : action_name);
    action->setToolTip(QString::fromUtf8(deformer_names[index]) +
        QStringLiteral(" · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
    connect(action, &QAction::triggered, this, [this, index, finish_creation] {
      const auto mode = current_creation_mode();
      finish_creation(editor_.creation.create_deformer(
          static_cast<vecto::core::DeformerKind>(index + 1), mode));
    });
    tag_modifier_menu_entry(action, "modifier.deformer.", vecto::core::deformer_kind_name(static_cast<vecto::core::DeformerKind>(index + 1)));
    additional_deformer_actions_[index] = action;
  }

  // Menu order (independent of enum order): Path [0, 15), Structure [15, 23),
  // then Connect Nearest Points and Bezier Handles, which are listed under Generators.
  static constexpr std::array<std::pair<vecto::core::GenerateModifierKind, const char*>, 25> generate_entries{{
      {vecto::core::GenerateModifierKind::path_offset, "Path Offset"},
      {vecto::core::GenerateModifierKind::path_outline, "Path Outline"},
      {vecto::core::GenerateModifierKind::rounding, "Rounding"},
      {vecto::core::GenerateModifierKind::vertex_bevel, "Vertex Bevel"},
      {vecto::core::GenerateModifierKind::extend_curve, "Extend Curve"},
      {vecto::core::GenerateModifierKind::trim, "Trim"},
      {vecto::core::GenerateModifierKind::overlap_trim, "Overlap Trim"},
      {vecto::core::GenerateModifierKind::cross_cut, "Cross Cut"},
      {vecto::core::GenerateModifierKind::subdivide, "Subdivide"},
      {vecto::core::GenerateModifierKind::segmentize, "Segmentize"},
      {vecto::core::GenerateModifierKind::interpolate, "Interpolate"},
      {vecto::core::GenerateModifierKind::resampler, "Resampler"},
      {vecto::core::GenerateModifierKind::weld, "Weld"},
      {vecto::core::GenerateModifierKind::bridge, "Bridge"},
      {vecto::core::GenerateModifierKind::close_gaps, "Close Gaps"},
      {vecto::core::GenerateModifierKind::symmetry, "Symmetry"},
      {vecto::core::GenerateModifierKind::extrude, "Extrude"},
      {vecto::core::GenerateModifierKind::sdf_blend, "SDF Blend"},
      {vecto::core::GenerateModifierKind::grid_split, "Grid Split"},
      {vecto::core::GenerateModifierKind::flow_trails, "Flow Trails"},
      {vecto::core::GenerateModifierKind::triangulate, "Triangulate"},
      {vecto::core::GenerateModifierKind::delaunay, "Delaunay"},
      {vecto::core::GenerateModifierKind::convex_hull, "Convex Hull"},
      {vecto::core::GenerateModifierKind::connect_nearest, "Connect Nearest Points"},
      {vecto::core::GenerateModifierKind::bezier_handles, "Bezier Handles"}}};
  for (std::size_t index = 0; index < generate_actions_.size(); ++index) {
    const auto [kind, name] = generate_entries[index];
    auto* action = new QAction(QString::fromLatin1(name), this);
    if (kind == vecto::core::GenerateModifierKind::connect_nearest)
      action->setIcon(ui_icon(u"waypoints", {18, 18}));
    QString object_name = QStringLiteral("Create") + QString::fromLatin1(name);
    object_name.remove(u' '); object_name.remove(u'-');
    action->setObjectName(object_name);
    action->setToolTip(QString::fromLatin1(name) +
        QStringLiteral(" · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
    connect(action, &QAction::triggered, this, [this, kind, finish_creation] {
      if (kind == vecto::core::GenerateModifierKind::connect_nearest)
        finish_creation(editor_.creation.create_connect_nearest(current_creation_mode()));
      else
        finish_creation(editor_.creation.create_generate(kind, current_creation_mode()));
    });
    tag_modifier_menu_entry(action, "modifier.generate.", vecto::core::generate_modifier_kind_name(kind));
    generate_actions_[index] = action;
  }

  create_edge_highlight_action_ = new QAction(QStringLiteral("Edge Highlight"), this);
  create_edge_highlight_action_->setObjectName(QStringLiteral("CreateEdgeHighlight"));
  create_edge_highlight_action_->setToolTip(QStringLiteral(
      "Directional vector edge highlights · Click: wrap selection · Shift: child · Alt: wrap selection · Ctrl: sibling"));
  connect(create_edge_highlight_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.creation.create_generate(vecto::core::GenerateModifierKind::edge_highlight, current_creation_mode()));
  });

  static constexpr std::array<std::pair<vecto::core::GenerateModifierKind, const char*>, 7> growth_entries{{
      {vecto::core::GenerateModifierKind::minimum_spanning_tree, "Minimum Spanning Tree"},
      {vecto::core::GenerateModifierKind::shortest_path, "Shortest Path"},
      {vecto::core::GenerateModifierKind::space_colonization, "Space Colonization"},
      {vecto::core::GenerateModifierKind::diffusion_limited_aggregation, "Diffusion-Limited Aggregation"},
      {vecto::core::GenerateModifierKind::differential_growth, "Differential Growth"},
      {vecto::core::GenerateModifierKind::physarum, "Physarum (Slime Mold)"},
      {vecto::core::GenerateModifierKind::eden_growth, "Eden Growth"}}};
  for (std::size_t i = 0; i < growth_entries.size(); ++i) {
    const auto [kind, name] = growth_entries[i];
    auto* action = new QAction(QString::fromLatin1(name), this);
    auto id = QStringLiteral("Create") + QString::fromLatin1(name);
    id.remove(u' '); id.remove(u'-');
    action->setObjectName(kind == vecto::core::GenerateModifierKind::physarum ? QStringLiteral("CreatePhysarum") : id);
    action->setToolTip(QString::fromLatin1(name) + QStringLiteral(" · Curves or point clouds · Click/Alt: wrap selection · Shift: child · Ctrl: sibling"));
    connect(action, &QAction::triggered, this, [this, kind, finish_creation] {
      finish_creation(editor_.creation.create_generate(kind, current_creation_mode()));
    });
    tag_modifier_menu_entry(action, "modifier.generate.", vecto::core::generate_modifier_kind_name(kind));
    growth_actions_[i] = action;
  }

  for (std::size_t index = 0; index < effector_actions_.size(); ++index) {
    const auto entry = kEffectorCreationCatalog[index];
    auto* action = new QAction(QString::fromLatin1(entry.name) + QStringLiteral(" Effector"), this);
    action->setObjectName(QStringLiteral("Create") + QString::fromLatin1(entry.name) + QStringLiteral("Effector"));
    action->setToolTip(QStringLiteral(
        "Click: assign to selected Cloners, Text or Blends · Shift: assign as generator child · Alt: parent · Ctrl: sibling"));
    connect(action, &QAction::triggered, this, [this, kind = entry.kind, finish_creation] {
      finish_creation(editor_.fields.create_effector(kind, current_creation_mode()));
    });
    effector_actions_[index] = action;
  }
  for (std::size_t index = 0; index < field_actions_.size(); ++index) {
    const auto entry = kFieldCreationCatalog[index];
    auto* action = new QAction(QString::fromLatin1(entry.name) + QStringLiteral(" Field"), this);
    action->setObjectName(QStringLiteral("Create") + QString::fromLatin1(entry.name) + QStringLiteral("Field"));
    action->setToolTip(QStringLiteral(
        "Click: add to selected Effectors · Shift: assign as Effector/modifier child · Alt: parent · Ctrl: sibling"));
    connect(action, &QAction::triggered, this, [this, kind = entry.kind, finish_creation] {
      finish_creation(editor_.fields.create_field(kind, current_creation_mode()));
    });
    field_actions_[index] = action;
  }

  create_artboard_action_ = new QAction(QStringLiteral("Artboard"), this);
  create_artboard_action_->setObjectName(QStringLiteral("CreateArtboardMenuAction"));
  connect(create_artboard_action_, &QAction::triggered, this, [this, finish_creation] {
    finish_creation(editor_.artboards.create_artboard());
  });

  // A procedural PBR material covering the active artboard (procedural-materials.md 8). A
  // second Material on one artboard is refused with a warning naming the first.
  create_material_action_ = new QAction(ui_icon(u"material-tag", {18, 18}), QStringLiteral("Material"), this);
  create_material_action_->setObjectName(QStringLiteral("CreateMaterial"));
  create_material_action_->setToolTip(vecto::ui::windows::attribute_action_tooltip(create_material_action_->objectName()));
  connect(create_material_action_, &QAction::triggered, this, [this] {
    const auto result = editor_.creation.create_node(vecto::core::NodeKind::material, current_creation_mode());
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene();
    sync_panels();
  });
}

}  // namespace vecto_desktop

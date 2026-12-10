// Rig presets and templates (DrawingLayerCommands::create_rig_preset; rigging Stage 11c):
// editable native Bones, IK and Spring Chain tags, controls and poses assembled from the
// proven parts (Stages 3–10). Nothing is generated at evaluation time.
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_pose_capture.hpp"
#include "rig_symmetry_sync.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <array>
#include <tuple>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }
constexpr double kDegrees = 180.0 / std::numbers::pi;

// Builds into a candidate document; every call reports failure through `ok`.
struct Builder final {
  Document& d;
  Uuid board;
  std::vector<Uuid> created;
  bool ok{true};

  HierarchyTarget at(const std::optional<Uuid>& parent) const {
    const auto* children = d.children_of(parent ? *parent : board);
    return {board, parent, children ? children->size() : 0};
  }
  Uuid group(const std::optional<Uuid>& parent, std::string name, Point position = {}, double rotation = 0) {
    TransformIntent transform;
    transform.position = position;
    transform.rotation = rotation;
    const auto id = d.create_group(at(parent), transform, std::move(name));
    if (id.text().empty()) ok = false;
    else created.push_back(id);
    return id;
  }
  // A Bone in its parent's space; `sharpness` shapes its base joint for bound artwork.
  Uuid bone(const std::optional<Uuid>& parent, std::string name, Point position, double rotation, double length,
            double sharpness = 0.5) {
    const auto id = group(parent, std::move(name), position, rotation);
    if (!ok) return id;
    auto value = *d.find_group(id);
    auto& intent = value.bone.emplace();
    intent.length = std::max(1.0, length);
    intent.joint_sharpness = sharpness;
    intent.rest = {position, rotation};
    ok = ok && d.replace_group(id, std::move(value));
    return id;
  }
  // A chain of Bones from `parent`: the first at `position`/`rotation`, each next at the
  // previous tip turned by `bend`.
  std::vector<Uuid> chain(const std::optional<Uuid>& parent, const std::vector<std::string>& names, Point position,
                          double rotation, const std::vector<double>& lengths, double bend = 0, double sharpness = 0.5) {
    std::vector<Uuid> result;
    for (std::size_t i = 0; i < names.size() && ok; ++i) {
      result.push_back(bone(i ? std::optional{result.back()} : parent, names[i], i ? Point{lengths[i - 1], 0} : position,
                            i ? bend : rotation, lengths[i], sharpness));
    }
    return result;
  }
  Uuid control(const std::optional<Uuid>& parent, std::string name, Point position, NullShape shape, double size,
               Color color = {250, 196, 30, 255}) {
    const auto id = group(parent, std::move(name), position);
    if (!ok) return id;
    auto value = *d.find_group(id);
    value.null_display.shape = shape;
    value.null_display.size = size;
    value.null_display.color = color;
    if (shape == NullShape::slider) value.null_display.aspect = 4;
    ok = ok && d.replace_group(id, std::move(value));
    return id;
  }
  void tag(const Uuid& owner, ConstraintTag tag) {
    if (!ok) return;
    tag.id = make_uuid_v7();
    if (tag.name.empty()) tag.name = std::string(object_constraint_kind_label(tag.kind));
    const auto* stack = d.object_constraints.find(owner);
    auto tags = stack ? stack->tags : std::vector<ConstraintTag>{};
    tags.push_back(std::move(tag));
    ok = d.object_constraints.set(owner, std::move(tags));
  }
  // An IK Chain from `root` to `end` with its End Target control at the tip, placed in
  // `controls`' space; Follow turns the end's child Bones with the target. Returns the
  // End and Bend Targets (empty when not made).
  std::array<Uuid, 2> ik(const Uuid& root, const Uuid& end, const std::optional<Uuid>& controls, std::string name,
                         double follow = 0, double bend_side = 0) {
    if (!ok) return {};
    const auto* end_bone = d.find_group(end);
    const auto end_world = d.world_matrix(end);
    const auto space = controls ? d.world_matrix(*controls) : std::optional{affine_from(d.find_artboard(board)->transform)};
    const auto inverse_space = space ? inverse(*space) : std::nullopt;
    if (!end_bone || !end_world || !inverse_space) { ok = false; return {}; }
    const auto tip = transform_point(*end_world, {end_bone->bone->length, 0});
    const auto target = control(controls, std::move(name), transform_point(*inverse_space, tip), NullShape::crosshair, 30);
    ConstraintTag value;
    value.kind = ObjectConstraintKind::ik_chain;
    value.ik.end_bone = end;
    value.ik.end_target = target;
    value.ik.end_follow = follow;
    if (const auto offset = ik_end_offset(d, end, target)) value.ik.end_offset = *offset;
    if (bend_side != 0) {
      // A Bend Target beside the middle joint keeps the side when the limb straightens.
      const auto joint = transform_point(*end_world, {});
      const auto root_world = d.world_matrix(root);
      if (root_world) {
        const Point along{tip.x - transform_point(*root_world, {}).x, tip.y - transform_point(*root_world, {}).y};
        const double length = std::max(1e-9, std::hypot(along.x, along.y));
        const Point side{-along.y / length * bend_side, along.x / length * bend_side};
        value.ik.bend_target = control(controls, "Bend Target", transform_point(*inverse_space, {joint.x + side.x, joint.y + side.y}),
                                       NullShape::diamond, 16);
      }
    }
    const auto bend = value.ik.bend_target;
    tag(root, std::move(value));
    return {target, bend};
  }
  void spring(const Uuid& root, const Uuid& end, double frequency, double damping, double gravity, double drag = 0) {
    ConstraintTag value;
    value.kind = ObjectConstraintKind::spring_chain;
    value.ik.end_bone = end;
    value.settings.chain_frequency_root = frequency;
    value.settings.chain_frequency_tip = frequency * 1.4;
    value.settings.chain_damping_root = damping;
    value.settings.chain_damping_tip = damping * 0.8;
    value.settings.chain_gravity_root = gravity * 0.5;
    value.settings.chain_gravity_tip = gravity;
    value.settings.drag = drag;
    tag(root, std::move(value));
  }
};

std::vector<double> tapered(double total, std::size_t count, double taper) {
  std::vector<double> lengths;
  double sum = 0;
  for (std::size_t i = 0; i < count; ++i) sum += std::pow(taper, double(i));
  for (std::size_t i = 0; i < count; ++i) lengths.push_back(total * std::pow(taper, double(i)) / sum);
  return lengths;
}
std::vector<std::string> numbered(const std::string& name, std::size_t count) {
  std::vector<std::string> result;
  for (std::size_t i = 0; i < count; ++i) result.push_back(name + " " + std::to_string(i + 1));
  return result;
}
std::string sided(const std::string& name, bool left) { return name + (left ? " L" : " R"); }

// Limb, tail and strand parts in `parent`'s space from `start` along `rotation`.
std::vector<Uuid> limb_part(Builder& b, RigPreset preset, const std::optional<Uuid>& parent,
                            const std::optional<Uuid>& controls, Point start, double rotation, double length,
                            const std::string& suffix = {}) {
  const auto name = [&](const char* base) { return std::string(base) + suffix; };
  switch (preset) {
    case RigPreset::smooth_limb: {
      auto bones = b.chain(parent, {name("Upper"), name("Lower")}, start, rotation, {length / 2, length / 2}, -15, 0);
      if (b.ok) b.ik(bones.front(), bones.back(), controls, name("Limb Target"), 0, 1);
      return bones;
    }
    case RigPreset::structured_limb: {
      auto bones = b.chain(parent, {name("Upper"), name("Lower"), name("End")}, start, rotation,
                           {length * 0.42, length * 0.42, length * 0.16}, -15, 1);
      if (b.ok) b.ik(bones[0], bones[1], controls, name("Limb Target"), 1, 1);
      return bones;
    }
    case RigPreset::tail: {
      auto bones = b.chain(parent, numbered(name("Tail"), 6), start, rotation, tapered(length, 6, 0.85), 0, 0);
      if (b.ok) b.spring(bones.front(), bones.back(), 1.6, 0.35, 120);
      return bones;
    }
    case RigPreset::hair_strand: {
      auto bones = b.chain(parent, numbered(name("Strand"), 5), start, rotation, tapered(length, 5, 0.9), 0, 0);
      if (b.ok) b.spring(bones.front(), bones.back(), 1.1, 0.25, 400, 0.6);
      return bones;
    }
    default: return {};
  }
}

}  // namespace

bool link_property_to_control(Document& document, const Uuid& owner, std::string_view address, const Uuid& control) {
  auto tag = make_property_link(document, owner, address);
  const auto link = tag ? property_link(document, owner, *tag) : std::nullopt;
  const auto target = property_link_target(document, owner, address);
  if (!tag || !link || !target) return false;
  auto wired = *link;
  wired.source = control;
  wired.source_property = property_link_default_source(document, owner, *target, control);
  if (!build_property_link(document, owner, wired, *tag)) return false;
  auto graphs = document.object_of(owner)->node_graphs;
  graphs.push_back(std::move(*tag));
  return document.replace_node_graphs(owner, std::move(graphs));
}

namespace {
// A template's own records: its left/right pairs (front-facing templates) and joint labels.
struct TemplateParts final {
  std::vector<std::pair<Uuid, Uuid>> sides;
  std::vector<RigGuide::Label> labels;
  void label(std::initializer_list<RigGuide::Label> entries) { labels.insert(labels.end(), entries); }
};

// Templates: a top-level group (or inside the Shift-selected group) at `centre`, sized by `h`.
Uuid build_template(Builder& b, RigPreset preset, const std::optional<Uuid>& host, Point centre, double h,
                    TemplateParts& parts) {
  const auto top = b.group(host, preset == RigPreset::biped ? "Biped" : preset == RigPreset::quadruped ? "Quadruped"
                                 : preset == RigPreset::tentacles ? "Creature" : "Face",
                           host ? Point{} : centre);
  const auto controls = b.group(top, "Controls");
  if (preset == RigPreset::biped) {
    // Spine up from the hips (Bones point up: local +Y is screen right).
    const auto spine = b.chain(top, {"Hips", "Spine", "Chest", "Neck", "Head"}, {0, 0}, -90,
                               {h * 0.1, h * 0.14, h * 0.14, h * 0.05, h * 0.12}, 0, 0.5);
    if (spine.size() == 5)
      parts.label({{{spine[0], false}, "Pelvis"}, {{spine[0], true}, "Waist"}, {{spine[1], true}, "Chest"},
                   {{spine[2], true}, "Neck"}, {{spine[3], true}, "Head"}, {{spine[4], true}, "Head Top"}});
    std::array<std::vector<Uuid>, 2> arms, legs;
    std::array<std::array<Uuid, 2>, 2> hand_targets, foot_targets;
    for (const bool left : {true, false}) {
      const double side = left ? 1 : -1;
      const auto arm = b.chain(spine[2], {sided("Upper Arm", left), sided("Lower Arm", left), sided("Hand", left)},
                               {h * 0.12, side * h * 0.1}, left ? 165 : -165, {h * 0.16, h * 0.15, h * 0.06}, side * -10, 1);
      if (b.ok) hand_targets[left ? 0 : 1] = b.ik(arm[0], arm[1], controls, sided("Hand Target", left), 1, -side);
      arms[left ? 0 : 1] = arm;
      const auto leg = b.chain(spine[0], {sided("Upper Leg", left), sided("Lower Leg", left), sided("Foot", left)},
                               {0, side * h * 0.06}, 180, {h * 0.22, h * 0.21, h * 0.07}, side * 10, 1);
      if (b.ok && leg.size() == 3) {
        // The foot points forward (outward) from the ankle.
        auto foot = *b.d.find_group(leg[2]);
        foot.transform.rotation = foot.bone->rest.rotation = side * -80;
        b.ok = b.d.replace_group(leg[2], std::move(foot));
      }
      if (b.ok) foot_targets[left ? 0 : 1] = b.ik(leg[0], leg[1], controls, sided("Foot Target", left), 1, side);
      legs[left ? 0 : 1] = leg;
      if (arm.size() == 3 && leg.size() == 3)
        parts.label({{{arm[0], false}, sided("Shoulder", left)}, {{arm[0], true}, sided("Elbow", left)},
                     {{arm[1], true}, sided("Wrist", left)}, {{arm[2], true}, sided("Fingertips", left)},
                     {{leg[0], false}, sided("Hip", left)}, {{leg[0], true}, sided("Knee", left)},
                     {{leg[1], true}, sided("Ankle", left)}, {{leg[2], true}, sided("Toes", left)}});
    }
    // Front-facing: each left part pairs with its right one (Stage 11d live symmetry).
    for (const auto* side : {&arms, &legs})
      for (std::size_t i = 0; i < (*side)[0].size() && i < (*side)[1].size(); ++i) parts.sides.emplace_back((*side)[0][i], (*side)[1][i]);
    for (const auto* targets : {&hand_targets, &foot_targets})
      for (std::size_t i = 0; i < 2; ++i)
        if (!(*targets)[0][i].empty() && !(*targets)[1][i].empty()) parts.sides.emplace_back((*targets)[0][i], (*targets)[1][i]);
  } else if (preset == RigPreset::quadruped) {
    const auto spine = b.chain(top, {"Pelvis", "Spine", "Chest"}, {-h * 0.3, 0}, 0, {h * 0.2, h * 0.2, h * 0.15}, 0, 0.5);
    const auto neck = b.chain(spine[2], {"Neck", "Head"}, {h * 0.15, 0}, -45, {h * 0.15, h * 0.15}, 40, 0.5);
    const auto tail = limb_part(b, RigPreset::tail, spine[0], std::nullopt, {0, 0}, 180, h * 0.45);
    if (spine.size() == 3 && neck.size() == 2 && !tail.empty())
      parts.label({{{spine[0], false}, "Hips"}, {{spine[0], true}, "Back"}, {{spine[1], true}, "Shoulders"},
                   {{spine[2], true}, "Neck Base"}, {{neck[0], true}, "Head"}, {{neck[1], true}, "Nose"},
                   {{tail.front(), false}, "Tail Base"}, {{tail.back(), true}, "Tail Tip"}});
    for (const auto& [base, name, x] : {std::tuple{spine[2], "Front Leg", h * 0.12}, std::tuple{spine[0], "Back Leg", h * 0.02}})
      for (const bool left : {true, false}) {
        const auto leg = b.chain(base, {sided(std::string(name) + " Upper", left), sided(std::string(name) + " Lower", left),
                                        sided(std::string(name) + " Paw", left)},
                                 {x + (left ? h * 0.02 : -h * 0.02), 0}, 90, {h * 0.18, h * 0.17, h * 0.06}, 10, 1);
        if (b.ok && leg.size() == 3) {
          auto paw = *b.d.find_group(leg[2]);
          paw.transform.rotation = paw.bone->rest.rotation = -80;
          b.ok = b.d.replace_group(leg[2], std::move(paw));
        }
        if (b.ok) b.ik(leg[0], leg[1], controls, sided(std::string(name) + " Target", left), 1, -1);
        if (leg.size() == 3) {
          const bool front = std::string_view(name) == "Front Leg";
          parts.label({{{leg[0], false}, sided(front ? "Shoulder" : "Hip", left)},
                       {{leg[0], true}, sided(front ? "Elbow" : "Knee", left)},
                       {{leg[1], true}, sided(front ? "Wrist" : "Hock", left)}, {{leg[2], true}, sided("Toes", left)}});
        }
      }
  } else if (preset == RigPreset::tentacles) {
    const auto body = b.bone(top, "Body", {0, 0}, -90, h * 0.15, 0.5);
    parts.label({{{body, false}, "Body"}, {{body, true}, "Head"}});
    for (int i = 0; i < 6 && b.ok; ++i) {
      const auto arm = b.chain(body, numbered("Tentacle " + std::to_string(i + 1), 6), {0, 0}, 120 + 24 * i,
                               tapered(h * 0.5, 6, 0.85), 0, 0);
      if (b.ok) b.spring(arm.front(), arm.back(), 1.2, 0.3, 60, 0.3);
      if (!arm.empty()) parts.label({{{arm.back(), true}, "Tentacle " + std::to_string(i + 1) + " Tip"}});
    }
  } else {
    // Face: head, jaw and brows with poses driven by slider controls.
    const auto head = b.bone(top, "Head", {0, h * 0.25}, -90, h * 0.5, 0.5);
    const auto jaw = b.bone(head, "Jaw", {h * 0.18, 0}, 180, h * 0.18, 0.5);
    std::vector<Uuid> brows, eyes;
    for (const bool left : {true, false}) {
      const double side = left ? 1 : -1;
      brows.push_back(b.bone(head, sided("Brow", left), {h * 0.32, side * h * 0.05}, left ? 90 : -90, h * 0.08, 0.5));
      eyes.push_back(b.control(head, sided("Eye", left), {h * 0.27, side * h * 0.09}, NullShape::circle, h * 0.05,
                               {80, 180, 255, 255}));
    }
    parts.label({{{head, false}, "Neck"}, {{head, true}, "Head Top"}, {{jaw, false}, "Jaw Hinge"}, {{jaw, true}, "Chin"}});
    if (brows.size() == 2 && eyes.size() == 2) {
      parts.label({{{brows[0], false}, "Brow Inner L"}, {{brows[0], true}, "Brow Outer L"},
                   {{brows[1], false}, "Brow Inner R"}, {{brows[1], true}, "Brow Outer R"}});
      parts.sides.emplace_back(brows[0], brows[1]);
      parts.sides.emplace_back(eyes[0], eyes[1]);
    }
    if (b.ok) {
      // Neutral, then three poses: changes from Neutral only.
      ConstraintTag face;
      face.kind = ObjectConstraintKind::poses;
      face.poses.neutral = rig_pose_values(b.d, head);
      const auto value = [&](const Uuid& owner, std::string_view property, AnimationValue v) {
        return RigPoseValue{owner, std::string(property), std::move(v)};
      };
      face.poses.poses.push_back({make_uuid_v7(), "Jaw Open", 0,
                             {value(jaw, kTransformPositionX, b.d.transform_of(jaw)->position.x - h * 0.04),
                              value(jaw, "bone.stretch", 1.25)}});
      face.poses.poses.push_back({make_uuid_v7(), "Brows Up", 0,
                             {value(brows[0], kTransformPositionX, b.d.transform_of(brows[0])->position.x + h * 0.03),
                              value(brows[1], kTransformPositionX, b.d.transform_of(brows[1])->position.x + h * 0.03)}});
      face.poses.poses.push_back({make_uuid_v7(), "Blink", 0,
                             {value(eyes[0], kTransformScaleY, 0.1), value(eyes[1], kTransformScaleY, 0.1)}});
      b.tag(head, std::move(face));
      // A Slider per pose, linked to its weight (Link Property, LINK-001).
      const auto* tag = b.ok ? &b.d.object_constraints.find(head)->tags.back() : nullptr;
      const auto pose_list = tag ? tag->poses.poses : std::vector<RigPose>{};
      const auto tag_id = tag ? tag->id : Uuid{};
      for (std::size_t i = 0; i < pose_list.size() && b.ok; ++i) {
        const auto slider = b.control(controls, pose_list[i].name, {h * 0.45, -h * 0.2 + double(i) * h * 0.12},
                                      NullShape::slider, h * 0.04);
        b.ok = b.ok && link_property_to_control(b.d, head, rig_pose_weight_address(tag_id, pose_list[i].id), slider);
      }
    }
  }
  return top;
}
}  // namespace

ActionResult DrawingLayerCommands::create_rig_preset(RigPreset preset, CreationMode mode) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a rig");
  if (editor_.session_.text_edit) return failure("Finish editing text before adding a rig");
  const auto& doc = editor_.session_.document;
  const auto& selection = editor_.session_.selection.ordered;
  const auto* active = doc.find_artboard(editor_.session.active_artboard_id());
  if (!active) return failure("Open an artboard to add a rig");
  const auto& board = *active;
  const bool part = preset == RigPreset::smooth_limb || preset == RigPreset::structured_limb ||
                    preset == RigPreset::tail || preset == RigPreset::hair_strand;
  // Shift: inside the selected Bone (at its tip) or group; limbs fit selected artwork.
  const auto host = mode == CreationMode::child && selection.size() == 1 && doc.find_group(selection.front())
                        ? std::optional{selection.front()} : std::nullopt;
  std::optional<Uuid> artwork;
  if (part && !host && selection.size() == 1 && !doc.find_group(selection.front()) && doc.transform_of(selection.front()))
    artwork = selection.front();
  auto candidate = doc;
  Builder b{candidate, board.id, {}, true};
  const double size = std::min(board.width, board.height) * 0.6;
  const Point centre{board.width / 2, board.height / 2};
  std::vector<Uuid> bound;  // Bones the selected artwork binds to
  std::optional<Uuid> root;
  // Templates fit the selected character artwork (rigging Stage 11d joint guide).
  std::vector<Uuid> fit_artwork;
  std::optional<Rect> fit_bounds;
  std::vector<RigGuide::Label> labels;
  if (!part && !host) {
    for (const auto& id : doc.hierarchy_roots(selection))
      if (doc.transform_of(id) && !doc.find_artboard(id) && !bone_of(doc, id)) fit_artwork.push_back(id);
    const auto inverse_board = inverse(affine_from(board.transform));
    const auto fitted = [&](std::optional<Uuid> node) {
      for (; node; node = doc.parent_of(*node))
        if (std::ranges::find(fit_artwork, *node) != fit_artwork.end()) return true;
      return false;
    };
    for (const auto& proxy : editor_.frame.scene().manipulation_proxies)
      if (inverse_board && fitted(proxy.owner)) {
        const auto value = transformed_bounds(proxy.local_bounds, compose(*inverse_board, proxy.world_matrix));
        fit_bounds = fit_bounds ? united(*fit_bounds, value) : value;
      }
    if (!fit_artwork.empty() && (!fit_bounds || fit_bounds->empty()))
      return failure("The selected artwork has no visible bounds to fit");
  }
  if (part) {
    std::optional<Uuid> parent = host;
    Point start{centre.x - size / 3, centre.y};
    double rotation = 0, length = size * 2 / 3;
    if (host) {
      start = bone_of(doc, *host) ? Point{bone_of(doc, *host)->length, 0} : Point{};
      rotation = 0;
      length = bone_of(doc, *host) ? bone_of(doc, *host)->length * 1.5 : size / 2;
    } else if (artwork) {
      // The artwork's long axis: left to right, or top to bottom.
      std::optional<Rect> bounds;
      for (const auto& proxy : editor_.frame.scene().manipulation_proxies)
        if (proxy.owner == *artwork) {
          const auto value = transformed_bounds(proxy.local_bounds, proxy.world_matrix);
          bounds = bounds ? united(*bounds, value) : value;
        }
      if (!bounds || bounds->empty()) return failure("The selected artwork has no visible bounds to fit");
      parent = doc.parent_of(*artwork);
      if (parent && !doc.find_group(*parent)) parent.reset();
      const auto space = parent ? doc.world_matrix(*parent) : std::optional{affine_from(board.transform)};
      const auto inverse_space = space ? inverse(*space) : std::nullopt;
      if (!inverse_space) return failure("The artwork's parent space is singular");
      const bool wide = bounds->width >= bounds->height;
      const Point from = wide ? Point{bounds->x, bounds->y + bounds->height / 2} : Point{bounds->x + bounds->width / 2, bounds->y};
      const Point to = wide ? Point{bounds->x + bounds->width, from.y} : Point{from.x, bounds->y + bounds->height};
      const auto a = transform_point(*inverse_space, from), c = transform_point(*inverse_space, to);
      start = a;
      rotation = std::atan2(c.y - a.y, c.x - a.x) * kDegrees;
      length = std::hypot(c.x - a.x, c.y - a.y);
    }
    const auto bones = limb_part(b, preset, parent, parent && !bone_of(doc, *parent) ? parent : std::nullopt, start,
                                 rotation, length);
    if (!bones.empty()) root = bones.front();
    bound = bones;
  } else {
    TemplateParts parts;
    root = build_template(b, preset, host, centre, size, parts);
    // Fitted to the selected artwork: rebuilt so its joints fill the artwork's bounds.
    if (b.ok && fit_bounds) {
      // The joints' extent (points, so not Rect union, which skips empty rectangles).
      Point low{1e300, 1e300}, high{-1e300, -1e300};
      const auto inverse_board = inverse(affine_from(board.transform));
      for (const auto& id : b.created)
        if (const auto* bone = bone_of(candidate, id); bone && inverse_board && candidate.world_matrix(id))
          for (const Point p : {Point{}, Point{bone->length, 0}}) {
            const auto at = transform_point(*inverse_board, transform_point(*candidate.world_matrix(id), p));
            low = {std::min(low.x, at.x), std::min(low.y, at.y)};
            high = {std::max(high.x, at.x), std::max(high.y, at.y)};
          }
      const std::optional<Rect> joints = high.x > low.x && high.y > low.y
          ? std::optional{Rect{low.x, low.y, high.x - low.x, high.y - low.y}} : std::nullopt;
      if (!joints) return failure("The template could not be fitted");
      const double scale = std::min(fit_bounds->width / joints->width, fit_bounds->height / joints->height);
      const Point fitted{fit_bounds->x + fit_bounds->width / 2 - scale * (joints->x + joints->width / 2 - centre.x),
                         fit_bounds->y + fit_bounds->height / 2 - scale * (joints->y + joints->height / 2 - centre.y)};
      candidate = doc;
      b.created.clear();
      parts = {};
      root = build_template(b, preset, host, fitted, size * scale, parts);
    }
    // Left and right sides edit as symmetric pairs, parents first.
    for (const auto& [left, right] : parts.sides)
      if (const auto reflection = rig_pair_reflection(candidate, left, right, [&](const Uuid& x, const Uuid& y) {
            return candidate.rig_symmetry.partner_of(x) == y;
          }))
        b.ok = b.ok && candidate.rig_symmetry.pair({left, right, RigSymmetryKind::mirror, *reflection});
    labels = std::move(parts.labels);
  }
  if (!b.ok || !root) return failure("The rig could not be created here");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{*root}, *root, *root};
  editor_.evaluate();
  editor_.push_history("Add Rig Preset", before);
  // Fitted parts bind the artwork they were fitted to (one more undo step).
  if (artwork && !bound.empty()) {
    std::vector<Uuid> binding{*artwork};
    // An IK limb binds through its root Bone (Bind to Bones expands it to the chain).
    if (preset == RigPreset::smooth_limb || preset == RigPreset::structured_limb) binding.push_back(bound.front());
    else binding.insert(binding.end(), bound.begin(), bound.end());
    editor_.session_.selection = {binding, binding.back(), binding.back()};
    if (const auto result = bind_to_bones(); !result.ok) return {true, "The rig was added; binding failed: " + result.message};
    editor_.session_.selection = {{*root}, *root, *root};
  }
  // A fitted template guides joint placement in Setup Mode; leaving it offers Bind.
  if (!fit_artwork.empty()) {
    rig_guide_ = RigGuide{*root, std::move(fit_artwork), std::move(labels)};
    if (const auto result = set_rig_setup_mode(true); !result.ok) return {true, "The rig was added; " + result.message};
  }
  return {true, {}};
}

ActionResult DrawingLayerCommands::apply_rig_behavior(RigBehavior behavior) {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto& doc = editor_.session_.document;
  std::vector<Uuid> scope;
  for (const auto& root : doc.hierarchy_roots(editor_.session_.selection.ordered))
    for (const auto& id : rig_pose_scope(doc, root)) scope.push_back(id);
  if (scope.empty()) return failure("Select a rig");
  auto candidate = doc;
  std::size_t changed = 0;
  for (const auto& id : scope) {
    if (const auto* group = candidate.find_group(id); group && group->bone) {
      auto value = *group;
      if (behavior == RigBehavior::stretch) value.bone->preserve_area = 0.5;
      else value.bone->joint_sharpness = 0;
      changed += candidate.replace_group(id, std::move(value)) ? 1 : 0;
    }
    if (const auto* stack = candidate.object_constraints.find(id); stack && behavior == RigBehavior::stretch) {
      auto tags = stack->tags;
      for (auto& tag : tags)
        if (tag.kind == ObjectConstraintKind::ik_chain) {
          tag.ik.stretch = true;
          tag.ik.max_stretch = std::max(tag.ik.max_stretch, 1.5);
          ++changed;
        }
      if (!candidate.object_constraints.set(id, std::move(tags))) return failure("A rig in the selection is locked");
    }
    if (const auto* bend = candidate.find_bend(id); bend && bend->kind == DeformerKind::rig_binding &&
        behavior == RigBehavior::soft && bend->rig_binding.method == RigBindingMethod::weighted) {
      auto value = *bend;
      value.rig_binding.delta_mush = true;
      changed += candidate.replace_bend(id, std::move(value)) ? 1 : 0;
    }
  }
  if (!changed) return failure("The selection has no Bones, IK Chains or bindings to change");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(behavior == RigBehavior::stretch ? "Stretch Character" : "Soft Character", before);
  return {true, {}};
}

}  // namespace vecto::core

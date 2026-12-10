// GAME-004: the document-only plan of a Game Character export: the node hierarchy in
// character space, the rigid cutouts, the Actions and the report rows that need no
// rendering (docs/plans/game-character-runtime/export-classification.md).
#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_constraints.hpp"  // GAME-020
#include "vecto/application/game_character_corrections.hpp"  // GAME-013
#include "vecto/application/game_character_bake.hpp"  // GAME-040

#include "vecto/application/game_character_mesh.hpp"  // GAME-010
#include "vecto/application/game_character_shared_atlas.hpp"  // GAME-044
#include "vecto/application/game_character_sequence.hpp"  // GAME-033
#include "vecto/application/game_character_draw_order.hpp"  // GAME-035
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"  // GAME-040: the Rig Binding method
#include "vecto/core/document_properties.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <unordered_set>

namespace vecto::application {
namespace {
using core::Document;
using core::Uuid;
using Status = GameCharacterStatus;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

bool special_container(const core::GroupIntent& g) noexcept {
  return g.layout || g.filter_layer || g.recording || g.perspective || g.pattern || g.live_paint || g.editorial ||
      g.composition || g.alembic || g.alembic_proxy || g.gltf_proxy || g.dimension || g.selection_object;
}

// The channel a Vecto property becomes, or empty when v0 cannot export it.
std::string_view channel_of(std::string_view property, bool bone) noexcept {
  if (property == core::kTransformPositionX) return "translate_x";
  if (property == core::kTransformPositionY) return "translate_y";
  if (property == core::kTransformRotation) return "rotate";
  if (property == core::kTransformScaleX) return "scale_x";
  if (property == core::kTransformScaleY) return "scale_y";
  if (bone && property == "bone.stretch") return "stretch";
  // GAME-012: orders a Live Mesh attachment's triangles; changes nothing else, as in Vecto.
  if (bone && property == "bone.in_front") return "in_front";
  return {};
}

class Planner final {
 public:
  Planner(const Document& document, const Uuid& root, const std::set<std::string>& excluded,
          std::span<const core::AnimationSource> baked)  // GAME-040: the export's baked Actions
      : doc_(document), root_(root), excluded_(excluded), baked_(baked) {}

  GameCharacterPlan run();

 private:
  void row(const Uuid& id, std::string feature, Status status, std::string reason = {}) {
    GameCharacterRow value;
    value.id = id.text();
    value.source = id;
    value.name = std::string(doc_.name_of(id));
    value.feature = std::move(feature);
    value.status = status;
    value.reason = std::move(reason);
    value.excluded = excluded_.contains(value.id);
    plan_.rows.push_back(std::move(value));
  }
  void add_node(const Uuid& id, std::optional<std::size_t> parent);
  static std::string node_problem(const core::GroupIntent& group);  // GAME-040
  void name_binding_rows();  // GAME-040
  void visit_children(const Uuid& id, std::size_t node);
  void visit(const Uuid& id, std::size_t node);
  void add_part(const Uuid& id, std::size_t node, std::string feature, std::string reason);
  bool visit_clip(const Uuid& id, std::size_t node);  // GAME-034
  void check_constraints(const Uuid& id);
  void check_names();
  void collect_actions();
  void convert_action(const core::AnimationSource& source);
  std::string convert_track(const core::AnimationTrack& track, const core::AnimationSource& source,
                            GameCharacterAction& action, bool& sampled, double& drift);

  const Document& doc_;
  Uuid root_;
  const std::set<std::string>& excluded_;
  std::span<const core::AnimationSource> baked_;  // GAME-040
  double drift_frame_{};  // GAME-040: the Action-local frame of the largest sampled-key drift
  GameCharacterPlan plan_;
  std::map<std::string, std::size_t> node_index_, part_index_;
  std::unordered_set<std::string> subtree_;
};

void Planner::add_node(const Uuid& id, std::optional<std::size_t> parent) {
  const auto* group = doc_.find_group(id);
  const auto& transform = group->transform;
  GameCharacterNode node;
  node.id = id;
  node.name = std::string(doc_.name_of(id));
  node.parent = parent;
  node.kind = group->bone ? GameCharacterNodeKind::bone : GameCharacterNodeKind::group;
  if (group->bone) node.bone = *group->bone;
  // The runtime node's origin is the Vecto pivot: shifting every child by the parent's
  // pivot keeps local = translate · rotate · scale (format.md section 2).
  const auto shift = parent ? plan_.nodes[*parent].origin : core::Point{};
  // The whole local matrix, including an exact affine or a compensation prefix that a
  // re-parenting edit left (it keeps the world pose), read back as position, rotation and scale.
  const auto local = core::decompose(core::affine_from(transform), transform.origin);
  const bool exact = local && !local->affine;
  const auto rest = exact ? *local : transform;
  node.x = parent ? rest.position.x - shift.x : 0;
  node.y = parent ? rest.position.y - shift.y : 0;
  node.rotation = rest.rotation;
  node.scale_x = rest.scale.x;
  node.scale_y = rest.scale.y;
  node.origin = transform.origin;
  node.key_offset = {rest.position.x - transform.position.x, rest.position.y - transform.position.y};
  // Keys replace the authored values below any prefix: they play the same in the game only
  // when the prefix only moves the node.
  node.keys_exact = std::abs(rest.rotation - transform.rotation) < 1e-9 &&
      std::abs(rest.scale.x - transform.scale.x) < 1e-12 && std::abs(rest.scale.y - transform.scale.y) < 1e-12;
  node_index_[id.text()] = plan_.nodes.size();
  plan_.nodes.push_back(std::move(node));
  const auto problem = node_problem(*group);
  const auto* feature = id == root_ ? "Game Character" : group->bone ? "Bone" : "Group";
  row(id, feature, problem.empty() ? Status::live : Status::refused, problem);
}

// GAME-040: a Rig Binding row says what it is as the Rig Binding's Method menu does (Curve
// Follow, Weighted, Mesh), then which deformation it writes where Deformation fits corrections:
// "Mesh, Live Mesh" and "Mesh, Corrections" (Both: two rows), "Mesh, Corrections" (Corrections).
// A Weighted binding with Delta Mush is "Weighted, Delta Mush".
void Planner::name_binding_rows() {
  using core::GameCharacterDeformation;
  using core::RigBindingMethod;
  const auto mode = plan_.settings.deformation;
  for (auto& row : plan_.rows) {
    const auto* bend = doc_.find_bend(row.source);
    if (row.feature != "Rig Binding" || !bend || bend->kind != core::DeformerKind::rig_binding) continue;
    const auto method = bend->rig_binding.method;
    std::string name = method == RigBindingMethod::mesh       ? "Mesh"
                       : method == RigBindingMethod::weighted ? "Weighted"
                                                              : "Curve Follow";
    const bool corrections_row = row.id != row.source.text();
    if (method == RigBindingMethod::mesh && corrections_row) {
      name += ", Corrections";
    } else if (method == RigBindingMethod::mesh && mode == GameCharacterDeformation::both) {
      const auto pair = game_character_corrections_row_id(row.source);
      if (std::ranges::find(plan_.rows, pair, &GameCharacterRow::id) != plan_.rows.end()) name += ", Live Mesh";
    } else if (method == RigBindingMethod::mesh && mode == GameCharacterDeformation::corrections &&
               row.status == Status::converted) {
      name += ", Corrections";
    } else if (method == RigBindingMethod::weighted && bend->rig_binding.delta_mush &&
               bend->rig_binding.mush_amount > 0) {
      name += ", Delta Mush";  // GAME-014 (D12): fitted with the corrections in every mode
    }
    row.feature = std::move(name);
  }
}

// Why a Group or Bone cannot be a game node, or empty. GAME-040: also asked for an excluded
// Group, so its row keeps its refusal.
std::string Planner::node_problem(const core::GroupIntent& group) {
  const auto& transform = group.transform;
  const auto local = core::decompose(core::affine_from(transform), transform.origin);
  if (!local || local->affine)
    return "This transform has skew. A game node has position, rotation and scale only. "
           "Reset the skew or move the artwork into an unskewed Group.";
  if (group.opacity != 1.0 ||
      (group.blend_mode != core::BlendMode::pass_through && group.blend_mode != core::BlendMode::normal) ||
      group.clip_children)
    return "Opacity, Blend Mode or Clip on this Group combine several cutouts, which a game draws one by one. "
           "Set Opacity to 100%, Blend Mode to Pass Through and turn Clip off.";
  // The atlas image of a cutout is rendered at rest, with the rest Stretch already in it; the
  // runtime scales a Bone's cutouts by its Stretch again (runtime/spec/format.md).
  if (group.bone && std::abs(group.bone->stretch - 1.0) > 1e-9)
    return "This Bone is stretched at rest, so its cutouts would come out at the wrong size in a game. "
           "Reset its Stretch at rest; keys in an Action may still change it.";
  return {};
}

void Planner::add_part(const Uuid& id, std::size_t node, std::string feature, std::string reason) {
  row(id, std::move(feature), Status::converted, std::move(reason));
  // GAME-040: the refusing check runs before an excluded part leaves, so an excluded row still
  // says why it was Refused (it no longer blocks: excluded rows never count).
  const auto blend = doc_.blend_mode_of(id).value_or(core::BlendMode::normal);
  using enum core::BlendMode;
  if (blend != normal && blend != add && blend != multiply && blend != screen && blend != pass_through) {
    auto& last = plan_.rows.back();
    last.status = Status::refused;
    last.reason = "Its Blend Mode has no game equivalent. Use Normal, Add, Multiply or Screen.";
  }
  if (plan_.rows.back().excluded) return;
  GameCharacterPart part;
  part.id = id;
  part.name = std::string(doc_.name_of(id));
  part.node = node;
  part.blend = blend;
  part_index_[id.text()] = plan_.parts.size();
  plan_.parts.push_back(std::move(part));
}

void Planner::check_constraints(const Uuid& id) {
  // GAME-020: constraint tags are compiled after the hierarchy (plan_game_character_constraints).
  (void)id;
}

void Planner::visit_children(const Uuid& id, std::size_t node) {
  if (const auto* children = doc_.children_of(id))
    for (const auto& child : *children) visit(child, node);
}

void Planner::visit(const Uuid& id, std::size_t node) {
  subtree_.insert(id.text());
  if (doc_.visibility_of(id) == core::Visibility::off || doc_.enabled_of(id) == false) {
    row(id, "Hidden", Status::not_in_output, "Hidden or turned off objects are not exported.");
    return;
  }
  // GAME-034: a Guide is left out of the drawing; a closed Guide path becomes bounds.
  if (plan_game_character_guide(doc_, plan_, id, node, excluded_)) return;
  check_constraints(id);
  // GAME-040: footage and 3D references are not part of a game character.
  if (auto verdict = game_character_object_row(doc_, id))
    return row(id, std::move(verdict->feature), verdict->status, std::move(verdict->reason));
  const auto kind = doc_.node_kind(id);
  if (const auto* group = doc_.find_group(id)) {
    if (group->camera) return row(id, "Camera", Status::not_in_output, "Cameras are not part of a game character.");
    if (group->particles_3d)
      return row(id, "Particles", Status::refused,
                 "Particles cannot be part of a game character. Move them out of the Game Character or exclude them.");
    // GAME-045: a defined character inside this one is an ordinary part of it here.
    if (group->drawing_sheet) {
      // GAME-033: one slot; its cels play as a sequence attachment (game_character_sequence.cpp).
      add_part(id, node, "Drawing Layer", "");
      return plan_game_character_drawing_layer(doc_, plan_, id);
    }
    if (special_container(*group))
      return add_part(id, node, "Cutout", "Rendered as one image at rest; it moves as a whole.");
    if (excluded_.contains(id.text())) {  // left out with everything inside it; the row keeps its status
      // GAME-040: a refused Group keeps its own reason while excluded.
      const auto problem = node_problem(*group);
      if (!problem.empty()) return row(id, group->bone ? "Bone" : "Group", Status::refused, problem);
      return row(id, group->bone ? "Bone" : "Group", Status::live, "Left out of the export with everything inside it.");
    }
    add_node(id, node);
    plan_game_character_attach_point(doc_, plan_, id, plan_.nodes.size() - 1);  // GAME-034
    visit_children(id, plan_.nodes.size() - 1);
    return;
  }
  if (visit_clip(id, node)) return;  // GAME-034: Clip children
  using enum core::NodeKind;
  switch (kind.value_or(path)) {
    case bend:
      return row(id, "Deformer", Status::refused,
                 "Deformers other than Rig Bindings export in a later version. Remove it, exclude it, "
                 "or use Bake Deformation to Paths.");  // GAME-040: wording; Rig Bindings replace this row
    case physics_constraint:
    case physics_force:
      return row(id, "Simulation", Status::refused,
                 // GAME-040: baking a cached simulation is not built.
                 "Simulations export in a later version. Exclude it; the game's own physics can take this role.");
    case mask:
      return row(id, "Mask", Status::refused, "Masks export in a later version. Exclude the mask or flatten it.");
    case effector:
    case field:
      return row(id, "Field", Status::not_in_output, "Read at rest by the artwork that uses it; its effect is in the images.");
    case material:
    case background:
    case spline_3d:
    case point_cloud:
    case parametric_3d:
      return row(id, "Not exported", Status::not_in_output, "This kind of object is not part of a game character.");
    default:
      return add_part(id, node, "Cutout", "Rendered into the atlas at rest; strokes stretch as an image.");
  }
}

// GAME-034: an object with Clip children (game_character_clips.hpp). Converted: one cutout with
// the clip rendered in; Live: the mask becomes a node with its own artwork as a cutout, its
// content is visited under it and the game clips that content. False when `id` is no clip.
bool Planner::visit_clip(const Uuid& id, std::size_t node) {
  auto verdict = game_character_clip_verdict(doc_, plan_, id);
  switch (verdict.kind) {
    case GameCharacterClipKind::none:
      return false;
    case GameCharacterClipKind::converted:
      add_part(id, node, "Clip", std::move(verdict.reason));
      return true;
    case GameCharacterClipKind::refused:
      row(id, "Clip", Status::refused, std::move(verdict.reason));
      return true;
    case GameCharacterClipKind::live:
      break;
  }
  std::string problem;
  auto mask = game_character_mask_node(doc_, plan_, id, node, problem);
  row(id, "Clip", problem.empty() ? Status::live : Status::refused, problem.empty() ? verdict.reason : problem);
  if (plan_.rows.back().excluded) return true;
  node_index_[id.text()] = plan_.nodes.size();
  plan_.nodes.push_back(std::move(mask));
  const auto mask_node = plan_.nodes.size() - 1;
  GameCharacterPart part;
  part.id = id;
  part.name = std::string(doc_.name_of(id));
  part.node = mask_node;
  part.blend = doc_.blend_mode_of(id).value_or(core::BlendMode::normal);
  part.clip_mask = true;
  part_index_[id.text()] = plan_.parts.size();
  plan_.parts.push_back(std::move(part));
  const auto first_part = plan_.parts.size();
  visit_children(id, mask_node);
  finish_game_character_clip(doc_, plan_, id, mask_node, first_part);
  return true;
}

void Planner::check_names() {
  const auto unique = [&](auto& items, std::string_view what) {
    std::map<std::string, std::size_t> seen;
    for (const auto& item : items) {
      if (!item.name.empty() && ++seen[item.name] < 2) continue;
      auto found = std::ranges::find(plan_.rows, item.id.text(), &GameCharacterRow::id);
      if (found == plan_.rows.end()) continue;
      found->status = Status::refused;
      found->reason = item.name.empty()
          ? "This " + std::string(what) + " has no name. A game finds it by name; give it one."
          : "Another " + std::string(what) + " in this character is also named " + in_quotes(item.name) +
                ". Names must be unique; rename one of them.";
    }
  };
  unique(plan_.nodes, "Bone or Group");
  unique(plan_.parts, "cutout");
  unique(plan_.actions, "Action");
}

GameCharacterPlan Planner::run() {
  plan_.root = root_;
  if (auto problem = game_character_problem(doc_, root_); !problem.empty()) {
    row(root_, "Game Character", Status::refused, std::move(problem));
    return std::move(plan_);
  }
  plan_.settings = doc_.characters.find(root_)->game_export;  // GAME-045: the character's Game Export
  plan_.name = plan_.settings.output_name.empty() ? std::string(doc_.name_of(root_)) : plan_.settings.output_name;
  if (!core::valid_game_character_output_name(plan_.name))
    plan_.name = "character";  // a Group name that is not a safe file name
  if (const auto* board = doc_.owning_artboard(root_)) plan_.frame_rate = board->timeline.fps;
  subtree_.insert(root_.text());
  check_constraints(root_);
  add_node(root_, std::nullopt);
  visit_children(root_, 0);
  // GAME-010: Rig Binding rows; Weighted bindings make their parts mesh attachments.
  plan_game_character_bindings(doc_, plan_, excluded_);
  plan_game_character_corrections(plan_, excluded_);  // GAME-013: rows of the Deformation setting
  name_binding_rows();  // GAME-040: "Mesh, Live Mesh", "Mesh, Corrections", "Weighted", ...
  plan_game_character_constraints(doc_, root_, excluded_, plan_);  // GAME-020
  plan_game_character_controls(doc_, root_, excluded_, plan_);     // GAME-022
  plan_game_character_animation_rows(doc_, root_, subtree_, excluded_, plan_);  // GAME-040: layers, clips
  collect_actions();
  finish_game_character_draw_order(doc_, root_, excluded_, plan_);  // GAME-035: rest values, the row
  // GAME-033: each Drawing Layer becomes a sequence or stays a cutout, with its row.
  finish_game_character_drawing_layers(doc_, plan_, excluded_);
  plan_game_character_skins(doc_, plan_, excluded_);  // GAME-032: Skins, after the Drawing Layers
  check_names();
  return std::move(plan_);
}

// --- Actions --------------------------------------------------------------------------

// An Action of this Game Character is a source assigned (GAME-003, "Action of") to the marked
// Group or to an object inside it: Create Clip assigns a new source to its clip's root, which
// is often a part of the character. A source that is no character's Action is not exported.
bool action_of_subtree(const core::AnimationSource& source, const std::unordered_set<std::string>& subtree) {
  return source.character && subtree.contains(source.character->text());
}

std::vector<const core::AnimationSource*> character_action_sources(
    const Document& document, const std::unordered_set<std::string>& subtree) {
  std::vector<const core::AnimationSource*> result;
  for (const auto& source : document.animation_sources())
    if (action_of_subtree(source, subtree)) result.push_back(&source);
  return result;
}

void Planner::collect_actions() {
  // GAME-040: an Action the export baked plays its baked tracks; a retargeted clip is a new Action.
  const auto baked = [&](const core::AnimationSource& source) -> const core::AnimationSource& {
    const auto found = std::ranges::find(baked_, source.id, &core::AnimationSource::id);
    return found == baked_.end() ? source : *found;
  };
  for (const auto* source : character_action_sources(doc_, subtree_)) convert_action(baked(*source));
  for (const auto& source : baked_)
    if (!doc_.find_animation_source(source.id)) convert_action(source);
  // Animation of this character that is not its Action is left out: say how to include it.
  for (const auto& source : doc_.animation_sources()) {
    if (action_of_subtree(source, subtree_)) continue;
    const bool touches = std::ranges::any_of(source.tracks, [&](const auto& track) {
      return subtree_.contains(track.owner.text());
    });
    if (!touches) continue;
    GameCharacterRow value;
    value.id = source.id.text();
    value.source = source.id;
    value.name = source.name;
    value.feature = "Animation";
    value.status = Status::not_in_output;
    value.reason = "This animation is not an Action of this character. Select its clip and choose the character "
                   "in Action of.";
    plan_.rows.push_back(std::move(value));
  }
  // Keys placed directly on the timeline are no Action: say how to make one.
  std::set<std::string> keyed;
  for (const auto& track : doc_.base_animation_tracks())
    if (subtree_.contains(track.owner.text()) && keyed.insert(track.owner.text()).second) {
      GameCharacterRow value;
      value.id = "timeline:" + track.owner.text();
      value.source = track.owner;
      value.name = std::string(doc_.name_of(track.owner));
      value.feature = "Timeline keys";
      value.status = Status::not_in_output;
      value.reason = "Keys on the timeline are not an Action. Use Create Clip to turn them into an Action.";
      plan_.rows.push_back(std::move(value));
    }
}

void Planner::convert_action(const core::AnimationSource& source) {
  GameCharacterRow value;
  value.id = source.id.text();
  value.source = source.id;
  value.name = source.name;
  value.feature = "Action";
  value.excluded = excluded_.contains(value.id);
  GameCharacterAction action;
  action.id = source.id;
  action.name = source.name;
  action.frame_rate = source.capture_fps;
  action.duration = std::max(0.0, source.range_end - source.range_start);
  action.loop = source.loop;
  // GAME-031: the Action's events at action-local frames, clamped into [0, duration].
  for (const auto& event : source.events)
    action.events.push_back({event.id, event.name, std::clamp(event.frame - source.range_start, 0.0, action.duration),
                             event.integer, event.number, event.text});
  bool sampled{};
  double drift{};
  drift_frame_ = 0;  // GAME-040
  std::string problem;
  for (const auto& track : source.tracks) {
    if (!track.enabled) continue;
    auto refused = convert_track(track, source, action, sampled, drift);
    if (problem.empty()) problem = std::move(refused);
  }
  // GAME-033: the Action's Drawing Layer exposures become sequence frame tracks.
  if (auto refused = convert_game_character_exposures(doc_, plan_, source); problem.empty())
    problem = std::move(refused);
  // GAME-022: Baked Link Property tags become keys at every Action frame.
  if (auto refused = bake_game_character_links(doc_, plan_, source, action); problem.empty()) problem = std::move(refused);
  if (!problem.empty()) {
    value.status = Status::refused;
    value.reason = std::move(problem);
  } else if (sampled) {
    value.status = Status::converted;
    char text[64];
    std::snprintf(text, sizeof text, "%.4g", drift);
    value.reason = "Some keys use easing, extrapolation or a bend between equal keys that the game cannot follow "
                   "exactly; they were sampled every frame. "
                   "Largest difference: " + std::string(text) + " px.";
    value.drift = drift;  // GAME-040
    value.drift_action = source.name;
    value.drift_frame = drift_frame_;
  } else {
    value.status = Status::live;
  }
  // GAME-040: a retargeted clip's Action keeps the clip's Baked row; a refusal replaces it.
  if (const auto clip = std::ranges::find(plan_.rows, value.id, &GameCharacterRow::id); clip != plan_.rows.end()) {
    if (value.status == Status::refused) {
      clip->status = Status::refused;
      clip->reason = value.reason;
    }
    if (!clip->excluded && clip->status != Status::refused) plan_.actions.push_back(std::move(action));
    return;
  }
  const bool keep = !value.excluded && value.status != Status::refused;
  plan_.rows.push_back(std::move(value));
  if (keep) plan_.actions.push_back(std::move(action));
}

double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }

// The runtime's value of a Bezier segment at normalized time `x`.
double bezier_at(const GameCharacterKey& a, const GameCharacterKey& b, double x) noexcept {
  double low = 0, high = 1;
  for (int i = 0; i < 48; ++i) {
    const double t = (low + high) / 2;
    const double u = 1 - t;
    const double at = 3 * u * u * t * a.cx1 + 3 * u * t * t * a.cx2 + t * t * t;
    (at < x ? low : high) = t;
  }
  const double t = (low + high) / 2;
  const double u = 1 - t;
  return u * u * u * a.value + 3 * u * u * t * a.cy1 + 3 * u * t * t * a.cy2 + t * t * t * b.value;
}

// The runtime's value of a key list at `frame` (hold outside the keys).
double runtime_value(const std::vector<GameCharacterKey>& keys, double frame) noexcept {
  if (frame <= keys.front().frame) return keys.front().value;
  if (frame >= keys.back().frame) return keys.back().value;
  const auto next = std::ranges::upper_bound(keys, frame, {}, &GameCharacterKey::frame);
  const auto& b = *next;
  const auto& a = *(next - 1);
  const double span = b.frame - a.frame;
  const double x = span > 0 ? (frame - a.frame) / span : 1;
  switch (a.interpolation) {
    case GameCharacterInterpolation::step: return a.value;
    case GameCharacterInterpolation::linear: return lerp(a.value, b.value, x);
    case GameCharacterInterpolation::bezier: return bezier_at(a, b, x);
  }
  return a.value;
}

std::optional<double> number_at(const core::AnimationTrack& track, double frame) noexcept {
  const auto value = core::sample_track(track, frame);
  if (!value || !std::holds_alternative<double>(*value)) return std::nullopt;
  return std::get<double>(*value);
}

std::string Planner::convert_track(const core::AnimationTrack& track, const core::AnimationSource& source,
                                   GameCharacterAction& action, bool& sampled, double& drift) {
  // GAME-022: a control's value, a pose's weight or a Path Follow progress track.
  if (auto handled = convert_game_character_control_track(doc_, plan_, track, source, sampled)) return *handled;
  // GAME-032: the root's Active Skin keys become the Action's Active Skin track.
  if (auto handled = convert_game_character_skin_track(doc_, plan_, track, source, action)) return *handled;
  // GAME-035: Draw Order keys of a Group, Bone or part.
  if (std::string refused; convert_game_character_draw_order_track(doc_, plan_, track, source, refused)) return refused;
  const auto owner_name = in_quotes(doc_.name_of(track.owner));
  // GAME-033: Show Drawing keys on a Drawing Layer.
  if (auto refused = game_character_drawing_track_problem(doc_, plan_, track); !refused.empty()) return refused;
  // DRAWKEYS: Show Drawing keys merge into the layer's sequence track (convert_game_character_exposures).
  if (game_character_show_drawing_track(plan_, track)) return {};
  // GAME-040: keys of a tag the export bakes are part of what the bake samples.
  if (game_character_baked_tag_track(doc_, track)) return {};
  // GAME-040: keys of a constraint tag the user left out leave with it.
  if (const auto tag = core::constraint_tag_of_address(track.property); tag && excluded_.contains(tag->text())) return {};
  const auto found = node_index_.find(track.owner.text());
  if (found == node_index_.end()) {
    if (excluded_.contains(track.owner.text()) || !doc_.contains_node(track.owner)) return {};
    if (auto field = game_character_keyed_owner_problem(doc_, track.owner); !field.empty()) return field;  // GAME-040
    // An assigned Action may also key objects outside the character.
    if (!subtree_.contains(track.owner.text()))
      return owner_name + " is keyed in this Action but is not part of this Game Character. Remove its keys from "
             "the Action, or exclude the Action.";
    return "A cutout (" + owner_name + ") is keyed. Only Bones and Groups move in a game character for now; "
           "put the cutout in a Group and key the Group.";
  }
  const auto& node = plan_.nodes[found->second];
  // GAME-020: a keyed constraint Strength becomes a constraint track.
  const auto constraint = game_character_constraint_track(plan_, track.property);
  const auto channel =
      constraint ? std::string_view("strength") : channel_of(track.property, node.kind == GameCharacterNodeKind::bone);
  if (channel.empty() || track.value_type != core::AnimationValueType::number || track.keys.empty())
    return in_quotes(track.property) + " is keyed on " + owner_name +
           ". This channel cannot be exported yet; remove its keys or exclude the Action.";
  // Position keys move by the parent's pivot like the rest position; the root's by its rest position.
  if (!node.keys_exact && !constraint)  // GAME-020: a Strength track does not move the node
    return owner_name + " has a rotation or scale offset from re-parenting, so its keys would play differently in "
           "a game. Reset its transform offset, or exclude the Action.";
  double offset = 0;
  if (channel == "translate_x" || channel == "translate_y") {
    const bool x = channel == "translate_x";
    const double moved = x ? node.key_offset.x : node.key_offset.y;
    if (node.parent) offset = (x ? plan_.nodes[*node.parent].origin.x : plan_.nodes[*node.parent].origin.y) - moved;
    else if (const auto* t = doc_.transform_of(track.owner)) offset = (x ? t->position.x : t->position.y);
  }
  const double start = source.range_start;
  GameCharacterTrack converted{found->second, std::string(channel), {}, constraint};  // GAME-020: constraint
  auto keys = track.keys;
  std::ranges::sort(keys, {}, &core::AnimationKey::frame);
  for (std::size_t i = 0; i < keys.size(); ++i) {
    const auto& key = keys[i];
    const auto value = number_at(track, key.frame);
    if (!value) return in_quotes(track.property) + " on " + owner_name + " has a key that is not a number.";
    GameCharacterKey out{key.frame - start, *value - offset, GameCharacterInterpolation::linear};
    if (key.interpolation == core::AnimationInterpolation::step) out.interpolation = GameCharacterInterpolation::step;
    if (key.interpolation == core::AnimationInterpolation::spline && i + 1 < keys.size()) {
      // Ends of a cubic segment: the track's slopes there, at the keys' tangent weights. One-sided
      // differences with Richardson extrapolation (2·D(h/2) − D(h)): error of order h², far below
      // the conformance tolerance (GAME-007); a plain difference left about 5e-5 of the change.
      const double span = keys[i + 1].frame - key.frame;
      const double h = span * 1e-4;
      const auto next = number_at(track, keys[i + 1].frame);
      const auto after = number_at(track, key.frame + h);
      const auto after_half = number_at(track, key.frame + h / 2);
      const auto before = number_at(track, keys[i + 1].frame - h);
      const auto before_half = number_at(track, keys[i + 1].frame - h / 2);
      if (next && after && after_half && before && before_half && span > 0) {
        const double w_out = key.tangents.outgoing_weight;
        const double w_in = keys[i + 1].tangents.incoming_weight;
        const double slope_out = 2 * (*after_half - *value) / (h / 2) - (*after - *value) / h;
        const double slope_in = 2 * (*next - *before_half) / (h / 2) - (*next - *before) / h;
        out.interpolation = GameCharacterInterpolation::bezier;
        out.cx1 = std::clamp(w_out, 0.0, 1.0);
        out.cy1 = out.value + slope_out * w_out * span;
        out.cx2 = std::clamp(1 - w_in, 0.0, 1.0);
        out.cy2 = (*next - offset) - slope_in * w_in * span;
      }
    }
    converted.keys.push_back(out);
  }
  // Check the converted keys against Vecto's own sampling over the Action and at quarter
  // frames; anything the runtime would play differently is sampled every frame instead.
  double span_low = converted.keys.front().value, span_high = span_low;
  for (const auto& key : converted.keys) {
    span_low = std::min(span_low, key.value);
    span_high = std::max(span_high, key.value);
  }
  const double tolerance = 1e-4 * std::max(1.0, span_high - span_low);
  // The format keeps keys inside [0, duration] and scales a Bezier interval to the value change
  // between its keys (runtime/spec/format.md 6.8 and 8): an interval that bends between two
  // equal values, or keys outside the Action's range, are sampled instead.
  const double end = std::max(start, source.range_end);
  bool exact = keys.front().frame >= start - 1e-9 && keys.back().frame <= end + 1e-9;
  for (std::size_t i = 0; exact && i + 1 < converted.keys.size(); ++i) {
    const auto& key = converted.keys[i];
    const double change = converted.keys[i + 1].value - key.value;
    if (key.interpolation == GameCharacterInterpolation::bezier && std::abs(change) <= 1e-12)
      exact = std::abs(key.cy1 - key.value) <= tolerance && std::abs(key.cy2 - key.value) <= tolerance;
  }
  for (double frame = start; frame <= end + 1e-9 && exact; frame += 0.25) {
    const auto expected = number_at(track, frame);
    exact = expected && std::abs(runtime_value(converted.keys, frame - start) - (*expected - offset)) <= tolerance;
  }
  if (exact) {
    for (std::size_t i = 0; i < converted.keys.size(); ++i) {
      auto& key = converted.keys[i];
      if (key.interpolation != GameCharacterInterpolation::bezier) continue;
      const double change = i + 1 < converted.keys.size() ? converted.keys[i + 1].value - key.value : 0;
      if (std::abs(change) <= 1e-12) {
        key.interpolation = GameCharacterInterpolation::linear;  // flat: a straight hold
        key.cx1 = key.cy1 = key.cx2 = key.cy2 = 0;
        continue;
      }
      key.cy1 = (key.cy1 - key.value) / change;
      key.cy2 = (key.cy2 - key.value) / change;
    }
  } else {
    sampled = true;
    converted.keys.clear();
    for (double frame = start;; frame = std::min(frame + 1, end)) {
      const auto value = number_at(track, frame);
      if (!value) return in_quotes(track.property) + " on " + owner_name + " cannot be sampled.";
      converted.keys.push_back({frame - start, *value - offset, GameCharacterInterpolation::linear});
      if (frame >= end) break;
    }
    for (double frame = start + 0.5; frame < end; frame += 1) {
      if (const auto value = number_at(track, frame)) {
        const double difference = std::abs(runtime_value(converted.keys, frame - start) - (*value - offset));
        if (difference > drift) drift_frame_ = frame - start;  // GAME-040: where it is largest
        drift = std::max(drift, difference);
      }
    }
  }
  action.tracks.push_back(std::move(converted));
  return {};
}

}  // namespace

std::string game_character_problem(const Document& document, const Uuid& root) {
  // GAME-045 (D10): a defined character is the Game Character. A defined character inside
  // another one exports on its own too; the outer export takes it as ordinary parts.
  const auto* definition = document.characters.find(root);
  if (!definition) return std::string(core::kGameExportNeedsCharacter);
  if (!core::valid_game_character(definition->game_export)) return "The Game Export settings are invalid.";
  const auto* group = document.find_group(root);
  if (!group || !core::game_character_root_kind(*group))
    return "This kind of object cannot be exported as a Game Character. Use a plain Group or a Bone.";
  if (!document.owning_artboard(root)) return "The Game Character must be on an artboard.";
  return {};
}

GameCharacterPlan plan_game_character(const Document& document, const Uuid& root,
                                      const std::set<std::string>& excluded,
                                      std::span<const core::AnimationSource> baked) {  // GAME-040
  auto plan = Planner(document, root, excluded, baked).run();
  plan_game_character_shared_atlas(document, plan);  // GAME-044: Shared Atlas partners
  return plan;
}

}  // namespace vecto::application

#include "vecto/core/animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "rig_rebind.hpp"
#include "rig_weight_capture.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool inside(const Document& doc, const Uuid& id, std::span<const Uuid> ancestors) {
  for (auto node = doc.parent_of(id); node; node = doc.parent_of(*node))
    if (std::ranges::find(ancestors, *node) != ancestors.end()) return true;
  return false;
}

// Bind frames of `route` in the space of `space`: an existing binding, or the artwork a
// new binding (identity local transform) goes under.
std::vector<RigBindingBone> capture_under(const Document& shown, const Uuid& space, std::span<const Uuid> route,
                                          RigBindingMethod method, std::string& problem) {
  const auto world = shown.world_matrix(space);
  const auto to_space = world ? inverse(*world) : std::nullopt;
  if (!to_space) { problem = "The artwork has a singular transform"; return {}; }
  const auto pose = pose_rig_binding_route(shown, route, *to_space, method);
  if (!pose.problem.empty()) { problem = pose.problem; return {}; }
  auto frames = capture_rig_binding(pose, route, method);
  if (frames.empty()) problem = "Bound Bones need non-zero length";
  return frames;
}

std::vector<Uuid> route_of(const BendIntent& binding) {
  std::vector<Uuid> route;
  for (const auto& bone : binding.rig_binding.route) route.push_back(bone.bone);
  return route;
}

// Rig Bindings directly under `id`.
std::vector<Uuid> bindings_under(const Document& doc, const Uuid& id) {
  std::vector<Uuid> result;
  if (const auto* children = doc.children_of(id))
    for (const auto& child : *children)
      if (const auto* bend = doc.find_bend(child); bend && bend->kind == DeformerKind::rig_binding) result.push_back(child);
  return result;
}
// Selected Rig Bindings, or the bindings directly under selected artwork.
std::vector<Uuid> selected_bindings(const Document& doc, std::span<const Uuid> selection) {
  std::vector<Uuid> bindings;
  for (const auto& id : selection) {
    if (const auto* bend = doc.find_bend(id); bend && bend->kind == DeformerKind::rig_binding) bindings.push_back(id);
    else for (const auto& child : bindings_under(doc, id)) bindings.push_back(child);
  }
  return bindings;
}

// Weights reordered to follow `order`, a permutation of the binding's Bones.
std::shared_ptr<const RigBindingWeights> reorder(const RigBindingWeights& weights, std::span<const std::size_t> order) {
  std::vector<RigPartWeights> parts;
  for (const auto& part : weights.parts) {
    RigPartWeights next{part.part, {}, part.mush, part.coverage};
    for (const auto index : order) next.bones.push_back(part.bones[index]);
    parts.push_back(std::move(next));
  }
  return make_rig_binding_weights(std::move(parts));
}
}  // namespace

void EvaluationCommands::set_rest_bindings(std::vector<Uuid> bindings) {
  auto& evaluation = editor_.evaluation_;
  if (evaluation.evaluator().rest_bindings() == bindings) return;
  const auto warning = evaluation.evaluation_warning;
  evaluation.run([&](RectangleEvaluator& evaluator) {
    evaluator.set_rest_bindings(std::move(bindings));
    return warning;
  });
  editor_.evaluate();
}

ActionResult DrawingLayerCommands::bind_to_bones(std::optional<RigBindingMethod> chosen, bool hierarchy) {
  if (editor_.session_.transaction) return failure("Finish the active edit before binding");
  const auto& doc = editor_.session_.document;
  const auto& selection = editor_.session_.selection.ordered;
  std::vector<Uuid> bones, artwork;
  for (const auto& id : selection) (bone_of(doc, id) ? bones : artwork).push_back(id);
  if (bones.empty() || artwork.empty())
    return failure(hierarchy ? "Select artwork and the top Bone of the hierarchy it should follow"
                             : "Select artwork and the Bones it should follow");
  if (hierarchy) {
    const auto below = [&](auto&& self, const Uuid& id) -> void {
      if (const auto* children = doc.children_of(id))
        for (const auto& child : *children) {
          if (bone_of(doc, child) && std::ranges::find(bones, child) == bones.end()) bones.push_back(child);
          self(self, child);
        }
    };
    for (const auto& bone : std::vector<Uuid>(bones)) below(below, bone);
  }
  // A route follows its centerline; other Bones (branches, gaps) blend by weight.
  auto route = rig_binding_route_of(doc, bones);
  auto method = RigBindingMethod::curve_follow;
  if (chosen == RigBindingMethod::curve_follow && route.empty())
    return failure("Curve Follow needs Bones that form one parent-to-child route");
  if (route.empty() || (chosen && *chosen != RigBindingMethod::curve_follow)) {
    method = chosen.value_or(RigBindingMethod::weighted);
    for (const auto& id : bones)
      if (std::ranges::find(route, id) == route.end()) route.push_back(id);
  }
  if (const auto problem = rig_binding_bones_problem(doc, route, method); !problem.empty()) return failure(problem);
  const auto& shown = editor_.session.evaluated_document();
  auto candidate = doc;
  std::vector<Uuid> created;
  for (const auto& art : artwork) {
    if (inside(doc, art, route))
      return failure("Artwork inside a Bone already follows it rigidly; move it out of the Bones to bind it");
    if (!bindings_under(doc, art).empty()) return failure("The artwork is already bound; use Rebind");
    const auto* board = doc.owning_artboard(art);
    if (!board || std::ranges::any_of(route, [&](const Uuid& bone) { return doc.owning_artboard(bone) != board; }))
      return failure("The artwork and its Bones must share an artboard");
    std::string problem;
    auto frames = capture_under(shown, art, route, method, problem);
    if (frames.empty()) return failure(problem);
    std::shared_ptr<const RigBindingWeights> weights;
    if (method == RigBindingMethod::weighted) {
      auto captured = capture_rig_weights(doc, editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), art, frames);
      if (!captured.weights) return failure(captured.problem);
      weights = std::move(captured.weights);
    }
    std::shared_ptr<const RigBindingCage> cage;
    if (method == RigBindingMethod::mesh) {
      auto captured = capture_rig_cage(doc, editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), art);
      if (!captured.cage) return failure(captured.problem);
      cage = std::move(captured.cage);
    }
    const auto* children = doc.children_of(art);
    const auto binding = candidate.create_deformer(
        DeformerKind::rig_binding, {board->id, art, children ? children->size() : 0}, {}, {320, 240});
    if (binding.text().empty()) return failure("This object cannot hold a Rig Binding");
    auto value = *candidate.find_bend(binding);
    value.rig_binding.method = method;
    value.rig_binding.route = std::move(frames);
    value.rig_binding.weights = std::move(weights);
    value.rig_binding.cage = std::move(cage);
    if (!candidate.replace_bend(binding, std::move(value))) return failure("The binding could not be captured");
    created.push_back(binding);
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {created, created.front(), created.front()};
  editor_.evaluate();
  editor_.push_history("Bind to Bones", before);
  return {true, {}};
}

std::vector<Uuid> selected_rig_bindings(const Document& doc, const std::vector<Uuid>& selection) {
  return selected_bindings(doc, selection);
}

std::string recapture_rig_bindings(Document& candidate, const Document& shown, const RectangleEvaluator& live,
                                   double current_frame, const std::vector<Uuid>& bindings) {
  for (const auto& id : bindings) {
    auto value = *candidate.find_bend(id);
    const auto parent = candidate.parent_of(id);
    const auto route = route_of(value);
    if (!parent) return "A Rig Binding needs bound artwork as its parent";
    std::string problem;
    auto frames = capture_under(shown, id, route, value.rig_binding.method, problem);
    if (frames.empty()) return problem;
    // Each Bone keeps its authored influence (and its keys, which name the Bone).
    for (auto& frame : frames)
      if (const auto kept = std::ranges::find(value.rig_binding.route, frame.bone, &RigBindingBone::bone);
          kept != value.rig_binding.route.end())
        frame.influence = kept->influence;
    if (value.rig_binding.method == RigBindingMethod::weighted) {
      // Painted weights and mush masks stay, over the newly captured coverage;
      // parts added since are weighted automatically.
      auto captured = capture_rig_weights(candidate, live, current_frame, *parent, frames, id);
      if (!captured.weights) return captured.problem;
      const auto& kept = value.rig_binding.weights;
      if (kept && valid_rig_binding_weights(*kept, frames.size())) {
        auto merged = kept;
        for (const auto& part : captured.weights->parts) {
          auto next = part;
          if (const auto* painted = kept->part(part.part)) {
            next.bones = painted->bones;
            next.mush = painted->mush;
          }
          merged = replace_rig_part_weights(*merged, std::move(next));
        }
        value.rig_binding.weights = std::move(merged);
      } else {
        value.rig_binding.weights = std::move(captured.weights);
      }
    }
    if (value.rig_binding.method == RigBindingMethod::mesh) {
      auto captured = capture_rig_cage(candidate, live, current_frame, *parent, id);
      if (!captured.cage) return captured.problem;
      value.rig_binding.cage = std::move(captured.cage);
    }
    value.rig_binding.route = std::move(frames);
    if (!candidate.replace_bend(id, std::move(value))) return "The binding could not be captured";
  }
  return {};
}

ActionResult DrawingLayerCommands::rebind_rig() {
  if (editor_.session_.transaction) return failure("Finish the active edit before rebinding");
  const auto& doc = editor_.session_.document;
  const auto bindings = selected_bindings(doc, editor_.session_.selection.ordered);
  if (bindings.empty()) return failure("Select a Rig Binding or bound artwork");
  auto candidate = doc;
  if (auto problem = recapture_rig_bindings(candidate, editor_.session.evaluated_document(), editor_.evaluation_.evaluator(),
                                            editor_.timeline.current_frame(),
                                            bindings);
      !problem.empty())
    return failure(std::move(problem));
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Rebind", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::set_rig_binding_method(RigBindingMethod method) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing the binding method");
  const auto& doc = editor_.session_.document;
  const auto bindings = selected_bindings(doc, editor_.session_.selection.ordered);
  if (bindings.empty()) return failure("Select a Rig Binding or bound artwork");
  auto candidate = doc;
  bool changed = false;
  for (const auto& id : bindings) {
    auto value = *doc.find_bend(id);
    auto& rig = value.rig_binding;
    if (rig.method == method) continue;
    const auto parent = doc.parent_of(id);
    if (!parent) return failure("A Rig Binding needs bound artwork as its parent");
    if (method == RigBindingMethod::curve_follow) {
      // Curve Follow orders the same bind frames root to tip.
      const auto bones = route_of(value);
      const auto ordered = rig_binding_route_of(doc, bones);
      if (ordered.size() != bones.size())
        return failure("Curve Follow needs Bones that form one parent-to-child route");
      std::vector<std::size_t> order;
      for (const auto& bone : ordered) order.push_back(std::size_t(std::ranges::find(bones, bone) - bones.begin()));
      std::vector<RigBindingBone> frames;
      for (const auto index : order) frames.push_back(rig.route[index]);
      if (rig.weights) rig.weights = reorder(*rig.weights, order);
      rig.route = std::move(frames);
    } else if (method == RigBindingMethod::weighted &&
               (!rig.weights || !valid_rig_binding_weights(*rig.weights, rig.route.size()))) {
      auto captured = capture_rig_weights(doc, editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), *parent, rig.route, id);
      if (!captured.weights) return failure(captured.problem);
      rig.weights = std::move(captured.weights);
    } else if (method == RigBindingMethod::mesh && !rig.cage) {
      // Mesh meshes the artwork as it stands now; Rebind captures it again.
      auto captured = capture_rig_cage(doc, editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), *parent, id);
      if (!captured.cage) return failure(captured.problem);
      rig.cage = std::move(captured.cage);
    }
    rig.method = method;
    if (!candidate.replace_bend(id, std::move(value))) return failure("The binding method could not be changed");
    changed = true;
  }
  if (!changed) return {true, {}};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Rig Binding Method", before);
  return {true, {}};
}

std::string set_rig_binding_bones_on(Document& candidate, const Document& shown, const RectangleEvaluator& live,
                                     double current_frame, const Uuid& binding, std::vector<Uuid> bones) {
  const auto* bend = candidate.find_bend(binding);
  const auto parent = candidate.parent_of(binding);
  if (!bend || bend->kind != DeformerKind::rig_binding || !parent) return "Select a Rig Binding";
  std::vector<Uuid> unique;
  for (const auto& bone : bones)
    if (bone_of(candidate, bone) && std::ranges::find(unique, bone) == unique.end()) unique.push_back(bone);
  if (unique.empty()) return "A binding needs at least one Bone; delete the binding to unbind the artwork";
  auto value = *bend;
  auto& rig = value.rig_binding;
  auto route = unique;
  if (rig.method == RigBindingMethod::curve_follow) {
    route = rig_binding_route_of(candidate, unique);
    if (route.size() != unique.size()) return "Curve Follow needs Bones that form one parent-to-child route";
  }
  if (const auto problem = rig_binding_bones_problem(candidate, route, rig.method); !problem.empty()) return problem;
  if (inside(candidate, *parent, route))
    return "Artwork inside a Bone already follows it rigidly; move it out of the Bones to bind it";
  std::string problem;
  auto frames = capture_under(shown, binding, route, rig.method, problem);
  if (frames.empty()) return problem;
  for (auto& frame : frames)
    if (const auto kept = std::ranges::find(rig.route, frame.bone, &RigBindingBone::bone); kept != rig.route.end())
      frame.influence = kept->influence;
  if (rig.method == RigBindingMethod::weighted) {
    auto captured = capture_rig_weights(candidate, live, current_frame, *parent, frames, binding);
    if (!captured.weights) return captured.problem;
    rig.weights = std::move(captured.weights);
  } else {
    // Weights kept from Weighted belong to the old Bones; Weighted computes new ones.
    rig.weights.reset();
  }
  // A removed Bone's influence keys go with it.
  for (const auto& old : rig.route)
    if (std::ranges::find(frames, old.bone, &RigBindingBone::bone) == frames.end())
      if (const auto* track = candidate.find_container_animation_track(binding, rig_binding_bone_influence_property(old.bone)))
        (void)candidate.delete_animation_track(track->id);
  rig.route = std::move(frames);
  if (!candidate.replace_bend(binding, std::move(value))) return "The binding's Bones could not be changed";
  return {};
}

ActionResult DrawingLayerCommands::set_rig_binding_bones(const Uuid& binding, std::vector<Uuid> bones) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing the binding's Bones");
  auto candidate = editor_.session_.document;
  if (auto problem = set_rig_binding_bones_on(candidate, editor_.session.evaluated_document(), editor_.evaluation_.evaluator(),
                                              editor_.timeline.current_frame(), binding, std::move(bones));
      !problem.empty())
    return failure(std::move(problem));
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Binding Bones", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::set_rig_bone_influence(const std::vector<std::pair<Uuid, Uuid>>& binding_bones,
                                                          double value) {
  if (binding_bones.empty()) return failure("Select a Bone of a Weighted Rig Binding");
  if (!std::isfinite(value)) return failure("Invalid Bone influence");
  value = std::clamp(value, 0.0, 1.0);
  const auto& doc = editor_.session_.document;
  auto candidate = doc;
  for (const auto& [binding, bone] : binding_bones) {
    const AnimationPropertyAddress address{binding, rig_binding_bone_influence_property(bone)};
    if (!animatable_property_type(candidate, address.owner, address.property))
      return failure("The Bone no longer drives that binding");
    if (!animation_component_editable(candidate, address)) return failure("The binding is locked");
    const auto* track = candidate.find_container_animation_track(address.owner, address.property);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(address.owner, address.property, editor_.timeline_.current_frame, value,
                                          editor_.timeline_.default_interpolation))
        return failure("Cannot key the Bone influence");
      continue;
    }
    auto bend = *candidate.find_bend(binding);
    std::ranges::find(bend.rig_binding.route, bone, &RigBindingBone::bone)->influence = value;
    if (!candidate.replace_bend(binding, std::move(bend))) return failure("Invalid Bone influence");
  }
  if (candidate == doc) return {true, {}};
  auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional{editor_.snapshot()};
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (before) editor_.push_history("Set Bone Influence", std::move(*before));
  return {true, {}};
}
}  // namespace vecto::core

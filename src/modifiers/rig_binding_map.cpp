#include "rig_binding_map.hpp"

#include "rig_delta_mush.hpp"
#include "rig_mesh_binding.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace vecto::core {
namespace {
constexpr double kEpsilon = 1e-9;

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
Point mul(Point a, double s) noexcept { return {a.x * s, a.y * s}; }
double dot(Point a, Point b) noexcept { return a.x * b.x + a.y * b.y; }
double length(Point a) noexcept { return std::hypot(a.x, a.y); }

// Nearest Bone ancestor of `id`, through ordinary Groups.
std::optional<Uuid> parent_bone(const Document& doc, const Uuid& id) {
  for (auto node = doc.parent_of(id); node; node = doc.parent_of(*node))
    if (bone_of(doc, *node)) return node;
  return std::nullopt;
}

void mix(std::uint64_t& value, double part) noexcept {
  value ^= std::bit_cast<std::uint64_t>(part);
  value *= 1099511628211ULL;
}

// The Bone's local +Y axis at bind in the binding space.
Point rest_across(const RigBindingBone& rest) noexcept {
  if (rest.across.x != 0 || rest.across.y != 0) return rest.across;
  return {-std::sin(rest.angle), std::cos(rest.angle)};
}

double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }

// Rotate and move with a Bone, stretch along its axis and apply its width response
// across it: R(phi) * diag(lambda, width) * R(-rest.angle).
AffineTransform turned_map(const RigBindingBone& rest, Point pivot, Point axis, double lambda,
                           double width) noexcept {
  const double phi = std::atan2(axis.y, axis.x);
  const double cr = std::cos(rest.angle), sr = std::sin(rest.angle), cp = std::cos(phi), sp = std::sin(phi);
  const double a = cp * lambda * cr + sp * width * sr, c = cp * lambda * sr - sp * width * cr;
  const double b = sp * lambda * cr - cp * width * sr, d = sp * lambda * sr + cp * width * cr;
  return {a, b, c, d, pivot.x - (a * rest.origin.x + c * rest.origin.y), pivot.y - (b * rest.origin.x + d * rest.origin.y)};
}

// The width across a Bone at the pose against its width at Bind, as the game skins it (the
// carried frame at the pose times the inverse of the one at Bind): the response to the posed
// stretch over the response to the stretch at Bind. `posed` is the posed length factor (0:
// unknown) and `since_bind` the stretch since Bind. A Bone bound unstretched keeps the plain
// response to the stretch since Bind: the same value and bits as before.
double width_since_bind(const BoneIntent& bone, double posed, double since_bind) noexcept {
  constexpr double kSame = 1e-12;
  if (!(posed > 0) || !(since_bind > 0)) return bone_width_response(bone, since_bind);
  const double at_bind = posed / since_bind;
  if (std::abs(at_bind - 1) <= kSame) return bone_width_response(bone, since_bind);
  return bone_width_response(bone, posed) / bone_width_response(bone, at_bind);
}

// Rest frame to posed frame of route Bone `i`: the frame its own children move
// with (the joint frame, Scale included, stretched along the axis and given the
// width response across it), at the pose against the same frame at bind.
std::optional<AffineTransform> bone_map(const RigBindingBone& rest, const RigBindingRoutePose& pose,
                                        std::size_t i) noexcept {
  constexpr double kSame = 1e-12;
  const Point pivot = pose.joints[i];
  const Point axis = sub(pose.tips[i], pivot);
  const AffineTransform& frame = pose.frames[i];
  const BoneIntent& bone = *pose.bones[i];
  const Point across{frame.c, frame.d};
  const Point rest_axis = mul(Point{std::cos(rest.angle), std::sin(rest.angle)}, rest.length);
  const Point rest_side = rest_across(rest);
  // The joint frame's scale along the axis and across it, against its rest scale.
  const double rest_scale = length(rest_side);
  const double axis_length = length(axis), across_length = length(across);
  if (!(rest_scale > kEpsilon) || !(axis_length > kEpsilon) || !(across_length > kEpsilon)) return std::nullopt;
  const double along = std::hypot(frame.a, frame.b) / rest_scale, side = across_length / rest_scale;
  const double lambda = axis_length / rest.length;
  const double posed = i < pose.stretches.size() ? pose.stretches[i] : 0;
  // The width responds to the stretch since Bind; Scale is not stretch.
  const double width = width_since_bind(bone, posed, lambda / along);
  const double skew = dot(axis, across) / (axis_length * across_length);
  const bool same_side = (cross(axis, across) > 0) == (cross(rest_axis, rest_side) > 0);
  // Scale and side unchanged since Bind: the frame only turns and stretches.
  if (std::abs(along - 1) <= kSame && std::abs(side - 1) <= kSame && std::abs(skew) <= kSame && same_side)
    return turned_map(rest, pivot, axis, lambda, width_since_bind(bone, posed, lambda));
  // [axis, across * width] * inverse([rest_axis, rest_side])
  const Point u = axis, v = mul(across, width), ru = rest_axis, rv = rest_side;
  const double det = ru.x * rv.y - rv.x * ru.y;
  if (!(std::abs(det) > kEpsilon)) return std::nullopt;
  const double ia = rv.y / det, ib = -ru.y / det, ic = -rv.x / det, id = ru.x / det;
  const double a = u.x * ia + v.x * ib, b = u.y * ia + v.y * ib;
  const double c = u.x * ic + v.x * id, d = u.y * ic + v.y * id;
  return AffineTransform{a, b, c, d, pivot.x - (a * rest.origin.x + c * rest.origin.y),
                         pivot.y - (b * rest.origin.x + d * rest.origin.y)};
}

// Linear blend skinning; `total` receives the weight that moves the point.
Point skin_weighted(Point p, const RigBindingPlan& plan, const RigPartWeights& part, double& total) noexcept {
  total = 0;
  std::array<double, kMaximumRigBindingBones> buffer{};
  const std::span<double> weights{buffer.data(), plan.bone_maps.size()};
  if (!sample_rig_part_weights(*plan.weights, part, p, weights)) return p;
  // The share below a total of 1 holds the point still.
  Point out{};
  for (std::size_t b = 0; b < weights.size(); ++b)
    if (weights[b] > 0) {
      out = add(out, mul(transform_point(plan.bone_maps[b], p), weights[b]));
      total += weights[b];
    }
  out = add(out, mul(p, std::max(0.0, 1 - total)));
  return {p.x + (out.x - p.x) * plan.influence, p.y + (out.y - p.y) * plan.influence};
}

Point map_weighted(Point p, const RigBindingPlan& plan, const RigPartWeights* part) noexcept {
  if (!part || !plan.weights) return p;
  double total = 0;
  Point out = skin_weighted(p, plan, *part, total);
  // Delta Mush corrects the skinned point; the share held at rest stays held.
  const auto index = std::size_t(part - plan.weights->parts.data());
  if (total > 0 && index < plan.mush.size() && plan.mush[index])
    out = add(out, mul(plan.mush[index]->sample(p), plan.mush_amount * sample_rig_mush_mask(*part, p) * std::min(total, 1.0)));
  return out;
}
}  // namespace

const RigPartWeights* RigBindingPlan::part(const Uuid& owner) const noexcept {
  return method == RigBindingMethod::weighted && weights ? weights->part(owner) : nullptr;
}

const PuppetPart* rig_mesh_part(const RigBindingPlan& plan, const Uuid& owner) noexcept {
  return plan.method == RigBindingMethod::mesh && plan.mesh ? plan.mesh->part_for(owner) : nullptr;
}

std::string rig_binding_bones_problem(const Document& doc, std::span<const Uuid> bones, RigBindingMethod method) {
  if (method == RigBindingMethod::curve_follow) return rig_binding_route_problem(doc, bones);
  if (bones.empty()) return "Bind needs at least one Bone";
  if (bones.size() > kMaximumRigBindingBones) return "A binding follows at most 64 Bones";
  std::unordered_set<std::string_view> seen;
  for (const auto& id : bones) {
    if (!bone_of(doc, id)) return "A bound Bone is missing; Rebind the artwork";
    if (!seen.insert(id.text()).second) return "A binding lists a Bone twice";
  }
  return {};
}

std::string rig_binding_route_problem(const Document& doc, std::span<const Uuid> route) {
  if (route.empty()) return "Bind needs at least one Bone";
  if (route.size() > kMaximumRigBindingBones) return "A binding follows at most 64 Bones";
  for (std::size_t i = 0; i < route.size(); ++i) {
    if (!bone_of(doc, route[i])) return "A bound Bone is missing; Rebind the artwork";
    if (i > 0 && parent_bone(doc, route[i]) != route[i - 1]) return "Bound Bones must form one parent-to-child route";
  }
  return {};
}

std::vector<Uuid> rig_binding_route_of(const Document& doc, std::span<const Uuid> bones) {
  std::vector<Uuid> selected;
  for (const auto& id : bones)
    if (bone_of(doc, id) && std::ranges::find(selected, id) == selected.end()) selected.push_back(id);
  // One IK or Spring Chain root binds its whole chain.
  if (selected.size() == 1)
    if (const auto* stack = doc.object_constraints.find(selected.front()))
      for (const auto& tag : stack->tags)
        if (constraint_kind_is_chain(tag.kind))
          if (auto chain = constraint_chain_bones(doc, selected.front(), tag); !chain.empty()) return chain;
  if (selected.empty()) return {};
  std::unordered_set<std::string_view> members;
  for (const auto& id : selected) members.insert(id.text());
  // The single route start has no selected parent Bone; each step has one child.
  std::vector<Uuid> route;
  for (const auto& id : selected) {
    const auto parent = parent_bone(doc, id);
    if (!parent || !members.contains(parent->text())) {
      if (!route.empty()) return {};
      route.push_back(id);
    }
  }
  while (route.size() < selected.size()) {
    const Uuid* next = nullptr;
    for (const auto& id : selected)
      if (parent_bone(doc, id) == route.back()) {
        if (next) return {};
        next = &id;
      }
    if (!next) return {};
    route.push_back(*next);
  }
  return route;
}

RigBindingRoutePose pose_rig_binding_route(const Document& sampled, std::span<const Uuid> route,
                                           AffineTransform world_to_space, RigBindingMethod method) {
  RigBindingRoutePose pose;
  pose.problem = rig_binding_bones_problem(sampled, route, method);
  if (!pose.problem.empty()) return pose;
  for (std::size_t i = 0; i < route.size(); ++i) {
    const auto* bone = bone_of(sampled, route[i]);
    const auto world = sampled.world_matrix(route[i]);
    if (!world) { pose.problem = "A bound Bone has no artboard space"; return pose; }
    const auto relative = compose(world_to_space, *world);
    pose.joints.push_back(transform_point(relative, {}));
    pose.frames.push_back(relative);
    pose.sharpness.push_back(bone->joint_sharpness);
    pose.bias.push_back(bone->joint_bias);
    pose.bones.push_back(bone);
    const double lambda = sampled.rig_stretch(route[i]).value_or(bone->stretch);
    pose.tips.push_back(transform_point(relative, {bone->length * lambda, 0}));
    pose.stretches.push_back(lambda);
  }
  if (method == RigBindingMethod::curve_follow) pose.joints.push_back(pose.tips.back());
  return pose;
}

std::vector<Uuid> rig_bindings_over(const Document& doc, const Uuid& node) {
  std::vector<Uuid> result;
  for (std::optional<Uuid> at = node; at; at = doc.parent_of(*at))
    if (const auto* children = doc.children_of(*at))
      for (const auto& child : *children)
        if (const auto* bend = doc.find_bend(child);
            bend && bend->kind == DeformerKind::rig_binding && bend->enabled)
          result.push_back(child);
  return result;
}

std::optional<Point> rig_binding_rest_point(const Document& sampled, const Uuid& node, Point world) {
  const auto bindings = rig_bindings_over(sampled, node);
  for (auto binding = bindings.rbegin(); binding != bindings.rend(); ++binding) {
    const auto* bend = sampled.find_bend(*binding);
    const auto matrix = sampled.world_matrix(*binding);
    const auto inverse_matrix = matrix ? inverse(*matrix) : std::nullopt;
    if (!bend || !inverse_matrix) return std::nullopt;
    std::vector<Uuid> route;
    for (const auto& bone : bend->rig_binding.route) route.push_back(bone.bone);
    std::string problem;
    const auto method = bend->rig_binding.method;
    const auto plan = prepare_rig_binding(bend->rig_binding, pose_rig_binding_route(sampled, route, *inverse_matrix, method),
                                          problem);
    if (!plan) continue;  // an unevaluable binding passes its input through
    const Point target = transform_point(*inverse_matrix, world);
    const PuppetPart* mesh_part = nullptr;
    // Weighted: the node's part (or its nearest bound ancestor's). Newton starts
    // from the Bone whose inverse lands where that Bone weighs most, nearest its
    // rest Bone on ties: the weights extend past the artwork, where several rest
    // points can reach the same posed point.
    const RigPartWeights* part = nullptr;
    Point q = target;
    if (method == RigBindingMethod::weighted) {
      for (std::optional<Uuid> at = node; at && !part && *at != *binding; at = sampled.parent_of(*at)) part = plan->part(*at);
      if (!part) continue;
      std::array<double, kMaximumRigBindingBones> buffer{};
      const std::span<double> weights{buffer.data(), plan->bone_maps.size()};
      double best = 0, best_distance = std::numeric_limits<double>::infinity();
      for (std::size_t b = 0; b < plan->bone_maps.size(); ++b) {
        const auto back = inverse(plan->bone_maps[b]);
        if (!back) continue;
        const Point candidate = transform_point(*back, target);
        if (!sample_rig_part_weights(*plan->weights, *part, candidate, weights)) continue;
        const auto& rest = bend->rig_binding.route[b];
        const Point axis{std::cos(rest.angle), std::sin(rest.angle)};
        const Point d = sub(candidate, rest.origin);
        const double along = std::clamp(dot(d, axis), 0.0, rest.length);
        const double distance = length(sub(d, mul(axis, along)));
        if (weights[b] > best + 1e-6 || (weights[b] > best - 1e-6 && distance < best_distance)) {
          best = std::max(best, weights[b]);
          best_distance = distance;
          q = candidate;
        }
      }
    } else if (method == RigBindingMethod::mesh) {
      // Mesh: the node's part (or its nearest bound ancestor's); Newton starts from
      // the mesh's own inverse where the posed point lies on it.
      for (std::optional<Uuid> at = node; at && !mesh_part && *at != *binding; at = sampled.parent_of(*at))
        mesh_part = rig_mesh_part(*plan, *at);
      if (!mesh_part) continue;
      if (mesh_part->mesh)
        if (const auto rest = puppet_rest_point(*mesh_part->mesh, mesh_part->pose, target)) q = *rest;
    } else {
      // The swapped plan (posed to rest, inverse width) inverts the rigid parts and
      // seeds Newton on the forward map, with a numeric Jacobian scaled to the
      // route; a crease or fold leaves a residual and is refused.
      auto swapped = *plan;
      std::swap(swapped.follow.rest, swapped.follow.posed);
      for (auto& width : swapped.follow.width) width = width > kEpsilon ? 1 / width : 1;
      swapped.follow.start_width = swapped.follow.end_width = swapped.follow.influence = swapped.influence = 1;
      q = map_rig_binding(target, swapped);
    }
    const double total = plan->follow.total;
    const double step = std::max(total, 1.0) * 1e-6, tolerance = std::max(total, 1.0) * 1e-5;
    bool solved = false;
    for (int iteration = 0; iteration < 24 && !solved; ++iteration) {
      const Point f = map_rig_binding(q, *plan, part, mesh_part);
      const Point r = sub(target, f);
      if (length(r) <= tolerance) { solved = true; break; }
      const Point fx = mul(sub(map_rig_binding(add(q, {step, 0}), *plan, part, mesh_part), f), 1 / step);
      const Point fy = mul(sub(map_rig_binding(add(q, {0, step}), *plan, part, mesh_part), f), 1 / step);
      const double determinant = fx.x * fy.y - fy.x * fx.y;
      if (!(std::abs(determinant) > 1e-9)) break;
      q = add(q, {(r.x * fy.y - fy.x * r.y) / determinant, (fx.x * r.y - r.x * fx.y) / determinant});
    }
    if (!solved) return std::nullopt;
    world = transform_point(*matrix, q);
  }
  return world;
}

RigBindingPose::RigBindingPose(const Document& sampled, const Uuid& node) {
  const auto world = sampled.world_matrix(node);
  const auto back = world ? inverse(*world) : std::nullopt;
  if (!back) return;
  to_world_ = *world;
  from_world_ = *back;
  // About a hundredth of a world unit.
  step_ = 0.01 / std::max(1e-9, std::sqrt(std::abs(world->a * world->d - world->b * world->c)));
  for (const auto& binding : rig_bindings_over(sampled, node)) {
    const auto* bend = sampled.find_bend(binding);
    const auto matrix = sampled.world_matrix(binding);
    const auto inverse_matrix = matrix ? inverse(*matrix) : std::nullopt;
    if (!bend || !inverse_matrix) continue;
    std::vector<Uuid> route;
    for (const auto& bone : bend->rig_binding.route) route.push_back(bone.bone);
    std::string problem;
    const auto method = bend->rig_binding.method;
    auto plan = prepare_rig_binding(bend->rig_binding, pose_rig_binding_route(sampled, route, *inverse_matrix, method),
                                    problem);
    if (!plan) continue;
    // Weighted and Mesh: the node's part (or its nearest bound ancestor's); others stay put.
    const RigPartWeights* part = nullptr;
    const PuppetPart* mesh_part = nullptr;
    if (method == RigBindingMethod::weighted) {
      for (std::optional<Uuid> at = node; at && !part && *at != binding; at = sampled.parent_of(*at)) part = plan->part(*at);
      if (!part) continue;
    } else if (method == RigBindingMethod::mesh) {
      for (std::optional<Uuid> at = node; at && !mesh_part && *at != binding; at = sampled.parent_of(*at))
        mesh_part = rig_mesh_part(*plan, *at);
      if (!mesh_part) continue;
    }
    steps_.push_back({*inverse_matrix, *matrix, std::move(plan), part, mesh_part});
  }
}

Point RigBindingPose::map(Point local) const noexcept {
  Point world = transform_point(to_world_, local);
  for (const auto& step : steps_)
    world = transform_point(step.from_space,
                            map_rig_binding(transform_point(step.to_space, world), *step.plan, step.part, step.mesh_part));
  return transform_point(from_world_, world);
}

AffineTransform RigBindingPose::linear_at(Point local) const noexcept {
  const Point at = map(local);
  const Point dx = mul(sub(map(add(local, {step_, 0})), map(sub(local, {step_, 0}))), 0.5 / step_);
  const Point dy = mul(sub(map(add(local, {0, step_})), map(sub(local, {0, step_}))), 0.5 / step_);
  return {dx.x, dx.y, dy.x, dy.y, at.x - dx.x * local.x - dy.x * local.y, at.y - dx.y * local.x - dy.y * local.y};
}

std::vector<RigBindingBone> capture_rig_binding(const RigBindingRoutePose& pose, std::span<const Uuid> route,
                                                RigBindingMethod method) {
  std::vector<RigBindingBone> result;
  const bool follow = method == RigBindingMethod::curve_follow;
  if (!pose.problem.empty() || pose.joints.size() != route.size() + (follow ? 1 : 0) || pose.tips.size() != route.size())
    return result;
  for (std::size_t i = 0; i < route.size(); ++i) {
    const Point v = sub(follow ? pose.joints[i + 1] : pose.tips[i], pose.joints[i]);
    if (length(v) <= kEpsilon) return {};
    RigBindingBone bone{route[i], pose.joints[i], std::atan2(v.y, v.x), length(v)};
    // Weighted and Mesh: the Bone's width and side at bind; an unscaled, unmirrored
    // Bone keeps zero.
    if (!follow && i < pose.frames.size()) {
      const Point across{pose.frames[i].c, pose.frames[i].d};
      if (length(sub(across, rest_across(bone))) > kEpsilon) bone.across = across;
    }
    result.push_back(bone);
  }
  return result;
}

std::shared_ptr<const RigBindingPlan> prepare_document_rig_binding(const Document& sampled,
    const RigBindingIntent& intent, const Uuid& bound, const AffineTransform& world_to_space, std::string& problem,
    const std::function<double(Point)>& stiffness) {
  std::vector<Uuid> route;
  for (const auto& bone : intent.route) route.push_back(bone.bone);
  // Bones already carry their children: binding them too would move them twice.
  for (auto node = sampled.parent_of(bound); node; node = sampled.parent_of(*node))
    if (std::ranges::find(route, *node) != route.end()) {
      problem = "Bound artwork must sit outside its Bones; move it out of the Bone hierarchy";
      return {};
    }
  return prepare_rig_binding(intent, pose_rig_binding_route(sampled, route, world_to_space, intent.method), problem,
                             stiffness);
}

std::shared_ptr<const RigBindingPlan> prepare_rig_binding(
    const RigBindingIntent& intent, const RigBindingRoutePose& pose, std::string& problem,
    const std::function<double(Point)>& stiffness) {
  const auto n = intent.route.size();
  if (n == 0) { problem = "Rig Binding has no Bones; select artwork and Bones, then Bind"; return {}; }
  if (!pose.problem.empty()) { problem = pose.problem; return {}; }
  if (intent.method == RigBindingMethod::mesh) {
    if (!intent.cage) { problem = "The Mesh binding has no captured artwork; Rebind the artwork"; return {}; }
    if (pose.joints.size() != n || pose.tips.size() != n || pose.frames.size() != n) {
      problem = "Rig Binding Bones changed; Rebind the artwork";
      return {};
    }
    auto plan = std::make_shared<RigBindingPlan>();
    plan->method = RigBindingMethod::mesh;
    plan->influence = intent.influence;
    std::vector<double> depths;
    depths.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      const double lambda = length(sub(pose.tips[i], pose.joints[i])) / intent.route[i].length;
      const auto map = lambda > kEpsilon ? bone_map(intent.route[i], pose, i) : std::nullopt;
      if (!map) { problem = "Bound Bones need non-zero length"; return {}; }
      auto m = *map;
      // A Bone's influence eases its hold back toward rest.
      if (const double k = intent.route[i].influence; k < 1)
        m = {1 + (m.a - 1) * k, m.b * k, m.c * k, 1 + (m.d - 1) * k, m.tx * k, m.ty * k};
      plan->bone_maps.push_back(m);
      depths.push_back(pose.bones[i]->in_front);
    }
    plan->mesh = prepare_rig_mesh(intent, plan->bone_maps, depths, stiffness, problem);
    if (!plan->mesh) return {};
    std::uint64_t fingerprint = plan->mesh->fingerprint;
    mix(fingerprint, std::bit_cast<double>(intent.cage->fingerprint));
    mix(fingerprint, plan->influence);
    plan->fingerprint = fingerprint;
    return plan;
  }
  if (intent.method == RigBindingMethod::weighted) {
    if (!intent.weights) { problem = "Rig Binding has no weights; Rebind the artwork"; return {}; }
    if (pose.joints.size() != n || pose.tips.size() != n || pose.frames.size() != n) {
      problem = "Rig Binding Bones changed; Rebind the artwork";
      return {};
    }
    auto plan = std::make_shared<RigBindingPlan>();
    plan->method = RigBindingMethod::weighted;
    plan->weights = intent.weights;
    plan->influence = intent.influence;
    std::uint64_t fingerprint = intent.weights->fingerprint;
    for (std::size_t i = 0; i < n; ++i) {
      const double lambda = length(sub(pose.tips[i], pose.joints[i])) / intent.route[i].length;
      const auto map = lambda > kEpsilon ? bone_map(intent.route[i], pose, i) : std::nullopt;
      if (!map) { problem = "Bound Bones need non-zero length"; return {}; }
      auto m = *map;
      // The Bone's influence blends its map toward rest: the same as scaling its
      // weights and letting the share it gives up hold the point still.
      if (const double k = intent.route[i].influence; k < 1)
        m = {1 + (m.a - 1) * k, m.b * k, m.c * k, 1 + (m.d - 1) * k, m.tx * k, m.ty * k};
      plan->bone_maps.push_back(m);
      for (const double value : {m.a, m.b, m.c, m.d, m.tx, m.ty}) mix(fingerprint, value);
    }
    mix(fingerprint, plan->influence);
    if (intent.delta_mush && intent.mush_amount > 0 && plan->influence > 0) {
      plan->mush_amount = intent.mush_amount;
      mix(fingerprint, intent.mush_amount);
      mix(fingerprint, intent.mush_radius);
      const auto& parts = intent.weights->parts;
      plan->mush.resize(parts.size());
      parallel_work(parts.size(), parts.size() * 16384, [&](std::size_t k) {
        const auto* lattice = intent.weights->lattice(parts[k]);
        if (!lattice || lattice->columns < 2 || lattice->rows < 2) return;
        const Rect domain{lattice->origin.x, lattice->origin.y, (lattice->columns - 1) * lattice->cell,
                          (lattice->rows - 1) * lattice->cell};
        plan->mush[k] = build_rig_mush_field(domain, intent.mush_radius, parts[k].coverage, [&](Point rest) {
          double total = 0;
          return skin_weighted(rest, *plan, parts[k], total);
        });
      });
    }
    plan->fingerprint = fingerprint;
    return plan;
  }
  if (pose.joints.size() != n + 1) { problem = "Rig Binding route changed; Rebind the artwork"; return {}; }
  // GAME-014: the spine, joint curves and width response are the shared solver's
  // (runtime/solver, rig_curve_follow.hpp), the same functions the game runtime runs.
  std::vector<RigCurveBone> bones;
  std::vector<RigCurveJoint> joints;
  for (std::size_t i = 0; i < n; ++i) {
    const auto& bone = intent.route[i];
    bones.push_back({bone.origin, bone.angle, bone.length});
    joints.push_back({pose.sharpness[i], pose.bias[i], pose.bones[i]->preserve_area, pose.bones[i]->max_width_change});
  }
  auto plan = std::make_shared<RigBindingPlan>();
  auto& follow = plan->follow;
  const auto built =
      build_rig_curve_follow(bones, pose.joints, joints, intent.start_width, intent.end_width, intent.influence, follow);
  if (built != RigCurveProblem::none) {
    problem = built == RigCurveProblem::zero_length ? "Bound Bones need non-zero length; Rebind the artwork"
                                                    : "Rig Binding route changed; Rebind the artwork";
    return {};
  }
  plan->influence = intent.influence;
  std::uint64_t fingerprint = 1469598103934665603ULL;
  for (const auto* spine : {&follow.rest, &follow.posed}) {
    for (const auto& joint : spine->joints) { mix(fingerprint, joint.x); mix(fingerprint, joint.y); }
    for (const double extent : spine->before) mix(fingerprint, extent);
    for (const double extent : spine->after) mix(fingerprint, extent);
  }
  for (const double width : follow.width) mix(fingerprint, width);
  for (const double value : {follow.start_width, follow.end_width, plan->influence}) mix(fingerprint, value);
  plan->fingerprint = fingerprint;
  return plan;
}

Point map_rig_binding(Point p, const RigBindingPlan& plan, const RigPartWeights* part,
                      const PuppetPart* mesh_part) noexcept {
  if (plan.method == RigBindingMethod::weighted) return map_weighted(p, plan, part);
  if (plan.method == RigBindingMethod::mesh) {
    if (!plan.mesh || !mesh_part) return p;
    const Point out = plan.mesh->map(p, mesh_part);
    return {p.x + (out.x - p.x) * plan.influence, p.y + (out.y - p.y) * plan.influence};
  }
  return map_rig_curve_follow(p, plan.follow);  // GAME-014
}
}  // namespace vecto::core

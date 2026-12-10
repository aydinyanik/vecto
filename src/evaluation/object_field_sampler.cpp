#include "object_field_sampler.hpp"

#include "curve_reference.hpp"
#include "effector_field_evaluator.hpp"
#include "object_motion_resolver.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

using A = ObjectFieldAttribute;
constexpr double kDegrees = 180.0 / std::numbers::pi;

double length(Point value) noexcept { return std::hypot(value.x, value.y); }
Point scale_of(const AffineTransform& m) noexcept {
  const double x = std::hypot(m.a, m.b);
  return {x, x > 1e-12 ? (m.a * m.d - m.b * m.c) / x : std::hypot(m.c, m.d)};
}
bool contains(Rect r, Point p) noexcept { return p.x >= r.x && p.y >= r.y && p.x <= r.x + r.width && p.y <= r.y + r.height; }

// Unwrapped world rotation: the matrix angle nearest the sum of authored rotations along
// the chain, so a spinning object does not jump at ±180°.
double world_rotation(const Document& document, const Uuid& id, const AffineTransform& world) {
  double sum{};
  std::optional<Uuid> cursor = id;
  for (std::size_t depth = 0; cursor && depth < 4096; ++depth, cursor = document.parent_of(*cursor))
    if (const auto* transform = document.transform_of(*cursor)) sum += transform->rotation;
  if (const auto* board = document.owning_artboard(id)) sum += board->transform.rotation;
  const double matrix = std::atan2(world.b, world.a) * kDegrees;
  return matrix + 360.0 * std::round((sum - matrix) / 360.0);
}

double stable_random(const Uuid& id) noexcept {
  std::uint64_t x = std::hash<Uuid>{}(id) + 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return double(x >> 11) * (1.0 / 9007199254740992.0);
}

double polygon_area(const std::vector<Point>& polygon) noexcept {
  double twice{};
  for (std::size_t i = 0, n = polygon.size(); i < n; ++i) {
    const auto& p = polygon[i];
    const auto& q = polygon[(i + 1) % n];
    twice += p.x * q.y - q.x * p.y;
  }
  return std::abs(twice) / 2;
}

// The sampled objects in authored order: each listed object, plus its descendants
// for Per Object; duplicates and objects without a world transform are skipped.
std::vector<Uuid> sampled_objects(const Document& document, const FieldIntent& field, bool& truncated) {
  std::vector<Uuid> result;
  std::unordered_set<Uuid> seen;
  const auto visit = [&](const auto& self, const Uuid& id, bool descend) -> void {
    if (!document.object_of(id) || !document.transform_of(id) || !seen.insert(id).second) return;
    if (result.size() >= kMaxObjectFieldObjects) { truncated = true; return; }
    result.push_back(id);
    if (!descend) return;
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child, true);
  };
  const bool descend = field.object.hierarchy == ObjectFieldHierarchy::per_object;
  for (const auto& source : field.object_sources)
    if (source != field.id) visit(visit, source, descend);
  return result;
}

}  // namespace

double object_field_signal(const ObjectFieldSettings& settings, double native) noexcept {
  if (!std::isfinite(native)) return 0.0;
  const double extent = settings.input_high - settings.input_low;
  if (std::abs(extent) < 1e-12) return native >= settings.input_low ? 1.0 : 0.0;
  return std::clamp((native - settings.input_low) / extent, 0.0, 1.0);
}

std::shared_ptr<const PreparedObjectField> PreparedObjectField::prepare(
    const EvalContext& eval, const Document& document, const FieldIntent& field,
    AffineTransform owner_to_world, AffineTransform artboard_to_world, double frame, bool snapshot) {
  auto result = std::make_shared<PreparedObjectField>();
  result->settings_ = field.object;
  result->softness_ = object_field_softness(field.object);
  result->invert_ = field.invert;
  // The GPU program maps signals linearly; a shaped remap curve keeps the CPU path.
  result->remap_identity_ = identity_field_remap(field.remap);
  result->owner_to_world_ = owner_to_world;
  result->artboard_to_world_ = artboard_to_world;
  const auto attribute = field.object.attribute;
  bool truncated{};
  const auto ids = sampled_objects(document, field, truncated);
  if (truncated) eval.warn("Object Field samples its first 256 objects");
  std::unordered_map<Uuid, double> stacking;
  if (attribute == A::stacking_order || field.object.overlap == ObjectFieldOverlap::topmost) {
    const auto order = document.visible_order();
    for (std::size_t i = 0; i < order.size(); ++i) stacking.emplace(order[i], double(i));
  }
  // The frame's published motion when this is the frame's own document; otherwise the
  // keyed motion at the explicit frame (Echo snapshots and other untimed preparations).
  const bool frame_motion = eval.motion && !snapshot;
  // Other preparations know their frame only when it was passed explicitly (snapshots)
  // or the context is timed on this document; otherwise motion is unavailable.
  const bool keyed_motion = !frame_motion && eval.authored && (snapshot || eval.sampled == &document);
  bool unavailable{};
  for (const auto& id : ids) {
    const auto world = document.world_matrix(id);
    const auto inv = world ? inverse(*world) : std::nullopt;
    if (!inv) continue;
    const auto path = evaluated_curve_reference(eval, document, id);
    if (!path || path->elements.empty()) continue;
    ObjectFieldObject object;
    object.id = id;
    object.outline = field_reference::build_reference(*path, {}, true, true);
    object.path = path;
    if (object.outline.contours().empty()) continue;
    object.bounds = path->bounds;
    if (const auto local = transform_canonical_path(path, *inv)) object.local_bounds = local->bounds;
    object.world = *world;
    object.inverse = *inv;
    const auto parent = document.parent_of(id);
    const auto* board = document.owning_artboard(id);
    const auto parent_world = parent ? document.world_matrix(*parent)
                                     : std::optional{board ? affine_from(board->transform) : AffineTransform{}};
    const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
    object.parent_inverse = parent_inverse.value_or(AffineTransform{});
    if (const auto* transform = document.transform_of(id)) object.origin = transform->origin;
    object.rotation = world_rotation(document, id, *world);
    object.parent_rotation = parent && parent_world ? world_rotation(document, *parent, *parent_world)
                                                    : (board ? board->transform.rotation : 0.0);
    object.opacity = document.opacity_of(id).value_or(1.0);
    for (const auto& contour : object.outline.contours())
      if (contour.closed) object.area += polygon_area(contour.polygon);
    object.index = double(result->objects_.size());
    object.random = stable_random(id);
    for (auto cursor = parent; cursor; cursor = document.parent_of(*cursor)) object.depth += 1;
    if (const auto at = stacking.find(id); at != stacking.end()) object.stacking = at->second;
    if (object_field_motion(attribute)) {
      if (frame_motion) object.motion = eval.motion(id);
      else if (keyed_motion) object.motion = animated_object_motion(*eval.authored, id, frame);
      if (!object.motion) unavailable = true;
    }
    if (attribute == A::displacement) {
      if (frame_motion && eval.motion_pose) object.reference = eval.motion_pose(id, field.object.reference_frame);
      else if (keyed_motion) object.reference = keyed_world_at(*eval.authored, id, field.object.reference_frame);
      if (!object.reference) unavailable = true;
    }
    result->objects_.push_back(std::move(object));
  }
  if (unavailable)
    eval.warn("Object Field motion is unavailable here (a simulation far from this frame, or an untimed history copy); "
              "those objects read as still");
  if (result->objects_.empty()) return nullptr;
  result->build_index();
  return result;
}

void PreparedObjectField::build_index() {
  const double pad = object_field_reach(softness_);
  index_bounds_ = padded(objects_.front().bounds, pad);
  for (const auto& object : objects_) index_bounds_ = united(index_bounds_, padded(object.bounds, pad));
  const int side = std::clamp(int(std::ceil(std::sqrt(double(objects_.size())) * 2)), 1, 64);
  index_columns_ = index_rows_ = side;
  std::vector<std::vector<std::uint32_t>> cells(std::size_t(side * side));
  const double cw = std::max(index_bounds_.width, 1e-9) / side, ch = std::max(index_bounds_.height, 1e-9) / side;
  for (std::size_t i = 0; i < objects_.size(); ++i) {
    const auto b = padded(objects_[i].bounds, pad);
    const int x0 = std::clamp(int((b.x - index_bounds_.x) / cw), 0, side - 1);
    const int x1 = std::clamp(int((b.x + b.width - index_bounds_.x) / cw), 0, side - 1);
    const int y0 = std::clamp(int((b.y - index_bounds_.y) / ch), 0, side - 1);
    const int y1 = std::clamp(int((b.y + b.height - index_bounds_.y) / ch), 0, side - 1);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) cells[std::size_t(y * side + x)].push_back(std::uint32_t(i));
  }
  index_start_.assign(cells.size() + 1, 0);
  for (std::size_t i = 0; i < cells.size(); ++i) {
    index_start_[i + 1] = index_start_[i] + std::uint32_t(cells[i].size());
    index_objects_.insert(index_objects_.end(), cells[i].begin(), cells[i].end());
  }
}

template <typename Visit> void PreparedObjectField::candidates(Point world, Visit&& visit) const noexcept {
  if (!contains(index_bounds_, world)) return;
  const int x = std::clamp(int((world.x - index_bounds_.x) / std::max(index_bounds_.width, 1e-9) * index_columns_), 0, index_columns_ - 1);
  const int y = std::clamp(int((world.y - index_bounds_.y) / std::max(index_bounds_.height, 1e-9) * index_rows_), 0, index_rows_ - 1);
  const auto cell = std::size_t(y * index_columns_ + x);
  for (auto i = index_start_[cell]; i < index_start_[cell + 1]; ++i) visit(index_objects_[i]);
}

namespace {
// How a sample's scalar follows from the attribute's vector (or its per-object constant).
ObjectFieldScalar scalar_mode(const ObjectFieldSettings& settings) noexcept {
  using C = ObjectFieldComponent;
  if (object_field_vector(settings.attribute)) switch (settings.component) {
    case C::whole: case C::length: return ObjectFieldScalar::length;
    case C::x: return ObjectFieldScalar::x;
    case C::y: return ObjectFieldScalar::y;
    case C::angle: return ObjectFieldScalar::angle;
  }
  if (settings.attribute == A::speed || settings.attribute == A::distance_from_origin) return ObjectFieldScalar::length;
  if (settings.attribute == A::angle_around_origin) return ObjectFieldScalar::angle;
  return ObjectFieldScalar::constant;
}
AffineTransform constant_vector(Point value) noexcept { return {0, 0, 0, 0, value.x, value.y}; }
AffineTransform minus(const AffineTransform& a, const AffineTransform& b) noexcept {
  return {a.a - b.a, a.b - b.b, a.c - b.c, a.d - b.d, a.tx - b.tx, a.ty - b.ty};
}
}  // namespace

AffineTransform PreparedObjectField::world_value(const ObjectFieldObject& object, double& constant) const noexcept {
  const bool local = settings_.space == ObjectFieldSpace::local;
  const auto pivot = transform_point(object.world, object.origin);
  const AffineTransform to_parent{object.parent_inverse.a, object.parent_inverse.b, object.parent_inverse.c,
                                  object.parent_inverse.d, 0, 0};
  const auto in_parent = [&](const AffineTransform& value) { return local ? compose(to_parent, value) : value; };
  const bool moving = object.motion && object_motion_valid(*object.motion);
  constexpr AffineTransform zero{0, 0, 0, 0, 0, 0};
  constant = 0;
  switch (settings_.attribute) {
    case A::position: return constant_vector(local ? transform_point(object.parent_inverse, pivot) : pivot);
    case A::rotation: constant = local ? object.rotation - object.parent_rotation : object.rotation; return zero;
    case A::scale: return constant_vector(scale_of(local ? compose(object.parent_inverse, object.world) : object.world));
    case A::origin: return constant_vector(object.origin);
    case A::opacity: constant = object.opacity; return zero;
    case A::bounds_size:
      return constant_vector(local ? Point{object.local_bounds.width, object.local_bounds.height}
                                   : Point{object.bounds.width, object.bounds.height});
    case A::area: constant = object.area; return zero;
    case A::angular_velocity: constant = moving ? object.motion->angular_velocity : 0.0; return zero;
    case A::scale_rate: return constant_vector(moving ? object.motion->scale_rate : Point{});
    case A::object_index: constant = object.index; return zero;
    case A::random: constant = object.random; return zero;
    case A::hierarchy_depth: constant = object.depth; return zero;
    case A::stacking_order: constant = object.stacking; return zero;
    // Material-point motion is affine in the point: M'·M⁻¹·p, M''·M⁻¹·p, p − M(ref)·M⁻¹·p.
    case A::velocity: case A::speed:
      return moving ? in_parent(compose(object.motion->rate, object.inverse)) : zero;
    case A::acceleration: return moving ? in_parent(compose(object.motion->acceleration, object.inverse)) : zero;
    case A::displacement:
      return object.reference ? in_parent(minus(AffineTransform{}, compose(*object.reference, object.inverse))) : zero;
    case A::local_coordinate: {
      const auto& b = object.local_bounds;
      const AffineTransform frame = settings_.coordinates == ObjectFieldCoordinates::bounds_uv
          ? AffineTransform{b.width > 1e-12 ? 1 / b.width : 0, 0, 0, b.height > 1e-12 ? 1 / b.height : 0,
                            b.width > 1e-12 ? -b.x / b.width : 0, b.height > 1e-12 ? -b.y / b.height : 0}
          : AffineTransform{1, 0, 0, 1, -object.origin.x, -object.origin.y};
      return compose(frame, object.inverse);
    }
    case A::distance_from_origin: return {1, 0, 0, 1, -pivot.x, -pivot.y};
    case A::angle_around_origin: return compose({1, 0, 0, 1, -object.origin.x, -object.origin.y}, object.inverse);
    case A::distance_to_edge: case A::coverage: return zero;
  }
  return zero;
}

ObjectFieldValue PreparedObjectField::value(const ObjectFieldObject& object, Point world, const Candidate& at) const noexcept {
  ObjectFieldValue result{0, {}, at.weight};
  if (settings_.attribute == A::coverage || settings_.attribute == A::distance_to_edge) {
    result.scalar = settings_.attribute == A::coverage ? at.weight : at.distance;
    result.vector = {result.scalar, result.scalar};
    return result;
  }
  double constant{};
  const auto vector = transform_point(world_value(object, constant), world);
  switch (scalar_mode(settings_)) {
    case ObjectFieldScalar::constant: result.scalar = constant; break;
    case ObjectFieldScalar::x: result.scalar = vector.x; break;
    case ObjectFieldScalar::y: result.scalar = vector.y; break;
    case ObjectFieldScalar::length: result.scalar = length(vector); break;
    case ObjectFieldScalar::angle: result.scalar = std::atan2(vector.y, vector.x) * kDegrees; break;
  }
  const bool whole = object_field_vector(settings_.attribute) && settings_.component == ObjectFieldComponent::whole;
  result.vector = whole ? vector : Point{result.scalar, result.scalar};
  return result;
}

std::shared_ptr<const EvaluatedObjectFieldProgram> PreparedObjectField::gpu_program() const {
  if (settings_.overlap != ObjectFieldOverlap::topmost || settings_.attribute == A::distance_to_edge || !remap_identity_)
    return nullptr;
  const auto to_owner = inverse(owner_to_world_);
  if (!to_owner) return nullptr;
  auto program = std::make_shared<EvaluatedObjectFieldProgram>();
  program->scalar = scalar_mode(settings_);
  program->whole = object_field_vector(settings_.attribute) && settings_.component == ObjectFieldComponent::whole;
  program->coverage = settings_.attribute == A::coverage;
  program->input_low = settings_.input_low; program->input_high = settings_.input_high;
  program->invert = invert_;
  // Softness is authored in document units; the owner frame scales it uniformly enough
  // for a Gaussian (its mean scale).
  const double scale = std::sqrt(std::abs(to_owner->a * to_owner->d - to_owner->b * to_owner->c));
  const auto spread = object_field_softness(settings_);
  const bool spreading = settings_.outside == ObjectFieldOutside::spread;
  program->grow = spread.grow * scale;
  program->spread_sigma = spreading ? settings_.radius / 4 * scale : 0;
  program->blur_sigma = spreading ? settings_.blur / 2 * scale : 0;
  auto order = std::vector<std::size_t>(objects_.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return objects_[a].stacking < objects_[b].stacking; });
  for (const auto i : order) {
    const auto& object = objects_[i];
    double constant{};
    const auto value = world_value(object, constant);
    program->shapes.push_back({transform_canonical_path(object.path, *to_owner), compose(value, owner_to_world_), constant});
  }
  return program;
}

std::optional<ObjectFieldValue> PreparedObjectField::combine(std::span<Candidate> candidates, Point world) const noexcept {
  if (candidates.empty()) return std::nullopt;
  using O = ObjectFieldOverlap;
  const auto overlap = settings_.overlap;
  if (overlap == O::topmost) {
    // Source-over in stacking order, as the GPU program composites: a covering object
    // hides those below; soft edges let lower objects show through by their weight.
    std::ranges::sort(candidates, [&](const Candidate& a, const Candidate& b) {
      return objects_[a.object].stacking > objects_[b.object].stacking;
    });
    ObjectFieldValue result;
    for (const auto& candidate : candidates) {
      const double share = candidate.weight * (1 - result.weight);
      if (!(share > 0)) continue;
      const auto next = value(objects_[candidate.object], world, candidate);
      result.scalar += share * next.scalar;
      result.vector = {result.vector.x + share * next.vector.x, result.vector.y + share * next.vector.y};
      result.weight += share;
      if (result.weight >= 1) break;
    }
    if (!(result.weight > 0)) return std::nullopt;
    result.scalar /= result.weight;
    result.vector = {result.vector.x / result.weight, result.vector.y / result.weight};
    return result;
  }
  std::optional<ObjectFieldValue> result;
  double total{};
  for (const auto& candidate : candidates) {
    const auto next = value(objects_[candidate.object], world, candidate);
    if (overlap == O::maximum) {
      if (!result || next.scalar > result->scalar) result = next;
      continue;
    }
    if (!result) result = ObjectFieldValue{};
    result->scalar += next.weight * next.scalar;
    result->vector = {result->vector.x + next.weight * next.vector.x, result->vector.y + next.weight * next.vector.y};
    result->weight = std::max(result->weight, next.weight);
    total += next.weight;
  }
  if (overlap == O::average && result && total > 0)
    result->scalar /= total, result->vector = {result->vector.x / total, result->vector.y / total};
  return result;
}

std::optional<ObjectFieldValue> PreparedObjectField::sample_world(Point world) const noexcept {
  const bool edges = settings_.attribute == A::distance_to_edge;
  const double reach = object_field_reach(softness_);
  // Inside an outline the soft edge only matters within the Gaussian's tail of it.
  const double inner = softness_.sigma > 0 ? std::max(0.0, 3.1 * softness_.sigma - softness_.grow) : 0.0;
  // Per-sample candidates live on the stack; more than this many objects reaching one
  // point keep the first ones in index order.
  std::array<Candidate, 32> found;
  std::size_t count{};
  candidates(world, [&](std::uint32_t i) {
    if (count >= found.size()) return;
    const auto& object = objects_[i];
    const bool near_bounds = contains(padded(object.bounds, reach), world);
    if (!near_bounds) return;
    if (contains(object.bounds, world) && object.outline.inside(world)) {
      double distance = 0;
      if (edges || inner > 0) {
        const auto nearest = object.outline.nearest(world, edges ? std::numeric_limits<double>::infinity() : inner);
        distance = std::sqrt(nearest.distance_squared);
      }
      const double weight = inner > 0 && distance < inner ? object_field_weight(softness_, -distance) : 1.0;
      found[count++] = {i, weight, distance};
      return;
    }
    if (!(reach > 0)) return;
    const double distance = std::sqrt(object.outline.nearest(world, reach).distance_squared);
    if (distance > reach) return;
    if (const double weight = object_field_weight(softness_, distance); weight > 1e-3) found[count++] = {i, weight, -distance};
  });
  return combine(std::span{found.data(), count}, world);
}

std::optional<ObjectFieldValue> PreparedObjectField::sample(Point owner_point) const noexcept {
  return sample_world(transform_point(owner_to_world_, owner_point));
}

std::optional<ObjectFieldValue> PreparedObjectField::sample_artboard(Point artboard_point) const noexcept {
  return sample_world(transform_point(artboard_to_world_, artboard_point));
}

}  // namespace vecto::core

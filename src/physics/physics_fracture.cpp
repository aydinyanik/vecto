#include "physics_fracture.hpp"

#include "box2d_task_scheduler.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_reverse.hpp"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {

// A fragment ignores hits for this many ticks after it is born, so the contact that
// broke its parent cannot immediately break it again.
constexpr std::int64_t kImmunityTicks = 6;
// Bounded work per tick and per world; a skipped break leaves the body intact.
constexpr std::size_t kTickFragmentBudget = 256;
constexpr std::size_t kWorldFragmentBudget = 1536;
constexpr std::size_t kMaximumPieces = 128;

double exact_angle(b2Rot rotation) { return std::atan2(double(rotation.s), double(rotation.c)); }

std::string_view slot_property(std::size_t slot) {
  if (slot == kFractureEnabledSlot) return kFractureEnabled;
  if (slot == kFracturePatternSlot) return kFracturePattern;
  return kFractureNumbers[slot].id;
}

Rect unite(Rect a, Rect b) {
  if (!(a.width >= 0) || a.width + a.height <= 0) return b;
  if (!(b.width >= 0) || b.width + b.height <= 0) return a;
  const double left = std::min(a.x, b.x), top = std::min(a.y, b.y);
  return {left, top, std::max(a.x + a.width, b.x + b.width) - left, std::max(a.y + a.height, b.y + b.height) - top};
}
Rect polygon_bounds(const std::vector<fracture::Polygon>& polygons) {
  Rect result{0, 0, -1, -1};
  for (const auto& polygon : polygons) {
    for (const auto point : polygon) {
      if (result.width < 0) {
        result = {point.x, point.y, 0, 0};
        continue;
      }
      const double left = std::min(result.x, point.x);
      const double top = std::min(result.y, point.y);
      const double right = std::max(result.x + result.width, point.x);
      const double bottom = std::max(result.y + result.height, point.y);
      result = {left, top, right - left, bottom - top};
    }
  }
  return result;
}
Rect path_bounds(CanonicalPath& path) {
  double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
  for (const auto& element : path.elements) {
    const int count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2 :
        element.verb == PathVerb::close ? 0 : 1;
    for (int k = 0; k < count; ++k) {
      const auto p = element.points[std::size_t(k)];
      left = std::min(left, p.x); top = std::min(top, p.y); right = std::max(right, p.x); bottom = std::max(bottom, p.y);
    }
  }
  path.bounds = left <= right ? Rect{left, top, right - left, bottom - top} : Rect{};
  return path.bounds;
}

std::shared_ptr<const CanonicalPath> polygon_path(const fracture::Polygon& polygon) {
  auto path = std::make_shared<CanonicalPath>();
  path->elements.reserve(polygon.size() + 1);
  path->elements.push_back({PathVerb::move, {polygon.front()}});
  for (std::size_t i = 1; i < polygon.size(); ++i) path->elements.push_back({PathVerb::line, {polygon[i]}});
  path->elements.push_back({PathVerb::close, {}});
  path_bounds(*path);
  return path;
}

// Net signed area of a path's control polygons; positive for the y-down screen orientation.
double net_area(const CanonicalPath& path) {
  double area{};
  Point first{}, last{};
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) { first = last = element.points[0]; continue; }
    const auto next = element.verb == PathVerb::close ? first : element.verb == PathVerb::cubic ? element.points[2] :
        element.verb == PathVerb::quadratic ? element.points[1] : element.points[0];
    area += last.x * next.y - next.x * last.y;
    last = next;
  }
  return area * 0.5;
}

// One leaf clipped by a fragment's cells. A leaf inside one cell is shared as-is;
// clipped parts are normalized to non-zero winding with a positive net orientation,
// so fragments that overlap in flight add up instead of cancelling into holes.
std::shared_ptr<const CanonicalPath> clip_leaf(const std::shared_ptr<const CanonicalPath>& leaf,
                                               const std::vector<fracture::Polygon>& cells) {
  if (!leaf || leaf->elements.empty()) return nullptr;
  const auto& b = leaf->bounds;
  const std::array corners{Point{b.x, b.y}, Point{b.x + b.width, b.y}, Point{b.x, b.y + b.height},
                           Point{b.x + b.width, b.y + b.height}};
  CanonicalPath combined;
  for (const auto& cell : cells) {
    double left = cell.front().x, top = cell.front().y, right = left, bottom = top;
    for (const auto p : cell) {
      left = std::min(left, p.x); top = std::min(top, p.y); right = std::max(right, p.x); bottom = std::max(bottom, p.y);
    }
    if (right <= b.x || left >= b.x + b.width || bottom <= b.y || top >= b.y + b.height) continue;
    if (std::ranges::all_of(corners, [&](Point p) { return fracture::contains_convex(cell, p); })) return leaf;
    const auto clipped = evaluate_boolean_paths({leaf, polygon_path(cell)}, BooleanMode::intersection);
    if (clipped.path && !clipped.path->elements.empty())
      combined.elements.insert(combined.elements.end(), clipped.path->elements.begin(), clipped.path->elements.end());
  }
  if (combined.elements.empty()) return nullptr;
  auto normalized = normalize_canonical_fill(combined);
  auto path = normalized.path ? *normalized.path : std::move(combined);
  if (net_area(path) < 0) path = geometry::reverse_path(path);
  path_bounds(path);
  return std::make_shared<const CanonicalPath>(std::move(path));
}

struct ClipJobs final {
  const std::vector<fracture::Fragment>* fragments{};
  const std::vector<std::shared_ptr<const CanonicalPath>>* leaves{};
  std::vector<std::shared_ptr<const PhysicsFragmentShape>>* shapes{};
  std::atomic<std::size_t> next{};
  std::atomic<bool> failed{};
  void run() noexcept {
    for (auto index = next.fetch_add(1); index < fragments->size(); index = next.fetch_add(1)) {
      try {
        auto shape = std::make_shared<PhysicsFragmentShape>();
        shape->leaves.reserve(leaves->size());
        for (const auto& leaf : *leaves) shape->leaves.push_back(clip_leaf(leaf, (*fragments)[index].cells));
        (*shapes)[index] = std::move(shape);
      } catch (...) {
        failed = true;
      }
    }
  }
};

std::uint64_t hash_text(std::string_view text) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  for (const char c : text) hash = (hash ^ std::uint8_t(c)) * 1099511628211ULL;
  return hash;
}

}  // namespace

bool FractureSystem::breakable(const CollisionBody& body) noexcept {
  return body.fracture.source && !body.rope && !body.soft_body && !body.particle_system &&
      !body.loom_pin && !body.capsule;
}

void FractureSystem::reset(const PhysicsDefinition& definition, const std::vector<b2BodyId>& bodies,
                           const std::vector<double>& angles, b2WorldId world, FractureColliderBudget colliders) {
  definition_ = &definition; bodies_ = &bodies; angles_ = &angles; world_ = world; colliders_ = colliders;
  const auto count = definition.bodies.size();
  settings_.assign(count, {}); gravity_.assign(count, 1.0); broken_.assign(count, 0);
  linear_.assign(count, {}); angular_.assign(count, 0.f);
  live_.clear(); live_index_.clear(); hits_.clear();
  topology_ = std::make_shared<const FractureTopology>();
  next_id_ = 0; live_vertices_ = 0; retained_bytes_ = 0; warning_.clear(); tick_ = 0;
  active_ = std::ranges::any_of(definition.bodies, &FractureSystem::breakable);
  for (const auto& body : definition.bodies)
    if (body.fracture.source) retained_bytes_ += body.fracture.source->retained_bytes;
}

void FractureSystem::begin_tick(double frame, std::int64_t tick) {
  if (!active_) return;
  tick_ = tick;
  double threshold = std::numeric_limits<double>::infinity();
  const auto& bodies = definition_->bodies;
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    const auto& body = bodies[i];
    if (!breakable(body)) continue;
    auto settings = body.intent.fracture;
    const auto& tracks = body.fracture.source->tracks;
    for (std::size_t slot = 0; slot < tracks.size(); ++slot) {
      if (!tracks[slot]) continue;
      const auto property = slot_property(slot);
      if (const auto value = sample_track(*tracks[slot], frame, animation_sampling_rules(property)))
        if (!set_fracture_value(settings, property, *value)) throw std::runtime_error("Invalid animated Breakable value");
    }
    settings_[i] = settings;
    double gravity = body.intent.gravity_scale;
    if (body.gravity_track)
      if (const auto value = sample_track(*body.gravity_track, frame))
        if (const auto* number = std::get_if<double>(&*value); number && std::isfinite(*number)) gravity = std::clamp(*number, -10.0, 10.0);
    gravity_[i] = gravity;
    // Intact remainders stay breakable after the body breaks.
    if (settings.enabled) threshold = std::min(threshold, settings.threshold);
  }
  b2World_SetHitEventThreshold(world_, std::isfinite(threshold) ? float(threshold) : FLT_MAX);
  for (std::size_t i = 0; i < bodies_->size(); ++i) {
    const auto body = (*bodies_)[i];
    if (broken_[i] || b2Body_GetType(body) == b2_staticBody) continue;
    linear_[i] = b2Body_GetLinearVelocity(body);
    angular_[i] = b2Body_GetAngularVelocity(body);
  }
  for (auto& live : live_) {
    live.linear = b2Body_GetLinearVelocity(live.body);
    live.angular = b2Body_GetAngularVelocity(live.body);
    if (b2Body_GetGravityScale(live.body) != float(gravity_[live.record->source])) {
      b2Body_SetGravityScale(live.body, float(gravity_[live.record->source]));
      b2Body_SetAwake(live.body, true);
    }
  }
}

std::optional<std::uint64_t> FractureSystem::identify(b2ShapeId shape) const noexcept {
  const auto body = b2Shape_GetBody(shape);
  if (const auto* data = b2Body_GetUserData(body)) {
    const auto id = std::uint64_t(reinterpret_cast<std::uintptr_t>(data) - 1);
    return kFragmentKey | id;
  }
  const auto address = reinterpret_cast<std::uintptr_t>(b2Shape_GetUserData(shape));
  const auto begin = reinterpret_cast<std::uintptr_t>(definition_->bodies.data());
  const auto end = reinterpret_cast<std::uintptr_t>(definition_->bodies.data() + definition_->bodies.size());
  if (address < begin || address >= end || (address - begin) % sizeof(CollisionBody) != 0) return std::nullopt;
  const auto index = (address - begin) / sizeof(CollisionBody);
  if (index >= bodies_->size() || !B2_ID_EQUALS((*bodies_)[index], body)) return std::nullopt;
  return index;
}

bool FractureSystem::can_break(std::uint64_t key, float speed) const noexcept {
  if (key & kFragmentKey) {
    const auto id = key & ~kFragmentKey;
    if (id >= live_index_.size() || live_index_[id] < 0) return false;
    const auto& live = live_[std::size_t(live_index_[id])];
    const auto& settings = settings_[live.record->source];
    return settings.enabled && double(live.record->generation) <= settings.generations &&
        tick_ - live.born >= kImmunityTicks && speed >= settings.threshold;
  }
  const auto& settings = settings_[key];
  return breakable(definition_->bodies[key]) && !broken_[key] && settings.enabled && speed >= settings.threshold;
}

void FractureSystem::collect() {
  if (!active_) return;
  const auto events = b2World_GetContactEvents(world_);
  for (int i = 0; i < events.hitCount; ++i) {
    const auto& event = events.hitEvents[i];
    for (int side = 0; side < 2; ++side) {
      const auto shape = side ? event.shapeIdB : event.shapeIdA;
      const auto other = side ? event.shapeIdA : event.shapeIdB;
      const auto key = identify(shape);
      if (!key || !can_break(*key, event.approachSpeed)) continue;
      const auto found = std::ranges::find(hits_, *key, &Hit::key);
      const Hit hit{*key, event.point, event.approachSpeed, b2Shape_GetBody(other)};
      if (found == hits_.end()) hits_.push_back(hit);
      else if (found->speed < hit.speed) *found = hit;
    }
  }
}

void FractureSystem::restore(b2BodyId body) const {
  if (!b2Body_IsValid(body) || !b2Body_IsEnabled(body) || b2Body_GetType(body) != b2_dynamicBody) return;
  if (const auto* data = b2Body_GetUserData(body)) {
    const auto id = std::size_t(reinterpret_cast<std::uintptr_t>(data) - 1);
    if (id < live_index_.size() && live_index_[id] >= 0) {
      const auto& live = live_[std::size_t(live_index_[id])];
      b2Body_SetLinearVelocity(body, live.linear);
      b2Body_SetAngularVelocity(body, live.angular);
    }
    return;
  }
  for (std::size_t i = 0; i < bodies_->size(); ++i)
    if (B2_ID_EQUALS((*bodies_)[i], body)) {
      b2Body_SetLinearVelocity(body, linear_[i]);
      b2Body_SetAngularVelocity(body, angular_[i]);
      return;
    }
}

bool FractureSystem::shatter(const Hit& hit, std::int64_t tick, Box2dTaskScheduler* scheduler, std::size_t& budget) {
  const auto& definition = *definition_;
  const double units = definition.world.units_per_meter;
  std::uint32_t source{}, generation{};
  std::optional<std::uint32_t> parent;
  b2BodyId body{};
  const std::vector<fracture::Polygon>* pieces{};
  std::vector<std::shared_ptr<const CanonicalPath>> leaves;
  Rect bounds{0, 0, -1, -1};
  b2Vec2 linear{};
  float angular{};
  double angle{}, previous{};
  std::size_t live_slot{};
  if (hit.key & kFragmentKey) {
    const auto id = std::uint32_t(hit.key & ~kFragmentKey);
    live_slot = std::size_t(live_index_[id]);
    const auto& live = live_[live_slot];
    source = live.record->source; generation = live.record->generation; parent = id;
    body = live.body; pieces = &live.record->pieces; leaves = live.record->shape->leaves;
    bounds = live.record->bounds; linear = live.linear; angular = live.angular;
    angle = live.angle; previous = live.previous;
  } else {
    source = std::uint32_t(hit.key);
    const auto& compiled = definition.bodies[source];
    body = (*bodies_)[source]; pieces = &compiled.pieces;
    for (const auto& leaf : compiled.fracture.source->leaves) {
      leaves.push_back(leaf.path);
      if (leaf.path) bounds = unite(bounds, leaf.path->bounds);
    }
    bounds = unite(bounds, polygon_bounds(compiled.pieces));
    linear = linear_[source]; angular = angular_[source];
    angle = previous = (*angles_)[source];
  }
  if (pieces->empty() || !(bounds.width > 0) || !(bounds.height > 0)) return false;
  const auto& settings = settings_[source];
  const double ratio = std::clamp(std::sqrt(double(hit.speed) / settings.threshold), 1.0, 2.0);
  const auto count = std::min<std::size_t>(kMaximumPieces, std::size_t(std::lround(settings.pieces * ratio)));
  if (count > budget || live_.size() + count > kWorldFragmentBudget) {
    warning_ = "Breakable fragment budget reached; later impacts leave bodies intact";
    return false;
  }
  const auto local = b2Body_GetLocalPoint(body, hit.point);
  const double pad = std::max(bounds.width, bounds.height) * 0.01 + 1.0;
  fracture::CellRequest request;
  request.bounds = {bounds.x - pad, bounds.y - pad, bounds.width + 2 * pad, bounds.height + 2 * pad};
  request.impact = {double(local.x) * units, -double(local.y) * units};
  request.count = count;
  request.radius = settings.radius * ratio;
  request.focus = settings.focus / 100.0;
  request.pattern = settings.pattern;
  request.grain_angle = settings.grain_angle * std::numbers::pi / 180.0;
  request.min_size = settings.min_size;
  request.seed = hash_text(definition.bodies[source].intent.owner.text()) ^ (std::uint64_t(settings.seed) << 32) ^
      (std::uint64_t(tick) * 0x9e3779b97f4a7c15ULL) ^ (parent ? std::uint64_t(*parent + 1) << 20 : 0);
  request.inside = [pieces](Point p) {
    return std::ranges::any_of(*pieces, [&](const auto& piece) { return fracture::contains_convex(piece, p); });
  };
  const auto usable = [units](const fracture::Polygon& polygon) {
    b2Vec2 points[8];
    for (std::size_t i = 0; i < polygon.size(); ++i) points[i] = {float(polygon[i].x / units), float(-polygon[i].y / units)};
    const auto hull = b2ComputeHull(points, int(polygon.size()));
    return hull.count >= 3 && b2ValidateHull(&hull);
  };
  const double min_area = 0.25 * settings.min_size * settings.min_size;
  auto fragments = fracture::make_fragments(fracture::make_cells(request), *pieces, min_area, usable);
  if (fragments.size() < 2 || fragments.size() > budget) return false;
  std::size_t vertices{};
  for (const auto& fragment : fragments) for (const auto& piece : fragment.pieces) vertices += piece.size();
  if (live_.size() + fragments.size() > colliders_.bodies || live_vertices_ + vertices > colliders_.vertices) {
    warning_ = "Breakable fragment budget reached; later impacts leave bodies intact";
    return false;
  }
  budget -= fragments.size();
  live_vertices_ += vertices;

  std::vector<std::shared_ptr<const PhysicsFragmentShape>> shapes(fragments.size());
  ClipJobs jobs{&fragments, &leaves, &shapes};
  const unsigned lanes = scheduler ? std::min<unsigned>(scheduler->worker_count(), unsigned(fragments.size())) : 1;
  if (lanes > 1) scheduler->run_tasks(lanes, [](unsigned, void* context) noexcept { static_cast<ClipJobs*>(context)->run(); }, &jobs);
  else jobs.run();
  if (jobs.failed) throw std::runtime_error("Breakable visual clipping failed");

  const auto& compiled = definition.bodies[source];
  const auto position = b2Body_GetPosition(body);
  const auto rotation = b2Body_GetRotation(body);
  const auto center = b2Body_GetWorldCenterOfMass(body);
  // Unwrap the solver rotation after this tick's step from the last captured angle.
  angle += std::remainder(exact_angle(rotation) - previous, 2 * std::numbers::pi);
  double reach{};
  std::vector<b2Vec2> centroids(fragments.size());
  for (std::size_t k = 0; k < fragments.size(); ++k) {
    const auto c = fragments[k].centroid;
    centroids[k] = b2TransformPoint({position, rotation}, {float(c.x / units), float(-c.y / units)});
    if (!fragments[k].remainder) reach = std::max(reach, double(b2Distance(centroids[k], hit.point)));
  }
  const double outward = settings.scatter / 100.0 * double(hit.speed);
  std::uint64_t spin = request.seed;
  for (std::size_t k = 0; k < fragments.size(); ++k) {
    auto& fragment = fragments[k];
    const auto id = next_id_++;
    auto definition_body = b2DefaultBodyDef();
    definition_body.type = b2_dynamicBody;
    definition_body.position = position;
    definition_body.rotation = rotation;
    definition_body.linearDamping = float(compiled.intent.linear_damping);
    definition_body.angularDamping = float(compiled.intent.angular_damping);
    definition_body.gravityScale = float(gravity_[source]);
    definition_body.enableSleep = compiled.intent.allow_sleep;
    definition_body.isBullet = compiled.intent.bullet;
    definition_body.userData = reinterpret_cast<void*>(std::uintptr_t(id) + 1);
    const auto handle = b2CreateBody(world_, &definition_body);
    auto shape = b2DefaultShapeDef();
    shape.density = float(compiled.intent.density);
    shape.material.friction = float(compiled.intent.friction);
    shape.material.restitution = float(compiled.intent.restitution);
    shape.filter.categoryBits = std::uint64_t(compiled.intent.collision_category);
    shape.filter.maskBits = std::uint64_t(compiled.intent.collision_mask);
    shape.userData = const_cast<CollisionBody*>(&compiled);
    shape.enableHitEvents = true;
    for (const auto& piece : fragment.pieces) {
      b2Vec2 points[8];
      for (std::size_t i = 0; i < piece.size(); ++i) points[i] = {float(piece[i].x / units), float(-piece[i].y / units)};
      const auto hull = b2ComputeHull(points, int(piece.size()));
      const auto polygon = b2MakePolygon(&hull, 0);
      b2CreatePolygonShape(handle, &shape, &polygon);
    }
    // Pieces keep the intact body's pre-impact motion; the break absorbs the hit, so
    // fragments touching the impactor collide again while the rest carry on.
    const auto offset = b2Sub(centroids[k], center);
    b2Vec2 velocity{linear.x - angular * offset.y, linear.y + angular * offset.x};
    const auto away = b2Sub(centroids[k], hit.point);
    const float distance = b2Length(away);
    if (!fragment.remainder && distance > 1e-6f && outward > 0) {
      const double falloff = 0.5 + 0.5 * (reach > 0 ? 1.0 - double(distance) / reach : 1.0);
      velocity = b2MulAdd(velocity, float(outward * falloff / double(distance)), away);
    }
    const double size = std::sqrt(std::max(fragment.area, 1e-9)) / units;
    const double jitter = fragment.remainder ? 0.0 : (double(spin = spin * 6364136223846793005ULL + 1442695040888963407ULL) /
                           double(std::numeric_limits<std::uint64_t>::max()) - 0.5) * outward / std::max(size, 0.01);
    b2Body_SetLinearVelocity(handle, velocity);
    b2Body_SetAngularVelocity(handle, float(angular + jitter));

    auto record = std::make_shared<FragmentRecord>();
    // Debris counts toward Re-breaks; chunks beyond the impact zone break again like the body.
    record->id = id; record->source = source; record->generation = generation + (fragment.remainder ? 0 : 1);
    record->parent = parent;
    record->bounds = polygon_bounds(fragment.pieces);
    for (const auto& leaf : shapes[k]->leaves) if (leaf) record->bounds = unite(record->bounds, leaf->bounds);
    record->pieces = std::move(fragment.pieces);
    record->shape = shapes[k];
    record->bytes = sizeof(FragmentRecord) + sizeof(PhysicsFragmentShape);
    for (const auto& piece : record->pieces) record->bytes += piece.capacity() * sizeof(Point);
    for (std::size_t l = 0; l < record->shape->leaves.size(); ++l)
      if (const auto& leaf = record->shape->leaves[l]; leaf && leaf != leaves[l])
        record->bytes += sizeof(CanonicalPath) + leaf->elements.capacity() * sizeof(PathElement);
    retained_bytes_ += record->bytes;
    if (live_index_.size() <= id) live_index_.resize(id + 1, -1);
    live_index_[id] = std::int64_t(live_.size());
    live_.push_back({handle, std::move(record), angle, exact_angle(rotation), tick, velocity, float(angular + jitter)});
  }
  if (parent) {
    for (const auto& piece : live_[live_slot].record->pieces) live_vertices_ -= piece.size();
    b2DestroyBody(body);
    live_index_[*parent] = -1;
    live_.erase(live_.begin() + std::ptrdiff_t(live_slot));
    for (std::size_t i = live_slot; i < live_.size(); ++i) live_index_[live_[i].record->id] = std::int64_t(i);
  } else {
    b2Body_Disable(body);
    broken_[source] = 1;
  }
  restore(hit.other);
  return true;
}

bool FractureSystem::apply(std::int64_t tick, Box2dTaskScheduler* scheduler) {
  if (hits_.empty()) return false;
  std::ranges::sort(hits_, {}, &Hit::key);
  std::size_t budget = kTickFragmentBudget;
  bool changed = false;
  for (const auto& hit : hits_) {
    // A fragment destroyed by an earlier hit of this tick no longer exists.
    if ((hit.key & kFragmentKey) && live_index_[hit.key & ~kFragmentKey] < 0) continue;
    changed = shatter(hit, tick, scheduler, budget) || changed;
  }
  hits_.clear();
  if (!changed) return false;
  auto topology = std::make_shared<FractureTopology>();
  topology->fragments.reserve(live_.size());
  for (const auto& live : live_) topology->fragments.push_back(live.record);
  topology_ = std::move(topology);
  return true;
}

void FractureSystem::append_bodies(std::vector<b2BodyId>& bodies) const {
  for (const auto& live : live_) bodies.push_back(live.body);
}

void FractureSystem::for_each_fragment(std::size_t source, const std::function<void(b2BodyId, double)>& visit) const {
  double total{};
  for (const auto& live : live_) if (live.record->source == source) total += double(b2Body_GetMass(live.body));
  if (!(total > 0)) return;
  for (const auto& live : live_)
    if (live.record->source == source) visit(live.body, double(b2Body_GetMass(live.body)) / total);
}

FractureTick FractureSystem::capture() {
  FractureTick result;
  result.topology = topology_;
  result.poses.reserve(live_.size());
  for (auto& live : live_) {
    const auto position = b2Body_GetPosition(live.body);
    // Debris that leaves the metric world freezes instead of failing the simulation.
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || std::hypot(position.x, position.y) > 10000) {
      if (b2Body_IsEnabled(live.body)) b2Body_Disable(live.body);
    }
    const double angle = exact_angle(b2Body_GetRotation(live.body));
    live.angle += std::remainder(angle - live.previous, 2 * std::numbers::pi);
    live.previous = angle;
    result.poses.push_back({{double(position.x), double(position.y)}, live.angle});
  }
  return result;
}

void publish_fractures(const PhysicsDefinition& definition, const FractureTick& from, const FractureTick& to,
                       double blend, const std::function<FragmentPose(std::uint32_t)>& source_pose,
                       std::vector<PhysicsFracture>& output) {
  const auto& tick = blend > 0 ? to : from;
  if (!tick.topology || tick.topology->fragments.empty()) return;
  const auto earlier = [&](std::uint32_t id) -> const FragmentPose* {
    if (!from.topology) return nullptr;
    const auto& fragments = from.topology->fragments;
    const auto found = std::ranges::lower_bound(fragments, id, {}, [](const auto& record) { return record->id; });
    return found != fragments.end() && (*found)->id == id ? &from.poses[std::size_t(found - fragments.begin())] : nullptr;
  };
  const double units = definition.world.units_per_meter;
  std::vector<std::ptrdiff_t> slot(definition.bodies.size(), -1);
  for (std::size_t k = 0; k < tick.topology->fragments.size(); ++k) {
    const auto& record = *tick.topology->fragments[k];
    auto pose = tick.poses[k];
    if (blend > 0) {
      const FragmentPose* start = earlier(record.id);
      if (!start && record.parent) start = earlier(*record.parent);
      const auto fallback = start ? FragmentPose{} : source_pose(record.source);
      const auto& a = start ? *start : fallback;
      pose = {{a.position.x + blend * (pose.position.x - a.position.x), a.position.y + blend * (pose.position.y - a.position.y)},
              a.angle + blend * (pose.angle - a.angle)};
    }
    const double angle = -pose.angle, c = std::cos(angle), s = std::sin(angle);
    const AffineTransform matrix{c, s, -s, c, definition.world.origin.x + pose.position.x * units,
                                 definition.world.origin.y - pose.position.y * units};
    const auto& body = definition.bodies[record.source];
    if (slot[record.source] < 0) {
      slot[record.source] = std::ptrdiff_t(output.size());
      output.push_back({body.intent.owner, definition.world.artboard, body.cloner.has_value(), body.fracture.source, {}, {}});
    }
    auto& found = output[std::size_t(slot[record.source])];
    found.shapes.push_back(record.shape);
    found.matrices.push_back(matrix);
  }
}

}  // namespace vecto::core

#include "puppet_plan.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/puppet_order.hpp"  // GAME-012
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace vecto::core {
namespace {
std::uint64_t mix(std::uint64_t value, std::uint64_t part) noexcept {
  value ^= part + 0x9E3779B97F4A7C15ULL + (value << 6) + (value >> 2);
  return value;
}
std::uint64_t mix(std::uint64_t value, double part) noexcept { return mix(value, std::bit_cast<std::uint64_t>(part)); }

// A per-vertex value at a rest point on a part's mesh (off it, at the nearest outline).
// GAME-012: the solver's, shared with the game runtime (puppet_order.hpp).
double value_on(const PuppetMesh& mesh, const std::vector<float>& values, Point rest) noexcept {
  return puppet_value_at(mesh, values, rest);
}

// Depth the held pins give a rest point on a part.
double depth_on(const PuppetPart& part, Point rest) noexcept {
  return part.depth.empty() || !part.mesh ? part.depth_base : value_on(*part.mesh, part.depth, rest);
}
}  // namespace

template<class Value>
std::shared_ptr<const Value> PuppetCache::Store<Value>::find(std::uint64_t key) {
  const auto found = std::ranges::find(entries, key, &std::pair<std::uint64_t, std::shared_ptr<const Value>>::first);
  if (found == entries.end()) return {};
  entries.splice(entries.begin(), entries, found);
  return entries.front().second;
}
template<class Value>
void PuppetCache::Store<Value>::put(std::uint64_t key, std::shared_ptr<const Value> value) {
  entries.emplace_front(key, std::move(value));
  while (entries.size() > limit) entries.pop_back();
}
template struct PuppetCache::Store<PuppetCoverage>;
template struct PuppetCache::Store<PuppetMesh>;
template struct PuppetCache::Store<PuppetSystem>;
template struct PuppetCache::Store<PuppetReach>;

PuppetJiggleHistory& PuppetCache::jiggle(const Uuid& puppet, std::size_t part) {
  const std::pair key{puppet, part};
  const auto found = std::ranges::find(jiggles, key, &std::pair<std::pair<Uuid, std::size_t>, PuppetJiggleHistory>::first);
  if (found != jiggles.end()) {
    jiggles.splice(jiggles.begin(), jiggles, found);
    return jiggles.front().second;
  }
  jiggles.emplace_front(key, PuppetJiggleHistory{});
  while (jiggles.size() > 16) jiggles.pop_back();
  return jiggles.front().second;
}

const PuppetPart* PuppetPlan::part_for(const Uuid& owner) const noexcept {
  for (const auto& part : parts)
    if (part.owner.empty() || part.owner == owner) return &part;
  return nullptr;
}

Point PuppetPlan::map(Point rest, const PuppetPart* part) const noexcept {
  return part && part->mesh ? puppet_map_point(*part->mesh, part->pose, rest) : rest;
}

std::optional<std::pair<double, double>> PuppetPlan::turn_at(Point rest) const noexcept {
  for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
    if (!part->mesh) continue;
    const auto at = part->mesh->locate(rest);
    if (!at || part->pose.linear.size() != part->mesh->rest.size()) continue;
    std::array<double, 4> l{};
    for (int k = 0; k < 3; ++k)
      for (int c = 0; c < 4; ++c)
        l[std::size_t(c)] += at->weights[std::size_t(k)] * part->pose.linear[part->mesh->triangles[at->triangle][std::size_t(k)]][std::size_t(c)];
    const double angle = std::atan2(l[2] - l[1], l[0] + l[3]) * 180 / std::numbers::pi;
    return std::pair{angle, std::sqrt(std::abs(l[0] * l[3] - l[1] * l[2]))};
  }
  return std::nullopt;
}

std::optional<Point> PuppetPlan::rest_point(Point posed, const PuppetPart** found) const noexcept {
  // Topmost first: later parts paint over earlier ones.
  for (auto part = parts.rbegin(); part != parts.rend(); ++part)
    if (part->mesh)
      if (const auto rest = puppet_rest_point(*part->mesh, part->pose, posed)) {
        if (found) *found = &*part;
        return rest;
      }
  return std::nullopt;
}

double PuppetPlan::held_depth(Point rest, const PuppetPart* part) const noexcept {
  if (part) return depth_on(*part, rest);
  for (auto at = parts.rbegin(); at != parts.rend(); ++at)
    if (at->mesh && at->mesh->locate(rest)) return depth_on(*at, rest);
  return parts.empty() ? 0 : depth_on(parts.back(), rest);
}

bool PuppetPlan::off_mesh(Rect rest, const PuppetPart* part) const noexcept {
  const auto touches = [&](const PuppetPart& at) {
    if (!at.mesh) return false;
    const double margin = at.mesh->spacing;
    return at.mesh->touches({rest.x - margin, rest.y - margin, rest.width + 2 * margin, rest.height + 2 * margin});
  };
  if (part) return !touches(*part);
  return std::ranges::none_of(parts, touches);
}

bool PuppetPlan::layered() const noexcept {
  return !overlaps.empty() || std::ranges::any_of(parts, [](const PuppetPart& part) { return !part.order.empty(); });
}

double PuppetPlan::depth(Point rest, const PuppetPart* part) const noexcept {
  if (!part)
    for (auto at = parts.rbegin(); at != parts.rend() && !part; ++at)
      if (at->mesh && at->mesh->locate(rest)) part = &*at;
  if (!part && !parts.empty()) part = &parts.back();
  double total = part && part->mesh && !part->order.empty() ? value_on(*part->mesh, part->order, rest) : 0;
  for (const auto& overlap : overlaps) {
    if (!(overlap.extent > 0)) continue;
    const double u = std::hypot(rest.x - overlap.rest.x, rest.y - overlap.rest.y) / overlap.extent;
    if (u >= 1) continue;
    const double v = 1 - u * u;
    total += overlap.in_front * v * v;
  }
  return total;
}

std::size_t PuppetPlan::bytes() const noexcept {
  std::size_t total = sizeof(PuppetPlan) + pin_points.size() * sizeof(std::optional<Point>);
  for (const auto& part : parts) total += part.pose.bytes() + part.pins.size() * 8;
  return total;
}

std::shared_ptr<const PuppetMesh> cached_puppet_mesh(const PuppetCoverage& coverage, const PuppetMeshOptions& options,
                                                     PuppetCache& cache, std::string& problem) {
  const auto mesh_key = mix(mix(coverage.fingerprint, std::uint64_t(options.triangles)), options.expansion);
  auto mesh = cache.meshes.find(mesh_key);
  if (!mesh) {
    mesh = build_puppet_mesh(coverage, options, problem);
    if (mesh) cache.meshes.put(mesh_key, mesh);
  }
  return mesh;
}

ParallelRunner puppet_parallel_runner() noexcept {
  const auto run = [](void*, std::size_t count, std::size_t work, ParallelRunner::Task task, void* task_context) {
    parallel_work(count, work, [&](std::size_t index) { task(task_context, index); });
  };
  return {run, nullptr};
}

std::shared_ptr<const PuppetPlan> prepare_puppet(const PuppetIntent& intent, std::span<const PuppetSourcePart> parts,
                                                 PuppetCache& cache, const std::function<double(Point)>& stiffness,
                                                 const PuppetTime* time) {
  std::vector<PuppetPart> meshed;
  std::string problem;
  const PuppetMeshOptions options{intent.triangles, intent.expansion};
  for (const auto& source : parts) {
    const auto coverage_key = mix(mix(source.fingerprint, options.expansion), std::uint64_t(0xC0FE));
    auto coverage = cache.coverages.find(coverage_key);
    if (!coverage) {
      auto made = source.source ? puppet_coverage(source.source(), options.expansion) : std::nullopt;
      if (!made) continue;
      coverage = std::make_shared<const PuppetCoverage>(std::move(*made));
      cache.coverages.put(coverage_key, coverage);
    }
    std::string failed;
    if (auto mesh = cached_puppet_mesh(*coverage, options, cache, failed))
      meshed.push_back({source.owner, std::move(mesh), {}, {}, {}, {}, 0, {}, {}});
    else if (problem.empty())
      problem = std::move(failed);
  }
  return pose_puppet_parts(std::move(meshed), intent, cache, stiffness, time, {}, std::move(problem));
}

std::shared_ptr<const PuppetPlan> pose_puppet_parts(std::vector<PuppetPart> parts, const PuppetIntent& intent,
                                                    PuppetCache& cache, const std::function<double(Point)>& stiffness,
                                                    const PuppetTime* time, std::span<const std::size_t> placement,
                                                    std::string problem) {
  auto plan = std::make_shared<PuppetPlan>();
  plan->parts = std::move(parts);
  plan->problem = std::move(problem);
  plan->pin_points.resize(intent.pins.size());
  for (const auto& pin : intent.pins)
    if (pin.enabled && pin.type == PuppetPinType::overlap) plan->overlaps.push_back({pin.rest, pin.in_front, pin.extent});
  // Each pin goes to its placed part, else to the topmost mesh under it (a disabled one
  // too, so it shows there).
  for (std::size_t p = 0; p < intent.pins.size(); ++p) {
    const auto& pin = intent.pins[p];
    if (!placement.empty()) {
      if (p < placement.size() && placement[p] < plan->parts.size() &&
          puppet_pin_location(*plan->parts[placement[p]].mesh, pin.rest))
        plan->parts[placement[p]].pins.push_back(p);
      continue;
    }
    bool placed = false;
    for (auto part = plan->parts.rbegin(); part != plan->parts.rend() && !placed; ++part)
      if (part->mesh->locate(pin.rest)) part->pins.push_back(p), placed = true;
    for (auto part = plan->parts.rbegin(); part != plan->parts.rend() && !placed; ++part)
      if (puppet_pin_location(*part->mesh, pin.rest)) part->pins.push_back(p), placed = true;
    if (!placed && pin.enabled && plan->problem.empty())
      plan->problem = (pin.name.empty() ? std::string("A pin") : pin.name) + " is off the artwork";
  }
  std::uint64_t fingerprint = mix(std::uint64_t(intent.engine), std::uint64_t(intent.refinement));
  for (std::size_t index = 0; index < plan->parts.size(); ++index) {
    auto& part = plan->parts[index];
    // Field stiffness per triangle, quantized so an unchanged Field reuses the factor.
    std::vector<float> stiff;
    if (stiffness) {
      stiff.resize(part.mesh->triangles.size());
      for (std::size_t t = 0; t < stiff.size(); ++t) {
        const auto& v = part.mesh->triangles[t];
        const auto& m = part.mesh->rest;
        const double value = stiffness({(m[v[0]].x + m[v[1]].x + m[v[2]].x) / 3, (m[v[0]].y + m[v[1]].y + m[v[2]].y) / 3});
        stiff[t] = float(std::round(std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0) * 1024) / 1024);
      }
      if (std::ranges::all_of(stiff, [](float s) { return s == 0; })) stiff.clear();
    }
    plan->stiffness.resize(plan->parts.size());  // GAME-011: what the exporter stores
    plan->stiffness[index] = stiff;
    // The part's pose for pins and settings sampled at any frame.
    std::shared_ptr<const PuppetSystem> last_system;
    // The part's enabled pins at `at`, located on its mesh, as the solver takes them.
    const auto pins_at = [&](const PuppetIntent& at, std::uint64_t* hash) {
      std::vector<PuppetMeshPin> pins;
      for (const auto p : part.pins) {
        if (p >= at.pins.size()) continue;
        const auto& pin = at.pins[p];
        if (hash)
          *hash = mix(mix(mix(mix(mix(mix(*hash, pin.position.x), pin.position.y), pin.rotation), pin.scale),
                          mix(mix(std::uint64_t(pin.type) + 8 * pin.enabled, pin.rest.x), pin.rest.y)),
                      mix(mix(mix(0, pin.amount), pin.extent), pin.in_front));
        if (!pin.enabled) continue;
        pins.push_back({pin.type, *puppet_pin_location(*part.mesh, pin.rest), pin.rest, pin.position, pin.rotation, pin.scale,
                        pin.amount, pin.extent, pin.in_front});
      }
      return pins;
    };
    const auto solve = [&](const std::vector<PuppetMeshPin>& pins, const PuppetIntent& at, std::uint64_t* hash) {
      PuppetPose pose;
      pose.positions = part.mesh->rest;
      pose.linear.assign(part.mesh->rest.size(), {1, 0, 0, 1});
      if (pins.empty()) return pose;
      auto key = puppet_system_key(*part.mesh, pins, at.engine);
      for (const auto s : stiff) key = mix(key, std::uint64_t(std::bit_cast<std::uint32_t>(s)));
      if (hash) *hash = mix(*hash, key);
      auto system = cache.systems.find(key);
      if (!system) {
        system = build_puppet_system(part.mesh, pins, at.engine, stiff);
        if (!system) {
          if (plan->problem.empty()) plan->problem = "The Puppet mesh could not be solved";
          return pose;
        }
        cache.systems.put(key, system);
      }
      last_system = system;
      return solve_puppet(*system, pins, at.engine, at.refinement, puppet_parallel_runner());
    };
    fingerprint = mix(fingerprint, part.mesh->fingerprint);
    const auto pins = pins_at(intent, &fingerprint);
    part.pose = solve(pins, intent, &fingerprint);
    part.system = last_system;
    const auto spread_key = mix(part.mesh->fingerprint, std::uint64_t(0x5EED));
    part.spread = cache.reaches.find(spread_key);
    if (!part.spread) {
      part.spread = std::make_shared<const PuppetReach>(puppet_spread(*part.mesh));
      cache.reaches.put(spread_key, part.spread);
    }
    // Depth: each held (not Starch or Overlap) enabled pin's In Front, blended by nearness
    // along the mesh, so a limb stays at its pin's depth and passes over or under the rest.
    std::vector<std::size_t> holders;
    for (const auto p : part.pins)
      if (intent.pins[p].enabled && intent.pins[p].type != PuppetPinType::starch &&
          intent.pins[p].type != PuppetPinType::overlap)
        holders.push_back(p);
    std::vector<double> in_front;
    for (const auto p : holders) in_front.push_back(intent.pins[p].in_front);
    if (!holders.empty()) part.depth_base = in_front.front();
    if (puppet_depth_varies(in_front)) {
      std::vector<Point> rests;
      auto reach_key = mix(part.mesh->fingerprint, std::uint64_t(0xDE97));
      for (const auto p : holders) {
        rests.push_back(intent.pins[p].rest);
        reach_key = mix(mix(reach_key, intent.pins[p].rest.x), intent.pins[p].rest.y);
      }
      auto reach = cache.reaches.find(reach_key);
      if (!reach) {
        reach = std::make_shared<const PuppetReach>(puppet_reach(*part.mesh, rests));
        cache.reaches.put(reach_key, reach);
      }
      puppet_part_depth(*part.mesh, in_front, *reach, part.depth_base, part.depth);
    }
    puppet_part_order(*part.mesh, part.depth, part.depth_base, *part.spread, part.order);
    if (time && intent.jiggle > 0 && time->intent_at && time->world_at) {
      // Pins hold their surroundings: the swing fades in over a few mesh spacings.
      std::vector<double> freedom(part.mesh->rest.size(), 1.0);
      const double reach = 2.5 * part.mesh->spacing;
      for (std::size_t v = 0; v < freedom.size(); ++v)
        for (const auto p : part.pins)
          if (intent.pins[p].enabled && puppet_pin_places(intent.pins[p].type)) {
            const double d = std::hypot(part.mesh->rest[v].x - intent.pins[p].rest.x,
                                        part.mesh->rest[v].y - intent.pins[p].rest.y) / reach;
            freedom[v] = std::min(freedom[v], 1 - std::exp(-d * d));
          }
      const auto sample = [&](std::int64_t frame) {
        const auto at = time->intent_at(frame);
        auto pose = solve(pins_at(at, nullptr), at, nullptr);
        const auto world = time->world_at(frame);
        PuppetJiggleFrame result;
        result.target.reserve(pose.positions.size());
        for (const auto& p : pose.positions)
          result.target.push_back({world.a * p.x + world.c * p.y + world.tx, world.b * p.x + world.d * p.y + world.ty});
        result.frequency = at.jiggle_frequency;
        result.damping = at.jiggle_damping;
        return result;
      };
      const auto key = mix(mix(time->history, part.mesh->fingerprint), std::uint64_t(index));
      const auto world = cache.jiggle(time->puppet, index).positions(key, time->start, time->frame, time->fps, sample);
      const auto back = inverse(time->world_at(std::int64_t(std::floor(time->frame))));
      if (back && world.size() == part.pose.positions.size()) {
        for (std::size_t v = 0; v < world.size(); ++v) {
          const auto& w = world[v];
          const Point local{back->a * w.x + back->c * w.y + back->tx, back->b * w.x + back->d * w.y + back->ty};
          auto& target = part.pose.positions[v];
          const double swing = intent.jiggle * freedom[v];
          target = {target.x + (local.x - target.x) * swing, target.y + (local.y - target.y) * swing};
        }
        if (part.system) puppet_pose_linear(*part.system, part.pose);
        fingerprint = mix(mix(fingerprint, time->frame), intent.jiggle);
      }
    }
    std::vector<std::array<Point, 2>> held;
    puppet_hold_part(*part.mesh, pins, part.pose, held);
    for (const auto p : part.pins)
      plan->pin_points[p] = puppet_map_point(*part.mesh, part.pose, intent.pins[p].rest);
  }
  plan->fingerprint = fingerprint;
  return plan;
}
}  // namespace vecto::core

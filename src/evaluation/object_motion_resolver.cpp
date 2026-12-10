#include "object_motion_resolver.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace vecto::core {
namespace {

// Each owner, its ancestors and its artboard: everything whose tracks move its world.
std::vector<Uuid> transform_chain(const Document& document, std::span<const Uuid> owners) {
  std::vector<Uuid> chain;
  std::unordered_set<Uuid> seen;
  const auto add = [&](const Uuid& id) { if (seen.insert(id).second) chain.push_back(id); };
  for (const auto& owner : owners) {
    std::optional<Uuid> cursor = owner;
    for (std::size_t depth = 0; cursor && depth < 4096; ++depth) {
      if (seen.contains(*cursor)) break;
      add(*cursor);
      cursor = document.parent_of(*cursor);
    }
    if (const auto* board = document.owning_artboard(owner)) add(board->id);
  }
  return chain;
}

double seconds_per_frame(const Document& document, const Uuid& owner) {
  const auto* board = document.owning_artboard(owner);
  const double fps = board ? board->timeline.fps : document.timeline().fps;
  return fps > 0 ? 1.0 / fps : 1.0 / 24.0;
}

bool same_transform(const AffineTransform& x, const AffineTransform& y) noexcept {
  const auto close = [](double p, double q) { return std::abs(p - q) <= 1e-7 * (1 + std::abs(p) + std::abs(q)); };
  return close(x.a, y.a) && close(x.b, y.b) && close(x.c, y.c) && close(x.d, y.d) && close(x.tx, y.tx) &&
      close(x.ty, y.ty);
}

Point origin_of(const Document& document, const Uuid& owner) {
  const auto* transform = document.transform_of(owner);
  return transform ? transform->origin : Point{};
}

std::optional<ObjectMotion> from_documents(const Uuid& owner, AffineTransform world, Point origin, double spf,
                                           const auto& documents) {
  ObjectMotionProbes probes{{}, world, origin, spf};
  for (std::size_t i = 0; i < probes.around.size(); ++i) {
    const auto* document = documents[i];
    const auto sampled = document ? document->world_matrix(owner) : std::nullopt;
    if (!sampled) return std::nullopt;
    probes.around[i] = *sampled;
  }
  return object_motion_from_probes(probes);
}

}  // namespace

ObjectMotionResolver::ObjectMotionResolver(const Document& authored, const Document& evaluated, double frame,
                                           DynamicProbe dynamic)
    : authored_(authored), evaluated_(evaluated), frame_(frame), dynamic_(std::move(dynamic)) {}

void ObjectMotionResolver::prefetch(std::span<const Uuid> owners) const {
  const std::scoped_lock lock(mutex_);
  std::vector<Uuid> missing;
  for (const auto& owner : owners)
    if (!records_.contains(owner) && std::ranges::find(missing, owner) == missing.end()) missing.push_back(owner);
  if (!missing.empty()) compute(missing);
}

std::optional<ObjectMotion> ObjectMotionResolver::operator()(const Uuid& owner) const {
  const std::scoped_lock lock(mutex_);
  if (const auto found = records_.find(owner); found != records_.end()) return found->second;
  compute(std::span{&owner, 1});
  return records_[owner];
}

void ObjectMotionResolver::compute(std::span<const Uuid> owners) const {
  const auto chain = transform_chain(authored_, owners);
  // A graph can cross its authored pose while still moving. A current-pose match
  // cannot prove that its neighbouring poses are supplied by animation keys.
  const bool graph_driven = dynamic_ && authored_.has_node_graphs();
  std::vector<FrameDocument> keyed;
  keyed.reserve(kMotionProbeOffsets.size());
  for (const double offset : kMotionProbeOffsets) keyed.push_back(sampled_owners_at_frame(authored_, frame_ + offset, chain));
  const auto now = sampled_owners_at_frame(authored_, frame_, chain);
  std::array<const Document*, 4> keyed_documents{};
  for (std::size_t i = 0; i < keyed.size(); ++i) keyed_documents[i] = &keyed[i].document();
  std::optional<std::unordered_set<Uuid>> sampled_writes;  // written by graphs reading a Track Sample, found once
  for (const auto& owner : owners) {
    auto& record = records_[owner];
    const auto world = evaluated_.world_matrix(owner);
    if (!world) { record.reset(); continue; }
    const auto origin = origin_of(evaluated_, owner);
    const double spf = seconds_per_frame(evaluated_, owner);
    // Track and Stabilize tags and graphs reading a Track Sample (Link to Track) move objects by
    // footage samples: they keep moving through frames where their result happens to equal the
    // keyed pose (the capture or Reference Frame).
    const auto tracked = [&] {
      if (!sampled_writes) {
        const auto written = graph_track_sample_writes(authored_);
        sampled_writes.emplace(written.begin(), written.end());
      }
      for (std::optional<Uuid> at = owner; at; at = authored_.parent_of(*at)) {
        if (sampled_writes->contains(*at)) return true;
        if (const auto* stack = authored_.object_constraints.find(*at))
          if (std::ranges::any_of(stack->tags, [](const auto& tag) { return tag.enabled && constraint_kind_follows_tracks(tag.kind); }))
            return true;
      }
      return false;
    };
    if (const auto animated = now->world_matrix(owner); animated && same_transform(*animated, *world) &&
        !graph_driven && !(dynamic_ && tracked())) {
      record = from_documents(owner, *world, origin, spf, keyed_documents);
      continue;
    }
    if (!dynamic_) { record.reset(); continue; }
    if (!dynamic_probes_) {
      dynamic_probes_.emplace();
      for (std::size_t i = 0; i < kMotionProbeOffsets.size(); ++i) (*dynamic_probes_)[i] = dynamic_(frame_ + kMotionProbeOffsets[i]);
    }
    std::array<const Document*, 4> dynamic_documents{};
    for (std::size_t i = 0; i < dynamic_documents.size(); ++i) dynamic_documents[i] = (*dynamic_probes_)[i].get();
    record = from_documents(owner, *world, origin, spf, dynamic_documents);
    if (record) record->keyed = false;
  }
}

std::optional<AffineTransform> ObjectMotionResolver::world_at(const Uuid& owner, double frame) const {
  const auto record = (*this)(owner);
  if (!record) return std::nullopt;
  if (record->keyed) return keyed_world_at(authored_, owner, frame);
  const std::scoped_lock lock(mutex_);
  auto& probe = dynamic_frames_[frame];
  if (!probe && dynamic_) probe = dynamic_(frame);
  return probe ? probe->world_matrix(owner) : std::nullopt;
}

std::optional<AffineTransform> keyed_world_at(const Document& authored, const Uuid& owner, double frame) {
  const std::array owners{owner};
  const auto sampled = sampled_owners_at_frame(authored, frame, transform_chain(authored, owners));
  return sampled->world_matrix(owner);
}

std::optional<ObjectMotion> animated_object_motion(const Document& authored, const Uuid& owner, double frame) {
  const std::array owners{owner};
  const auto chain = transform_chain(authored, owners);
  const auto now = sampled_owners_at_frame(authored, frame, chain);
  const auto world = now->world_matrix(owner);
  if (!world) return std::nullopt;
  std::vector<FrameDocument> keyed;
  keyed.reserve(kMotionProbeOffsets.size());
  for (const double offset : kMotionProbeOffsets) keyed.push_back(sampled_owners_at_frame(authored, frame + offset, chain));
  std::array<const Document*, 4> documents{};
  for (std::size_t i = 0; i < keyed.size(); ++i) documents[i] = &keyed[i].document();
  return from_documents(owner, *world, origin_of(*now, owner), seconds_per_frame(authored, owner), documents);
}

PhysicsPose extrapolate_physics_pose(const PhysicsPose& pose, double seconds) noexcept {
  auto result = pose;
  const double degrees = pose.angular_velocity * seconds + 0.5 * pose.angular_acceleration * seconds * seconds;
  const double turn = degrees * std::numbers::pi / 180.0, c = std::cos(turn), s = std::sin(turn);
  const auto& m = pose.artboard_matrix;
  // The pose turns about its translation point, matching the solver's body origin.
  result.artboard_matrix = {c * m.a - s * m.b, s * m.a + c * m.b, c * m.c - s * m.d, s * m.c + c * m.d,
                            m.tx + pose.velocity.x * seconds + 0.5 * pose.acceleration.x * seconds * seconds,
                            m.ty + pose.velocity.y * seconds + 0.5 * pose.acceleration.y * seconds * seconds};
  result.rotation_delta_degrees += degrees;
  return result;
}

}  // namespace vecto::core

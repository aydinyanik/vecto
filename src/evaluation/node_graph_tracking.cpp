#include "vecto/core/node_graph_tracking.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_stabilization.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
constexpr double kGraphLimit = 100000;
// Surface corners feed Corner Pin coordinates, whose range is +-1e6 (corner_pin.hpp): artwork with
// large internal units at a small scale lies far out in its own local space.
constexpr double kSurfaceCornerLimit = 1000000;

// The space transform.position lives in: the owner's world without its own local transform, so
// a zero offset puts the owner's origin (pivot) exactly on the converted point.
std::optional<AffineTransform> position_space(const Document& doc, const Uuid& owner) {
  const auto world = doc.world_matrix(owner);
  const auto* transform = doc.transform_of(owner);
  if (!world || !transform) return std::nullopt;
  TransformIntent local;
  local.position = transform->position; local.rotation = transform->rotation;
  local.scale = transform->scale; local.origin = transform->origin; local.affine = transform->affine;
  const auto local_inverse = inverse(affine_from(local));
  if (!local_inverse) return std::nullopt;
  return compose(*world, *local_inverse);
}

Point clamped(Point p) {
  const auto limit = [](double v) { return std::isfinite(v) ? std::clamp(v, -kGraphLimit, kGraphLimit) : 0.0; };
  return {limit(p.x), limit(p.y)};
}
}  // namespace

bool graph_is_track_sample(PropertyGraphNodeKind kind) noexcept { return graph_node_family(kind) == K::track_sample; }
bool graph_is_surface_sample(PropertyGraphNodeKind kind) noexcept { return graph_node_family(kind) == K::surface_sample; }
bool graph_samples_track(PropertyGraphNodeKind kind) noexcept {
  return graph_is_track_sample(kind) || graph_is_surface_sample(kind) || kind == K::surface_stabilize ||
         graph_node_family(kind) == K::landmark_sample;
}

PropertyGraphNodeKind surface_sample_kind(TrackSampleSpace space) noexcept {
  switch (space) {
    case TrackSampleSpace::destination_parent: return K::surface_sample;
    case TrackSampleSpace::destination_local: return K::surface_sample_local;
    case TrackSampleSpace::artboard: return K::surface_sample_artboard;
    case TrackSampleSpace::footage_local: return K::surface_sample_footage;
    case TrackSampleSpace::source_pixels: return K::surface_sample_source;
  }
  return K::surface_sample_local;
}

PropertyGraphNodeKind track_sample_kind(TrackSampleSpace space) noexcept {
  switch (space) {
    case TrackSampleSpace::destination_parent: return K::track_sample;
    case TrackSampleSpace::destination_local: return K::track_sample_local;
    case TrackSampleSpace::artboard: return K::track_sample_artboard;
    case TrackSampleSpace::footage_local: return K::track_sample_footage;
    case TrackSampleSpace::source_pixels: return K::track_sample_source;
  }
  return K::track_sample;
}

std::optional<TrackSampleSpace> track_sample_space(PropertyGraphNodeKind kind) noexcept {
  switch (kind) {
    case K::track_sample: return TrackSampleSpace::destination_parent;
    case K::track_sample_local: return TrackSampleSpace::destination_local;
    case K::track_sample_artboard: return TrackSampleSpace::artboard;
    case K::track_sample_footage: return TrackSampleSpace::footage_local;
    case K::track_sample_source: return TrackSampleSpace::source_pixels;
    case K::surface_sample: return TrackSampleSpace::destination_parent;
    case K::surface_sample_local: return TrackSampleSpace::destination_local;
    case K::surface_sample_artboard: return TrackSampleSpace::artboard;
    case K::surface_sample_footage: return TrackSampleSpace::footage_local;
    case K::surface_sample_source: return TrackSampleSpace::source_pixels;
    default: return std::nullopt;
  }
}

std::string_view track_sample_space_label(TrackSampleSpace space) noexcept { return graph_mode_label(track_sample_kind(space)); }

std::vector<GraphWriteProperty> graph_track_sample_outputs() {
  using T = AnimationValueType;
  return {{std::string(kTrackSamplePosition), "Position", -kGraphLimit, kGraphLimit, T::number, "position.y", "Track"},
          {std::string(kTrackSampleValid), "Valid", 0, 1, T::boolean, {}, "Track"},
          {std::string(kTrackSampleQuality), "Quality", 0, 1, T::number, {}, "Track"}};
}

std::vector<GraphWriteProperty> graph_surface_sample_outputs() {
  using T = AnimationValueType;
  constexpr std::array<std::string_view, 4> labels{"Top Left", "Top Right", "Bottom Right", "Bottom Left"};
  std::vector<GraphWriteProperty> outputs;
  for (std::size_t i = 0; i < 4; ++i)
    outputs.push_back({std::string(kSurfaceSampleCorners[i]), std::string(labels[i]), -kSurfaceCornerLimit, kSurfaceCornerLimit, T::number,
                       std::string(kSurfaceSampleCorners[i]) + ".y", "Surface"});
  outputs.push_back({std::string(kTrackSampleValid), "Valid", 0, 1, T::boolean, {}, "Surface"});
  outputs.push_back({std::string(kTrackSampleQuality), "Quality", 0, 1, T::number, {}, "Surface"});
  // The tracker's known lens in the node's space (a Corner Pin's lens: interior points follow it).
  outputs.push_back({std::string(kSurfaceSampleLensCenter), "Lens Center", -kSurfaceCornerLimit, kSurfaceCornerLimit, T::number,
                     std::string(kSurfaceSampleLensCenter) + ".y", "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensFocal), "Lens Focal", 0, kSurfaceCornerLimit, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensK1), "Lens K1", -kTrackingLensCoefficientLimit, kTrackingLensCoefficientLimit, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensK2), "Lens K2", -kTrackingLensCoefficientLimit, kTrackingLensCoefficientLimit, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensAspect), "Lens Aspect", kTrackingLensAspectMin, kTrackingLensAspectMax, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensSkew), "Lens Skew", -kTrackingLensSkewLimit, kTrackingLensSkewLimit, T::number, {}, "Surface"});
  // TRACK-004: the rest of the shared lens model (the camera's: Lens Model, K3 and the tangential pair).
  outputs.push_back({std::string(kSurfaceSampleLensModel), "Lens Model", 0, 0, T::text, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensK3), "Lens K3", -kTrackingLensCoefficientLimit, kTrackingLensCoefficientLimit, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensP1), "Lens P1", -kLensTangentialLimit, kLensTangentialLimit, T::number, {}, "Surface"});
  outputs.push_back({std::string(kSurfaceSampleLensP2), "Lens P2", -kLensTangentialLimit, kLensTangentialLimit, T::number, {}, "Surface"});
  return outputs;
}

std::vector<GraphWriteProperty> graph_surface_stabilize_outputs() {
  using T = AnimationValueType;
  constexpr std::array<std::string_view, 4> labels{"Top Left", "Top Right", "Bottom Right", "Bottom Left"};
  std::vector<GraphWriteProperty> outputs;
  for (std::size_t i = 0; i < 4; ++i)
    outputs.push_back({std::string(kSurfaceSampleCorners[i]), std::string(labels[i]), -kSurfaceCornerLimit, kSurfaceCornerLimit, T::number,
                       std::string(kSurfaceSampleCorners[i]) + ".y", "Stabilize"});
  outputs.push_back({std::string(kTrackSampleValid), "Valid", 0, 1, T::boolean, {}, "Stabilize"});
  outputs.push_back({std::string(kSurfaceStabilizeAutoScale), "Auto Scale", 1, 10, T::number, {}, "Stabilize"});
  return outputs;
}

std::string graph_track_scope(const Uuid& track) {
  return track.empty() ? std::string{} : std::string(kTrackingTrackPrefix) + track.text() + ".";
}

bool valid_graph_track_scope(std::string_view scope) noexcept {
  if (scope.empty()) return true;
  if (!scope.starts_with(kTrackingTrackPrefix) || !scope.ends_with('.')) return false;
  return is_uuid_v7(scope.substr(kTrackingTrackPrefix.size(), scope.size() - kTrackingTrackPrefix.size() - 1));
}

std::optional<TrackRef> graph_track_of(const PropertyGraphNode& node) {
  if (!graph_samples_track(node.kind)) return std::nullopt;
  TrackRef ref;
  if (node.reference.absolute) ref.tracker = node.reference.target;
  if (!node.scope.empty() && valid_graph_track_scope(node.scope))
    ref.track = Uuid{std::string_view(node.scope).substr(kTrackingTrackPrefix.size(), node.scope.size() - kTrackingTrackPrefix.size() - 1)};
  return ref;
}

void set_graph_track(PropertyGraphNode& node, const std::optional<TrackRef>& ref) {
  node.reference = {true, ref ? ref->tracker : Uuid{}, {}};
  node.scope = ref ? graph_track_scope(ref->track) : std::string{};
}

namespace {
std::optional<PropertyGraphNode> sample_node(const Document& doc, const Uuid& track, Point position, bool surface) {
  if (track.empty()) return std::nullopt;
  for (const auto& tracker : doc.motion_tracking.all()) {
    const auto* point = tracker.points.find(track);
    if (!point || (surface && !point->surface)) continue;
    PropertyGraphNode node;
    node.id = make_uuid_v7();
    node.kind = surface ? K::surface_sample_local : K::track_sample;
    node.position = position;
    node.input_values = graph_input_defaults(node.kind);
    node.inputs.resize(std::max<std::size_t>(node.inputs.size(), graph_node_type(node.kind)->input_count));
    node.input_outputs.resize(node.inputs.size());
    node.name = point->name;
    set_graph_track(node, TrackRef{tracker.owner, track});
    return node;
  }
  return std::nullopt;
}
}  // namespace

std::optional<PropertyGraphNode> graph_track_sample_node(const Document& doc, const Uuid& track, Point position) {
  return sample_node(doc, track, position, false);
}
std::optional<PropertyGraphNode> graph_surface_sample_node(const Document& doc, const Uuid& track, Point position) {
  return sample_node(doc, track, position, true);
}

namespace {
// Whether `visit` accepts a Track Sample of any object graph or Node Group definition, stopping at
// the first. Allocation-free: Document::mark_unrendered_changed (noexcept) calls it on tracker edits.
template <class Visit>
bool any_track_sample(const Document& doc, const Visit& visit) noexcept {
  const auto in = [&](const NodeGraphTag& graph) {
    // A Solved Camera Sample (TRACK-003) reads its tracker's camera solve like a Track Sample reads tracks.
    return std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
      return (graph_samples_track(node.kind) || node.kind == K::solved_camera_sample) && visit(node);
    });
  };
  const auto object = [&](const auto& self, const Uuid& id) -> bool {
    const auto* found = doc.object_of(id);
    return found && (std::ranges::any_of(found->node_graphs, in) ||
                     std::ranges::any_of(found->children, [&](const Uuid& child) { return self(self, child); }));
  };
  if (doc.has_node_graphs())
    for (const auto& board : doc.artboards())
      for (const auto& child : board.children)
        if (object(object, child)) return true;
  return std::ranges::any_of(doc.node_groups(), in);
}
}  // namespace

bool graph_samples_tracker(const Document& doc, const std::vector<Uuid>& trackers) noexcept {
  return any_track_sample(doc, [&](const PropertyGraphNode& node) {
    return node.reference.absolute && std::ranges::find(trackers, node.reference.target) != trackers.end();
  });
}

std::vector<Uuid> graph_sampled_tracks(const Document& doc, const Uuid& tracker) {
  std::vector<Uuid> tracks;
  bool failed{};
  (void)any_track_sample(doc, [&](const PropertyGraphNode& node) noexcept {
    try {
      if (const auto ref = graph_track_of(node); ref && ref->tracker == tracker && !ref->track.empty()) tracks.push_back(ref->track);
    } catch (...) { failed = true; }
    return failed;  // visit every node (stops only on an allocation failure)
  });
  if (failed) throw std::bad_alloc();
  return tracks;
}

std::vector<Uuid> graph_track_sample_writes(const Document& doc) {
  std::vector<Uuid> written;
  if (!doc.has_node_graphs()) return written;
  constexpr int kDepth = 16;  // nested Node Group placements followed
  const auto inner = [&](const PropertyGraphNode& node, int depth) {
    return node.kind == K::group && depth < kDepth ? doc.find_node_group(node.group_definition) : nullptr;
  };
  const auto samples = [&](const auto& self, const NodeGraphTag& graph, int depth) -> bool {
    return std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
      if (graph_samples_track(node.kind) || node.kind == K::solved_camera_sample) return true;
      const auto* group = inner(node, depth);
      return group && self(self, *group, depth + 1);
    });
  };
  const auto writes = [&](const auto& self, const Uuid& owner, const NodeGraphTag& graph, int depth) -> void {
    for (const auto& node : graph.nodes) {
      if (node.kind == K::write_property) {
        if (const auto target = resolve_graph_reference(doc, owner, node.reference)) written.push_back(*target);
      } else if (const auto* group = inner(node, depth)) {
        self(self, owner, *group, depth + 1);
      }
    }
  };
  for (const auto& owner : graph_objects(doc))
    for (const auto& attached : doc.object_of(owner)->node_graphs) {
      if (!attached.enabled) continue;
      const auto* graph = graph_instance_source(doc, attached);
      if (graph && samples(samples, *graph, 0)) writes(writes, owner, *graph, 0);
    }
  return written;
}

void remap_copied_graph_tracks(Document& copy, const Document& source, const std::unordered_map<std::string, Uuid>& cloned) {
  std::unordered_map<Uuid, Uuid> renewed;  // old track -> the copied tracker's track
  std::unordered_set<Uuid> copies;
  for (const auto& [from, to] : cloned) {
    const auto* original = source.motion_tracking.find(Uuid{from});
    const auto* copied = original ? copy.motion_tracking.find(to) : nullptr;
    if (!copied || copied->points.size() != original->points.size()) continue;
    copies.insert(to);
    for (std::size_t i = 0; i < original->points.size(); ++i) renewed.emplace(original->points[i].id, copied->points[i].id);
  }
  if (copies.empty() || !copy.has_node_graphs()) return;
  for (const auto& owner : graph_objects(copy)) {
    auto* object = copy.mutable_object_of(owner);
    if (!object) continue;
    for (auto& graph : object->node_graphs)
      for (auto& node : graph.nodes) {
        const auto ref = graph_track_of(node);
        if (!ref || !copies.contains(ref->tracker)) continue;
        if (const auto found = renewed.find(ref->track); found != renewed.end()) set_graph_track(node, TrackRef{ref->tracker, found->second});
      }
  }
}

struct GraphTrackSampler::State final {
  State(const Document& sampled, double frame, const Document* authored, bool final_quality, std::optional<double> shutter)
      : doc(sampled), lookup(sampled, frame, authored, final_quality, shutter) {}
  struct Result final {
    std::optional<Sample> sample;
    std::string error;
  };
  const Document& doc;
  TrackConstraintLookup lookup;
  std::unordered_map<std::string, Result> results;  // Surface Samples: node, owner, Hold and placements
  struct PointKey final {
    std::uint32_t node{}, owner{};
    bool hold{}, solved{};
    friend bool operator==(const PointKey&, const PointKey&) = default;
  };
  struct PointHash final {
    std::size_t operator()(const PointKey& key) const noexcept {
      return (std::size_t{key.node} * 0x9e3779b97f4a7c15ull) ^ (std::size_t{key.owner} << 2) ^ std::size_t{key.hold} ^ (std::size_t{key.solved} << 1);
    }
  };
  std::unordered_map<PointKey, Result, PointHash> point_results;  // Track Samples: node, owner, Hold and Solved Point
  // The sampled document's footage world matrices, and their stabilized form, per footage.
  struct FootageWorld final {
    std::optional<AffineTransform> world, stabilized;
    std::string unsupported;
    bool stabilized_known{};
  };
  std::unordered_map<Uuid, FootageWorld> footage_worlds;
};

GraphTrackSampler::GraphTrackSampler(const Document& sampled, double frame, const Document* authored, bool final_quality,
                                     std::optional<double> shutter_center)
    : state_(std::make_unique<State>(sampled, frame, authored, final_quality, shutter_center)) {}
GraphTrackSampler::~GraphTrackSampler() = default;
TrackConstraintLookup& GraphTrackSampler::lookup() noexcept { return state_->lookup; }

std::vector<Uuid> GraphTrackSampler::placement_chain(const PropertyGraphNode& node, const Uuid& owner) const {
  std::vector<Uuid> chain;
  const auto ref = graph_track_of(node);
  const auto space = track_sample_space(node.kind);
  if (!ref || !space || ref->tracker.empty() || *space == TrackSampleSpace::source_pixels || *space == TrackSampleSpace::footage_local)
    return chain;
  const auto& doc = state_->doc;
  const auto ancestors = [&](std::optional<Uuid> at) {
    for (std::size_t depth = 0; at && depth < 4096; at = doc.parent_of(*at), ++depth) chain.push_back(*at);
  };
  if (const auto footage = state_->lookup.footage(ref->tracker); !footage.empty()) ancestors(footage);
  // An owner the track's footage carries fails structurally in sample() with its own problem.
  if (owner == ref->tracker || std::ranges::find(chain, owner) != chain.end()) return {};
  if (*space == TrackSampleSpace::destination_parent) ancestors(doc.parent_of(owner));
  else if (*space == TrackSampleSpace::destination_local) ancestors(owner);
  return chain;
}

std::optional<GraphTrackSampler::Sample> GraphTrackSampler::sample(const PropertyGraphNode& node, const Uuid& owner, bool hold,
                                                                   std::string& error, const Document* placement,
                                                                   const std::array<Point, 4>* uv, bool solved_point) {
  auto& s = *state_;
  const bool surface = graph_is_surface_sample(node.kind);
  const auto& placements = uv ? *uv : kSurfaceUnitCorners;
  // One result per node, owner and Hold (a Surface Sample's placements too) per sampler.
  State::Result* cached{};
  if (surface) {
    auto key = node.id.text() + ':' + owner.text() + (hold ? ":h" : ":-");
    // Preserve every placement bit; decimal formatting merges nearby coordinates.
    for (const auto& p : placements) {
      for (const double coordinate : {p.x, p.y}) {
        const auto bytes = std::bit_cast<std::array<char, sizeof(double)>>(coordinate);
        key.append(bytes.data(), bytes.size());
      }
    }
    const auto [at, inserted] = s.results.try_emplace(std::move(key));
    if (!inserted) { error = at->second.error; return at->second.sample; }
    cached = &at->second;
  } else {
    const auto [at, inserted] = s.point_results.try_emplace(State::PointKey{node.id.handle(), owner.handle(), hold, solved_point});
    if (!inserted) { error = at->second.error; return at->second.sample; }
    cached = &at->second;
  }
  auto& result = *cached;
  const auto fail = [&](std::string text) -> std::optional<Sample> {
    result.error = error = std::move(text);
    return std::nullopt;
  };
  const auto ref = graph_track_of(node);
  const auto space = track_sample_space(node.kind);
  if (!ref || !space) return fail("Pick a track");
  // No track picked yet: a pending link, not a failure. Valid is off, so a link writes its
  // incoming value (no problem badge); the controls ask for a track.
  if (ref->tracker.empty() || ref->track.empty()) {
    result.sample = Sample{{}, false, 0, true};
    return result.sample;
  }
  const auto& doc = s.doc;
  const auto* tracker = doc.motion_tracking.find(ref->tracker);
  if (!tracker) return fail(doc.contains_node(ref->tracker) ? "The Track Sample's source is not a Motion Tracker"
                                                            : "The Motion Tracker was deleted: pick another track");
  // A track never drives its own tracker or the footage carrying it (or the footage's ancestors).
  const auto footage = doc.motion_tracking.footage(ref->tracker);
  if (owner == ref->tracker) return fail("A track cannot drive its own Motion Tracker (cycle)");
  for (auto at = footage.empty() ? std::nullopt : std::optional{footage}; at; at = doc.parent_of(*at))
    if (*at == owner) return fail("A track cannot drive its own footage or a group holding it (cycle)");
  ConstraintTarget target;
  target.object = ref->tracker;
  target.track = ConstraintTrackRef{ref->track, {}};
  const auto* track = tracker->points.find(ref->track);
  if (surface && track && !track->surface)
    return fail("\"" + track->name + "\" is a point track: pick a surface track");
  TrackCorners quad{};
  auto now = s.lookup.sample(target, hold, surface ? &quad : nullptr, !surface && solved_point);
  if (!now.problem.empty()) return fail(now.problem);
  Sample sample;
  sample.valid = now.valid;
  sample.quality = now.valid && !now.held ? std::clamp(now.quality, 0.0, 1.0) : 0.0;
  Point source = now.source;
  if (!now.valid) {
    // Ordinary loss: a finite placeholder, the nearest valid sample of the interval, else the seed
    // (a surface: its first key's corners).
    if (const auto held = s.lookup.sample(target, true, surface ? &quad : nullptr, !surface && solved_point); held.valid) source = held.source;
    else if (track) {
      source = {track->seed.x + track->attach.x, track->seed.y + track->attach.y};
      if (surface && !track->anchors.empty()) quad = track->anchors.front().corners;
    }
  }
  // The placements on the plane, in source pixels (the homography of this frame's corners, in the
  // lens's ideal domain when the tracker knows its lens, mapped back through it).
  std::array<Point, 4> placed_corners{};
  bool placeable = true;
  const auto& lens = tracker->lens;
  // The lens frame (principal point and one focal length along each axis), converted with the corners.
  std::array<Point, 3> lens_frame{lens.center, {lens.center.x + lens.focal, lens.center.y}, {lens.center.x, lens.center.y + lens.focal}};
  if (surface) {
    for (std::size_t i = 0; i < 4 && placeable; ++i) {
      const auto mapped = surface_point(quad, placements[i], lens);
      placeable = mapped.has_value();
      if (mapped) placed_corners[i] = *mapped;
    }
  }
  // Source pixels -> footage local -> artboard -> the destination's space. A conversion domain
  // miss (no footage size yet, a singular placement) is an ordinary loss with a finite payload.
  Point converted = source;
  bool converts = placeable;
  const auto apply = [&](const std::optional<AffineTransform>& matrix, bool invert) {
    if (!converts || !matrix) { converts = false; return; }
    const auto inverted = invert ? inverse(*matrix) : std::optional{*matrix};
    if (!inverted) { converts = false; return; }
    converted = transform_point(*inverted, converted);
    for (auto& corner : placed_corners) corner = transform_point(*inverted, corner);
    for (auto& point : lens_frame) point = transform_point(*inverted, point);
  };
  if (*space != TrackSampleSpace::source_pixels) {
    if (const auto local = s.lookup.to_local(ref->tracker, source)) converted = *local;
    else converts = false;
    for (auto& corner : placed_corners)
      if (const auto local = converts ? s.lookup.to_local(ref->tracker, corner) : std::nullopt) corner = *local;
    for (auto& point : lens_frame)
      if (const auto local = converts ? s.lookup.to_local(ref->tracker, point) : std::nullopt) point = *local;
    const auto& placed = placement ? *placement : doc;
    if (*space != TrackSampleSpace::footage_local) {
      // A perspective-stabilized footage's placement includes its plate warp (tracking_plate_warp.hpp),
      // from this pass's writes of the stabilizing pin; an owner inside the footage is not warped by
      // the footage's effects, so it converts through the warp too.
      const auto& plate = s.lookup.plate_warp(ref->tracker, &placed);
      if (!plate.problem.empty()) return fail(plate.problem);
      if (plate.warp && converts) {
        if (surface && tracking_lens_active(lens))
          return fail("A Surface Sample with a known lens cannot follow perspective-stabilized footage");
        const auto warp = [&](Point& p) {
          if (const auto shown = converts ? plate.to_displayed(p) : std::nullopt) p = *shown;
          else converts = false;
        };
        warp(converted);
        for (auto& corner : placed_corners) warp(corner);
      }
      // Stabilized footage: the plate the pass moves later (an owner inside the footage moves with it).
      const auto footage_id = s.lookup.footage(ref->tracker);
      // The unplaced document's results are shared by every sample of this sampler.
      State::FootageWorld unshared;
      auto& footage_world = placement ? unshared : s.footage_worlds.try_emplace(footage_id).first->second;
      if (placement || !footage_world.world) footage_world.world = placed.world_matrix(footage_id);
      auto world = footage_world.world;
      bool inside{};
      for (auto at = doc.parent_of(owner); at && !inside; at = doc.parent_of(*at)) inside = *at == footage_id;
      if (world && !inside) {
        if (!footage_world.stabilized_known) {
          const auto delta = stabilize_graph_delta(s.lookup, footage_id, *world, footage_world.unsupported);
          if (footage_world.unsupported.empty()) footage_world.stabilized = compose(delta, *world);
          footage_world.stabilized_known = true;
        }
        if (!footage_world.unsupported.empty()) return fail(footage_world.unsupported);
        world = footage_world.stabilized;
      }
      apply(world, false);
    }
    if (*space == TrackSampleSpace::destination_parent) apply(position_space(placed, owner), true);
    else if (*space == TrackSampleSpace::destination_local) apply(placed.world_matrix(owner), true);
  }
  // Whole-tuple validation: a corner beyond the coordinate limit misses the domain for all four.
  if (surface && converts)
    for (const auto& corner : placed_corners)
      converts = converts && std::isfinite(corner.x) && std::isfinite(corner.y) &&
                 std::abs(corner.x) <= kSurfaceCornerLimit && std::abs(corner.y) <= kSurfaceCornerLimit;
  if (!converts) {
    sample.valid = false;
    sample.quality = 0;
    sample.converted = false;
    converted = Point{};
    placed_corners = {};
  }
  sample.position = clamped(converted);
  sample.corners = placed_corners;
  if (surface && converts && tracking_lens_active(lens)) {
    // The conversion's full linear part (any affine footage -> node map, e.g. non-uniformly scaled
    // artwork): radial distortion commutes with its rotation, so P = sqrt(M M^T) is exact, and the
    // tangential vector (p2, p1) turns with its orthogonal factor (tracking_lens_through). A lens the
    // conversion cannot carry leaves the lens sockets at the pinhole lens; position and corners stay.
    const Point ex{lens_frame[1].x - lens_frame[0].x, lens_frame[1].y - lens_frame[0].y};
    const Point ey{lens_frame[2].x - lens_frame[0].x, lens_frame[2].y - lens_frame[0].y};
    const auto through = tracking_lens_through(lens, lens_frame[0], ex, ey);
    if (through && through->focal >= kTrackingLensFocalMin && through->focal <= kTrackingLensFocalMax &&
        through->aspect >= kTrackingLensAspectMin && through->aspect <= kTrackingLensAspectMax &&
        std::abs(through->skew) <= kTrackingLensSkewLimit && std::abs(lens_frame[0].x) <= kSurfaceCornerLimit &&
        std::abs(lens_frame[0].y) <= kSurfaceCornerLimit) {
      sample.lens_center = through->center; sample.lens_focal = through->focal; sample.lens_k1 = lens.k1; sample.lens_k2 = lens.k2;
      sample.lens_aspect = through->aspect; sample.lens_skew = through->skew;
      sample.lens_model = lens.model; sample.lens_k3 = lens.k3; sample.lens_p1 = through->p1; sample.lens_p2 = through->p2;
    } else sample.lens_unusable = true;
  }
  result.sample = sample;
  return sample;
}

}  // namespace vecto::core

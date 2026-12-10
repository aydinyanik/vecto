#pragma once
// Track Sample (docs/features/motion-tracking.md 6.3-6.5): a graph query node reading one track
// of a Motion Tracker. Its reference names the tracker (absolute) and its scope the track
// ("tracking.track.<id>."): a structural source that UI selection never retargets. Outputs:
// Position (Vec2D), Valid (Boolean) and Quality (Number 0-1, the tracker's diagnostic match
// score; not a probability). The mode is the Position's coordinate space; Hold and Solved Point are
// its Boolean inputs (animatable through the ordinary graph-parameter path, Step). Solved Point is
// the Track constraint's Use Solved Point (solved_track_source, the same lookup): the track's landmark
// reprojected through the solved camera, valid where the track is lost or off the frame; without a
// solved camera or landmark the tracked sample is followed.
//
// Sampling is the Track constraint's (TrackConstraintLookup): the footage's own frame
// correspondence (trim, speed, reverse, Time Remap, duplicate removal, interpolated retime
// frames, pending cadence), keys authoritative, lost or Enabled-off frames are ordinary losses,
// Hold = the nearest valid sample of the same tracked interval. Coordinates use the animated,
// pre-constraint placements of the footage and of the graph owner's chain, including transforms
// that graph writes of the same pass give them (the evaluator runs those writers first; a writer
// that depends on the sample itself is a cycle); no final-scene or native-bound read. Per
// evaluation pass each tracker resolves once and a node costs O(log runs) of its own track,
// whatever the tracker holds.
//
// No track picked yet (an empty reference) is pending, not a failure: Valid = false, Position
// (0, 0), no problem. Ordinary loss: Valid = false and a finite Position (the nearest valid
// sample of the interval when one exists, else the track's seed). A conversion domain miss (the
// footage size not known yet, a singular placement) is a loss with Position (0, 0); Link to Track
// keeps its Offset then. Structural failures (a deleted track or tracker, tracker outside a
// video, a mismatched plate, an owner the track's footage carries, a cycle) fail the node with a
// problem text: dependent writes fail, unrelated branches continue.
//
// Surface Sample (TRACK-002; spec 6.3, 8.1) is the planar form: its scope names a surface track,
// its mode is the same coordinate space, and its inputs are Hold plus four placement UVs (Vec2D,
// surface UV where the unit square is the surface's corner quad; unconnected = the unit corners).
// Outputs: Top Left .. Bottom Left (Vec2D; the placements mapped through the frame's surface
// homography, then converted like Position: one affine map, so the quad stays projective), Valid
// and Quality. Ordinary loss gives Valid = false and finite corners of the nearest valid sample
// of the interval (else the surface's first key); a corner beyond the graph limit is a domain miss
// for the whole tuple (never one clamped corner). A point track is a structural failure.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/track_ref.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
class TrackConstraintLookup;
struct GraphWriteProperty;

// The Position's coordinate space (one graph mode each).
enum class TrackSampleSpace : std::uint8_t { destination_parent, destination_local, artboard, footage_local, source_pixels };
[[nodiscard]] bool graph_is_track_sample(PropertyGraphNodeKind) noexcept;
[[nodiscard]] PropertyGraphNodeKind track_sample_kind(TrackSampleSpace) noexcept;
[[nodiscard]] std::optional<TrackSampleSpace> track_sample_space(PropertyGraphNodeKind) noexcept;
[[nodiscard]] std::string_view track_sample_space_label(TrackSampleSpace) noexcept;

// Surface Sample: the same spaces; Track Sample or Surface Sample (a node that reads a track).
[[nodiscard]] bool graph_is_surface_sample(PropertyGraphNodeKind) noexcept;
[[nodiscard]] bool graph_samples_track(PropertyGraphNodeKind) noexcept;
[[nodiscard]] PropertyGraphNodeKind surface_sample_kind(TrackSampleSpace) noexcept;
inline constexpr std::array<std::string_view, 4> kSurfaceSampleCorners{"top_left", "top_right", "bottom_right", "bottom_left"};
inline constexpr std::string_view kSurfaceSampleLensCenter = "lens_center", kSurfaceSampleLensFocal = "lens_focal",
    kSurfaceSampleLensK1 = "lens_k1", kSurfaceSampleLensK2 = "lens_k2", kSurfaceSampleLensAspect = "lens_aspect",
    kSurfaceSampleLensSkew = "lens_skew", kSurfaceSampleLensModel = "lens_model", kSurfaceSampleLensK3 = "lens_k3",
    kSurfaceSampleLensP1 = "lens_p1", kSurfaceSampleLensP2 = "lens_p2";
inline constexpr std::array<Point, 4> kSurfaceUnitCorners{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
[[nodiscard]] std::vector<GraphWriteProperty> graph_surface_sample_outputs();
// Surface Stabilize (perspective stabilization, tracking_perspective_stabilization.hpp): its scope
// names a surface track like a Surface Sample's; its owner is the footage the surface is tracked
// on. Inputs: Hold, Smooth (off = Lock), Auto Scale (Boolean), Smoothing (source frames) and
// Reference Frame (source frame number). Outputs: Top Left .. Bottom Left (Vec2D, the footage's
// local space: where the plate's corners go so the surface holds still), Valid and Auto Scale.
inline constexpr std::string_view kSurfaceStabilizeAutoScale = "auto_scale";
[[nodiscard]] std::vector<GraphWriteProperty> graph_surface_stabilize_outputs();
// A new Surface Sample (Destination Local, Hold off, unit placements) for surface track `track`.
[[nodiscard]] std::optional<PropertyGraphNode> graph_surface_sample_node(const Document&, const Uuid& track, Point position);

inline constexpr std::string_view kTrackSamplePosition = "position";
inline constexpr std::string_view kTrackSampleValid = "valid";
inline constexpr std::string_view kTrackSampleQuality = "quality";
[[nodiscard]] std::vector<GraphWriteProperty> graph_track_sample_outputs();

// The node's track: its reference (the tracker) and scope (the track).
[[nodiscard]] std::string graph_track_scope(const Uuid& track);
[[nodiscard]] std::optional<TrackRef> graph_track_of(const PropertyGraphNode&);
void set_graph_track(PropertyGraphNode&, const std::optional<TrackRef>&);
// Whether `scope` is a valid Track Sample scope (empty, or one well-formed track id).
[[nodiscard]] bool valid_graph_track_scope(std::string_view scope) noexcept;
// A new Track Sample node for `track` at `position` (Destination Parent, Hold off), named after
// the track; none when `track` names no track of any Motion Tracker. A Tracks list row dropped on
// the node graph adds it (graph_tag_nodes).
[[nodiscard]] std::optional<PropertyGraphNode> graph_track_sample_node(const Document&, const Uuid& track, Point position);

// Whether a Track Sample of any graph reads one of `trackers` (their tracking edits re-render).
[[nodiscard]] bool graph_samples_tracker(const Document&, const std::vector<Uuid>& trackers) noexcept;
// The tracks of `tracker` that graph nodes of objects and Node Group definitions sample (Track
// Sample, Surface Sample, Surface Stabilize: Link to Track, Corner Pin / Envelope surface links,
// Follow Surface, stabilization), with repeats.
[[nodiscard]] std::vector<Uuid> graph_sampled_tracks(const Document&, const Uuid& tracker);
// Objects written by an enabled graph that reads a Track Sample (directly or inside a placed Node
// Group): their pose follows footage samples, so motion blur samples them dynamically even where
// the result equals their keyed pose (a Link to Track's capture frame). May include more writes of
// such a graph than the Track Sample feeds; never misses one.
[[nodiscard]] std::vector<Uuid> graph_track_sample_writes(const Document&);
// Copies: Track Samples in `copy` whose tracker was copied (`cloned`: source node text -> copy)
// read the copy's renewed tracks, matched by record order; others keep their track.
void remap_copied_graph_tracks(Document& copy, const Document& source, const std::unordered_map<std::string, Uuid>& cloned);

// One evaluation pass's Track Sample reads (not thread safe; one per evaluate_node_graphs call).
// `sampled`: the document sampled at `frame`; `authored` keys the shared keyed-Enabled memo;
// `final_quality` (export) waits for the footage timing like the footage draw.
class GraphTrackSampler final {
 public:
  // `shutter_center`: a motion probe's shutter centre (EvalContext::shutter_center).
  GraphTrackSampler(const Document& sampled, double frame, const Document* authored, bool final_quality,
                    std::optional<double> shutter_center = std::nullopt);
  ~GraphTrackSampler();
  GraphTrackSampler(const GraphTrackSampler&) = delete;
  GraphTrackSampler& operator=(const GraphTrackSampler&) = delete;
  struct Sample final {
    Point position;
    bool valid{};
    double quality{};
    bool converted{true};  // false on a conversion domain miss (Position is then (0, 0))
    std::array<Point, 4> corners{};  // Surface Sample: the placed corners (TL..BL) in the node's space
    // Surface Sample: the tracker's lens in the node's space (the pinhole lens: none or unknown), with
    // the full basis of the footage -> node conversion (Aspect, Skew; tracking_lens_through): the
    // whole model (Lens Model, a text socket of its lens_model_id; K1..K3; P1, P2 turned with the
    // conversion's orthogonal factor), so a Corner Pin carries every lens a tracker can have.
    Point lens_center{};
    double lens_focal{1000}, lens_k1{}, lens_k2{}, lens_aspect{1}, lens_skew{};
    LensModelKind lens_model{LensModelKind::brown_conrady};
    double lens_k3{}, lens_p1{}, lens_p2{};
    bool lens_unusable{};  // the tracker has a lens this node's space cannot carry: only the lens sockets fail
    // The lens's Number outputs by socket (focal, K1..K3, P1, P2, aspect, skew); none for any other socket.
    [[nodiscard]] std::optional<double> lens(std::string_view socket) const noexcept {
      if (socket == kSurfaceSampleLensFocal) return lens_focal;
      if (socket == kSurfaceSampleLensK1) return lens_k1;
      if (socket == kSurfaceSampleLensK2) return lens_k2;
      if (socket == kSurfaceSampleLensK3) return lens_k3;
      if (socket == kSurfaceSampleLensP1) return lens_p1;
      if (socket == kSurfaceSampleLensP2) return lens_p2;
      if (socket == kSurfaceSampleLensAspect) return lens_aspect;
      if (socket == kSurfaceSampleLensSkew) return lens_skew;
      return std::nullopt;
    }
  };
  // The node's outputs for the graph owned by `owner`; nullopt with `error` on a structural failure.
  // `placement` (default: the sampled document) supplies the transforms of placement_chain(): the
  // evaluator passes the sampled document with this pass's graph writes of those transforms.
  // `uv` (Surface Sample): the four placements; the unit corners when null. `solved_point` (Track Sample):
  // Use Solved Point, as the Track constraint samples it (TrackConstraintLookup::sample).
  [[nodiscard]] std::optional<Sample> sample(const PropertyGraphNode&, const Uuid& owner, bool hold, std::string& error,
                                             const Document* placement = nullptr, const std::array<Point, 4>* uv = nullptr,
                                             bool solved_point = false);
  // The objects whose transforms the node's conversion reads: the footage and its ancestors (unless
  // the space is Source Pixels or Footage Local), the owner's ancestors (Destination Parent) or the
  // owner and its ancestors (Destination Local).
  [[nodiscard]] std::vector<Uuid> placement_chain(const PropertyGraphNode&, const Uuid& owner) const;
  // The pass's shared track lookup (Surface Stabilize reads its surface's series through it).
  [[nodiscard]] TrackConstraintLookup& lookup() noexcept;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::core

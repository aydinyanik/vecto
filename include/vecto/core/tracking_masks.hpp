#pragma once
// Analysis masks of a Motion Tracker (TRACK-002; spec 9). A tracker keeps an ordered list of
// references to existing (animated) vector shapes, each Exclude (default) or Include. The stack
// starts with every pixel usable (or none when the first entry includes), then each entry in
// order adds (Include) or removes (Exclude) its filled area. Point and surface analysis read only
// usable pixels. Masks are interpreted in footage source space on the frame the footage shows,
// whether or not the shape is visible (a hidden garbage matte still masks the analysis).
//
// Jobs rasterise the stack at analysis (source) resolution per analysed frame, on the job thread,
// from an immutable snapshot (TrackingMaskSampler). A mask edit never re-solves: results analysed
// under other mask inputs are "older than mask edit" (tracking_older with TrackingAnalysisInputs)
// until Retrack re-produces them.
#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <string_view>
#include <vector>

namespace vecto::core {
struct GraphEvaluationCache;
class ContentHasher;
class Document;
struct MotionTrackerIntent;
enum class TrackingMaskMode : std::uint8_t { exclude, include };
inline constexpr std::size_t kTrackingMaskLimit = 32; // entries per tracker
// An entry without a shape (`shape` empty) is a placeholder waiting for its target (added first,
// then sampled): it masks nothing.
struct TrackingMask final {
  Uuid shape;
  TrackingMaskMode mode{TrackingMaskMode::exclude};
  friend bool operator==(const TrackingMask&, const TrackingMask&) = default;
};
[[nodiscard]] std::string_view tracking_mask_mode_name(TrackingMaskMode) noexcept;
[[nodiscard]] std::optional<TrackingMaskMode> tracking_mask_mode_of_name(std::string_view) noexcept;

// Auto Masks (spec 9): per analysed frame, optional models find moving subjects (people, animals,
// vehicles: a detector's boxes segmented by SAM) and the sky, and exclude them from the tracker's
// analysis like an Exclude entry. A structural analysis input of the tracker (never animated);
// off by default. The models are optional downloads: without them an analysis that needs them refuses.
enum class TrackingAutoMasks : std::uint8_t { off, subjects, sky, subjects_and_sky };
// The models Auto Masks runs (pinned revisions): part of the mask digest.
inline constexpr std::string_view kTrackingAutoMaskModels =
    "dfine-s-coco@a3cf031 skyseg@3ba8c6d sam2.1-hiera-small@a7df49d";
[[nodiscard]] std::string_view tracking_auto_masks_name(TrackingAutoMasks) noexcept;   // "off", "subjects", ...
[[nodiscard]] std::string_view tracking_auto_masks_label(TrackingAutoMasks) noexcept;  // "Off", "Moving Subjects", ...
[[nodiscard]] std::optional<TrackingAutoMasks> tracking_auto_masks_of_name(std::string_view) noexcept;
[[nodiscard]] constexpr bool tracking_auto_masks_subjects(TrackingAutoMasks mode) noexcept {
  return mode == TrackingAutoMasks::subjects || mode == TrackingAutoMasks::subjects_and_sky;
}
[[nodiscard]] constexpr bool tracking_auto_masks_sky(TrackingAutoMasks mode) noexcept {
  return mode == TrackingAutoMasks::sky || mode == TrackingAutoMasks::subjects_and_sky;
}
// Every kind a mask can reference: a shape (rectangle, primitive or path), or a group whose shape
// descendants together form the mask.
[[nodiscard]] bool tracking_mask_shape_kind(const Document&, const Uuid&) noexcept;
// A shape node's own outline (no descendants) as closed contours mapped by `world`, appended to
// `contours`; curves are flattened adaptively to within `tolerance` (in mapped units). False when
// the node has no shape geometry.
bool tracking_mask_contours(const Document&, const Uuid& node, const AffineTransform& world,
    std::vector<std::vector<Point>>& contours, bool& even_odd, double tolerance = .25);
// Hashes a shape node's own outline geometry by content; false (nothing hashed) without one.
bool hash_tracking_mask_geometry(ContentHasher&, const Document&, const Uuid& node);

// What a run's results depend on beyond keys: the mask stack and the lens. 0 = none. Each
// provenance span records the inputs its run used. The mask digest hashes CONTENT, never ids: the
// entries that mask something (a run of equal modes as a set), and every node of the sampler's
// constraint-motion closure (the shapes, their ancestors, every constraint target and the tracks
// Track tags follow, the footage, its ancestry and clip timing), references written as closure
// positions. A copy of footage + tracker + masks digests equal to its source. `inputs` receives
// the nodes whose edits can change it (the closure and the tracker).
struct TrackingAnalysisInputs final {
  std::uint64_t masks{}, lens{};
  friend bool operator==(const TrackingAnalysisInputs&, const TrackingAnalysisInputs&) = default;
};
[[nodiscard]] std::uint64_t tracking_mask_digest(const Document&, const MotionTrackerIntent&, std::vector<Uuid>* inputs = nullptr);
[[nodiscard]] TrackingAnalysisInputs tracking_analysis_inputs(const Document&, const MotionTrackerIntent&,
    std::vector<Uuid>* inputs = nullptr);

// Exact local query over the flagged pixels of a byte map (analysis-masked pixels, or a lens
// canvas's pixels outside the raw frame): whether any flagged pixel lies in a rectangle. One
// 64-bit occupancy word per 8 x 8 tile plus a summed-area table of non-empty tiles: building it
// reads the map once; a query is O(1) away from flagged pixels and O(rectangle perimeter / 8)
// next to them. Point tracks route by it (review M1/M2), never by a bounding box.
struct PixelCoverage final {
  static constexpr int kTile = 8;
  int width{}, height{}, columns{}, rows{};
  std::vector<std::uint64_t> bits; // per tile, bit (y % 8) * 8 + x % 8
  std::vector<std::uint32_t> sums; // (rows + 1) x (columns + 1) summed-area table of non-empty tiles
  // Flags the pixels of a row-major width x height map whose byte is 0.
  void build_zero(const std::uint8_t* map, int width, int height, std::size_t stride);
  [[nodiscard]] bool empty() const noexcept { return sums.empty() || sums.back() == 0; }
  [[nodiscard]] bool test(int x, int y) const noexcept;
  // Whether a flagged pixel lies in [x0, x1) x [y0, y1) (clipped to the map).
  [[nodiscard]] bool any(int x0, int y0, int x1, int y1) const noexcept;
  [[nodiscard]] std::size_t byte_size() const noexcept { return bits.size() * 8 + sums.size() * 4; }
};

// One analysed frame's usable pixels at source resolution (row-major, 255 usable, 0 masked) and
// the bounding box of the analysis-masked pixels (empty: nothing masked; then `usable` may be
// empty too). `coverage` flags exactly the analysis-masked pixels: in a lens's ideal domain the
// canvas pixels outside the raw frame are unusable too, but neither masked nor in the box.
struct AnalysisMask final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> usable;
  int left{}, top{}, right{}, bottom{}; // masked box, right/bottom exclusive
  PixelCoverage coverage;
  // A lens canvas's pixels outside the raw frame (also unusable; null without a lens).
  std::shared_ptr<const PixelCoverage> outside;
  [[nodiscard]] bool any() const noexcept { return right > left && bottom > top; }
  [[nodiscard]] bool masked(int x, int y) const noexcept {
    return x >= left && x < right && y >= top && y < bottom && !usable[std::size_t(y) * width + std::size_t(x)];
  }
};
// One mask entry's filled area on a frame: closed contours in source px (pixel centres at +.5).
// A group entry yields one outline per member shape (each with its own fill rule, consecutive,
// same mode): the entry's area is the union of its members.
struct TrackingMaskOutline final {
  TrackingMaskMode mode{TrackingMaskMode::exclude};
  std::vector<std::vector<Point>> contours;
  bool even_odd{}; // fill rule (non-zero otherwise)
};
// Scanline coverage at pixel centres; cost O(edges + covered rows x crossings + the frame) and one
// width x height byte image.
[[nodiscard]] AnalysisMask rasterize_tracking_masks(std::span<const TrackingMaskOutline>, std::uint32_t width, std::uint32_t height);

// What moves a mask shape (T2b-1 + T2b-2): `node`'s constraint-motion closure (ancestors,
// constraint targets, the tracks Track tags follow) and, for every closure node carrying node
// graphs (Follow Surface writes its path points through one), the Motion Trackers those graphs
// sample with their footage chain. Appends nodes not in `seen` to `nodes`, closure nodes with
// graph tags to `graph_owners`; returns whether a constraint tag acts in the closure.
bool extend_tracking_mask_closure(const Document&, const Uuid& node, std::vector<Uuid>& nodes,
                                  std::vector<Uuid>& graph_owners, std::unordered_set<Uuid>& seen);

// The immutable snapshot a job samples its masks from: the document as the run started, the mask
// entries and the closure of nodes whose animation moves them (their ancestors, the footage's
// ancestry, every constraint target they follow and the trackers their node graphs sample). Per
// frame it samples that closure's animation, then the closure's node graphs (graph-written
// geometry: a Follow Surface path rasterises where it is drawn), then its constraints. Thread
// safe: one per job, read on the job thread only.
class TrackingMaskSampler final {
 public:
  // Null when the tracker has no entry with a shape. Shares the (immutable) snapshot.
  [[nodiscard]] static std::shared_ptr<const TrackingMaskSampler> make(std::shared_ptr<const Document>, const Uuid& tracker);
  // The entries' outlines on the timeline frame (source px of a source_width x source_height decode),
  // one per member shape, in entry order.
  [[nodiscard]] std::vector<TrackingMaskOutline> outlines(double timeline_frame, Point source_size) const;
  [[nodiscard]] AnalysisMask raster(double timeline_frame, std::uint32_t width, std::uint32_t height) const;
  [[nodiscard]] std::size_t entries() const noexcept { return masks_.size(); }
 private:
  std::shared_ptr<const Document> document_;
  Uuid footage_;
  std::vector<TrackingMask> masks_;
  std::vector<Uuid> closure_;
  std::vector<Uuid> graph_owners_;  // closure nodes whose node graphs run per frame
  std::unordered_set<Uuid> graph_owner_set_;
  std::shared_ptr<GraphEvaluationCache> graph_cache_;  // job thread only
  bool constrained_{};
};
} // namespace vecto::core

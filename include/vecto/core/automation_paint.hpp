#pragma once
// API-021 paint, fill and masks over explicit IDs (docs/slices/API-021-paint-fill.md): raster Paint Layer strokes
// from explicit samples, the Fill tool at an explicit point, pixel selections, Fill Reference, layer storage
// commands, Live Paint faces and Expand, Mask structure, and a side-effect free describe. API-037 adds Rasterize Image
// and Content-Aware Fill (docs/slices/API-037-content-fill-rasterize.md).
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/content_aware_fill.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/masking.hpp"
#include "vecto/core/paint_fill.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/pixel_selection_refine_edge.hpp"
#include "vecto/core/resampling.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedScene;
struct DrawItem;
inline constexpr std::size_t kPaintSamples = 128, kPaintTargets = 16, kPaintSelectionPoints = 128,
                             kPaintDescribedFills = 256;
inline constexpr double kPaintBrushRadius = 512, kPaintFillGap = 256;

// Fill sampling of rendered sources (All Visible / Reference Layers): the desktop supplies the Final renderer's CPU
// tile rendering of the first `count` items, only those `keep` accepts painted, on the layer's pixel grid.
using PaintSampleRenderer = std::function<PaintBackdrop::Renderer(std::shared_ptr<const EvaluatedScene>, std::size_t count,
                                                                  AffineTransform world_to_pixel,
                                                                  std::function<bool(const DrawItem&)> keep)>;
struct PaintSampler final {
  PaintSampleRenderer render;
  // Rasterize Image, Apply Scale and Content-Aware Fill's Sample All Layers: the desktop's Final output renderer (API-037).
  BranchRasterizer rasterize;
  std::shared_ptr<PaintMixGpu> mix_gpu;  // Liquify strokes: the desktop's GPU painting device
  RefineEdgeMatteSolver refine_edge;  // select refine_edge: the desktop's GPU matte solver
};

struct PaintBrushSpec final {
  double radius{8}, hardness{1}, flow{1}, opacity{1};
  Color color{0.0, 0.0, 0.0, 1.0};  // sRGB, straight alpha
  bool aliased{}, pressure_size{}, pressure_strength{};
  std::optional<StrokeBrushSpec> preset;  // a built-in brush (API-012 spec)
};
enum class PaintFillSampleMode { current, all, references };
enum class PaintEditKind {
  stroke, fill, select, delete_pixels, fill_reference, clear, layer_settings, live_fill, expand, rasterize_images,
  rasterize,  // API-043: Edit › Rasterize / Rasterize Copy
  apply_scale,  // Edit › Apply Scale
  trim,  // Edit › Trim
  liquify_snapshot, liquify_snapshot_clear,  // Liquify's snapshot for Reconstruct; no history step
  fill_new_layer,  // the Fill tool with no Paint Layer selected: a new filled layer
  copy_pixels, cut_pixels,  // Edit › Copy / Cut of `layer`'s selected pixels
  paste_pixels,             // Edit › Paste of copied pixels above `layer` (any object)
  merge_layers              // Convert › Merge Paint Layers of the sibling `targets`
};
enum class PaintSelectOp {
  all, none, reselect, invert, shape, load, object, subject, quick, magnetic,
  grow, shrink, feather, smooth, border, refine_edge,
  color,  // Color Select at `points` (Sampled Colors), or a Color Range everywhere
  field,  // Selection from Field: `source` Field's influence
  path,   // Make Path: the selection's outline as a new path, within `path_tolerance`
  // Saved selections in the document, by `name` (load/delete also take the id):
  save, load_saved, delete_saved
};
struct PaintEditRequest final {
  PaintEditKind kind{PaintEditKind::stroke};
  std::string layer;                                 // stroke, fill, select, delete_pixels
  std::vector<std::string> targets;                  // fill_reference, clear, layer_settings, expand, rasterize*
  StrokeSpace space{StrokeSpace::world};             // points and samples
  std::vector<StrokeSample> samples;                 // stroke
  PaintStrokeMode mode{PaintStrokeMode::paint};      // stroke: paint, erase, clone, liquify or heal
  PaintHealOptions heal{};                           // heal stroke
  PaintLiquifyTool liquify_tool{PaintLiquifyTool::forward_warp};  // liquify stroke
  bool liquify_reverse{};                            // liquify stroke: Twirl or Push Left the other way
  int liquify_hold{};                                // liquify stroke: extra dabs resting at its last sample
  std::optional<Point> clone_source;                 // clone stroke: what its first sample copies
  bool sample_all_layers{};                          // clone stroke: also read what is below the layer
  PaintBrushSpec brush;                              // stroke
  Point point;                                       // fill, live_fill
  Color color{0.0, 0.0, 0.0, 1.0};                   // fill, live_fill
  double opacity{1};                                 // fill
  PaintFillOptions fill;                             // fill
  PaintFillTarget fill_target{PaintFillTarget::any};  // fill
  PaintFillSampleMode sample{PaintFillSampleMode::current};  // fill; select color/object/subject/quick/magnetic
  PaintSelectOp select{PaintSelectOp::all};          // select
  PixelColorMatch color_match{};                     // select color: tolerance, falloff, contiguous, range
  double path_tolerance{2};                          // select path: curve fit, 0.5-10 layer pixels
  PixelSelectionShape shape{PixelSelectionShape::rectangle};
  std::vector<Point> points;                         // select shape; object include; quick stroke; magnetic anchors;
                                                     // refine_edge: Refine Edge brush stroke
  std::vector<Point> exclude;                        // select object: points that exclude; refine_edge: erase stroke
  std::optional<std::array<Point, 2>> box;           // select object: two corners around the object
  double diameter{32};                               // select quick: brush diameter in layer pixels
  double width{10};                                  // select magnetic: edge search width in layer pixels
  double radius{1};                                  // select grow/shrink/feather/smooth/border: layer pixels
  RefineEdgeSettings refine{8, false, 0, 0, 0, 0, 0};  // select refine_edge
  RefineEdgeOutput refine_output{RefineEdgeOutput::selection};
  PixelSelectionCombine combine{PixelSelectionCombine::replace};
  bool antialias{true}, invert{};
  std::string source;                                // select load (a Paint Layer); select field (a Field)
  std::string name;                                  // select save/load_saved/delete_saved
  bool value{true};                                  // fill_reference
  std::optional<PaintPixelFormat> format;            // layer_settings: exactly one of these
  std::optional<PaintResampling> resampling;
  std::optional<double> density;
  std::string group;                                 // live_fill (empty: the vector fill under the point)
  double gap{8};                                     // live_fill
  bool clear{};                                      // live_fill
  bool keep_source{};                                // rasterize: Rasterize Copy keeps the sources
  TrimBounds trim_bounds{TrimBounds::artboard};      // trim
  bool all{};                                        // trim: every image and Paint Layer, instead of targets
};
struct PaintEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;
  std::optional<Uuid> layer;  // the layer a stroke/fill/selection wrote
  std::vector<Uuid> trimmed;  // trim: the objects whose pixels changed
  std::vector<PropertyTargetRefusal> skipped;  // trim: objects left unchanged, with their reason code
  bool committed{}, history_recorded{};
  std::string label, message;
  AutomationState state;
};

enum class PaintTargetKind { paint_layer, live_paint, mask, other };
struct PaintLiveFill final {
  Uuid id;
  Color color;
};
struct PaintDescription final {
  Uuid id;
  PaintTargetKind kind{PaintTargetKind::other};
  bool fill_reference{};
  // Paint Layer
  PaintPixelFormat format{};
  double density{};
  PaintResampling resampling{};
  bool indexed{}, seamless{};
  bool liquify_snapshot{};
  std::size_t tiles{};
  PixelRect pixel_bounds, domain;
  std::optional<Uuid> lines, areas;
  bool selection_active{};
  std::optional<PixelRect> selection_bounds;
  // Live Paint group
  double gap{}, expand{};
  std::vector<PaintLiveFill> fills;
  std::size_t fill_count{};
  // Mask
  std::optional<Uuid> parent, source, component, link;
  std::string follow;
  std::optional<bool> source_visible;
  MaskSettings mask;
  // Cryptomatte: the matte list, and the evaluated layer's name and object names (manifest
  // names, else `<hex>` ids; the first kMaskDescribedObjects) once it has decoded.
  std::vector<std::string> mattes;
  std::string cryptomatte_layer;
  std::vector<std::string> cryptomatte_objects;
  std::size_t cryptomatte_object_count{};
};
inline constexpr std::size_t kMaskDescribedObjects = 1024;
struct PaintDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PaintDescription> targets;
  // The document's saved selections (Selection › Save Selection): id and name, in order.
  std::vector<std::pair<Uuid, std::string>> saved_selections;
  AutomationState state;
};

// API-037 Content-Aware Fill on an explicit layer's active pixel selection (set with `select`). The plan snapshots
// the layer, the selection and the work area on the editor thread (Sample All Layers renders there, as on the
// canvas); `run_content_fill` synthesizes on a worker; the commit applies the result as one undo step only while the
// layer pixels and the selection are unchanged, as the canvas does. The caller's selection is never changed.
struct ContentFillRequest final {
  std::string layer;  // a Paint Layer, or a Drawing Layer showing one
  ContentFillOptions options;
};
struct ContentFillPlan final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  Uuid named, layer;  // the named object (New Layer Above sits above it) and the Paint Layer filled
  PaintLayerIntent source;  // the layer at submission: the pixels the fill reads and must still hold at commit
  PixelMask mask;
  PixelRect window;
  ContentFillOptions options;
  std::optional<ContentFillImage> sampled;  // Sample All Layers
  std::uint64_t document_session{};
  AutomationState state;
};
// The fill's tiles (a new layer's, or the layer's own with the selection blended in). Throws std::runtime_error when
// there is nothing to copy from or `stop` is requested.
struct ContentFillTiles final {
  PaintTileMap tiles;
};
[[nodiscard]] ContentFillTiles run_content_fill(const ContentFillPlan& plan, std::stop_token stop = {});

// pick_matte: the Cryptomatte picker on explicit Masks, by object name or canvas world point.
enum class MaskEditKind { create, add, source_visible, place, make_unique, pick_matte };
struct MaskEditRequest final {
  MaskEditKind kind{MaskEditKind::create};
  std::vector<std::string> targets;  // sources, owners or Masks
  std::string component;             // add, place (empty: the owner's output)
  bool visible{true};                // source_visible
  std::string parent;                // place
  std::optional<std::size_t> index;  // place (absent: last)
  MaskPlacementMode mode{MaskPlacementMode::move};  // place
  std::string matte;                 // pick_matte: an object name (or `<hex>` id)
  std::optional<Point> point;        // pick_matte: else the object under this world point
  MaskCommands::MattePick pick{MaskCommands::MattePick::replace};  // pick_matte
};
}  // namespace vecto::core

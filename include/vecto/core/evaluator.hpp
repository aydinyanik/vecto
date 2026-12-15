#pragma once
#include "vecto/core/canvas_view_rotation.hpp"
#include "vecto/core/canvas_isolation.hpp"
#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/evaluated_occurrence.hpp"
#include "vecto/core/evaluated_pattern.hpp"
#include "vecto/core/rig_pose.hpp"
#include "vecto/core/raster_warp_mesh.hpp"
#include "vecto/core/data_gradient_field.hpp"
#include "vecto/core/appearance_probe.hpp"
#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/blend_evaluation.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/text_font_resources.hpp"
#include "vecto/core/fingerprint_cache.hpp"
#include "vecto/core/effect_quality_scheduler.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/physics_fluid.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/dimension.hpp"
#include "vecto/core/drawing_scan.hpp"
#include "vecto/core/instance_overlays_slot.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/sampled_values.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_provenance.hpp"
#include "vecto/core/effect_backdrop.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/brush.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <optional>
#include <memory>
#include <mutex>
#include <span>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "vecto/core/evaluated_shared_vector.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/primitive_paths.hpp"
namespace vecto::geometry { struct ExtendCurveSample; }
namespace vecto::core {
class BarcodeRuntime;
class DataTableSnapshot;
struct PaintRaster;
struct InflatePreparedCache;
struct PackingCache;
struct MorphCache;
struct KnifeCache;
struct PointSourceCache;
class DependencyIndex;
struct ExtendStabilizationState;
struct TrailEvaluationState;
struct ParallelWalkWrites;
class EffectFieldMapCache;
#include "vecto/core/deformer_evaluation.inc"
struct BendEvaluationResult final {
  std::shared_ptr<const CanonicalPath> path;
  std::optional<std::string> warning;
  std::size_t subdivided_segments{};
  bool passthrough{};
};
struct DeformerPointMapResult final {
  std::optional<Point> point;
  std::optional<std::string> diagnostic;
};
struct MaterialParameterVertex final {
  Point position{};
  Point rest_position{};
  friend bool operator==(const MaterialParameterVertex&,
                         const MaterialParameterVertex&) = default;
};

struct MaterialParameterMesh final {
  std::vector<MaterialParameterVertex> vertices;
  std::vector<std::uint32_t> indices;
  Rect rest_domain{};
  Rect target_bounds{};
  bool folded{};
  bool coverage_valid{true};
  friend bool operator==(const MaterialParameterMesh&,
                         const MaterialParameterMesh&) = default;
};

struct MaterialMeshOptions final {
  EvaluationQuality quality{EvaluationQuality::preview};
  AffineTransform local_to_view{};
  std::size_t maximum_vertices{65535};
  std::size_t maximum_triangles{65535};
  std::uint8_t maximum_subdivision{12};
};

struct EvaluatedGlyph final {
  std::uint32_t glyph_id{};
  std::size_t byte_start{};
  std::size_t byte_end{};
  Point position{};
  double advance{};
  std::uint64_t face_fingerprint{};
  std::uint32_t word_index{~std::uint32_t{}};
  bool rtl{};
  std::shared_ptr<const CanonicalPath> outline;
  // Artistic Text metadata. Flat text uses the identity basis. These values
  // drive mapped caret/selection geometry without changing source text.
  Point tangent{1.0, 0.0};
  Point normal{0.0, 1.0};
  bool on_path{};
  // Untransformed metrics paired with tangent/normal for per-member editing carets.
  std::optional<Point> caret_metrics{};
};

struct EvaluatedTextLine final {
  std::size_t byte_start{};
  std::size_t byte_end{};
  double baseline{};
  double ascent{};
  double descent{};
  double width{};
};

struct EvaluatedTextLayout final {
  TextFontResources fonts;
  std::vector<EvaluatedGlyph> glyphs;
  std::vector<std::size_t> logical_carets;
  std::vector<std::size_t> visual_carets;
  std::vector<EvaluatedTextLine> lines;
  Rect geometry_bounds{};
  Rect layout_bounds{};
  std::uint64_t fingerprint{};
  bool fallback_used{};
  std::size_t byte_size{};
};

enum class TextBatchKind : std::uint8_t { aggregate, compatible_run, isolated_glyph };

struct TextPaintBatch final {
  TextBatchKind kind{};
  std::size_t glyph_start{};
  std::size_t glyph_end{};
  std::size_t byte_start{};
  std::size_t byte_end{};
  Color color{};
  std::shared_ptr<const CanonicalPath> path;
  std::optional<StrokeIntent> stroke{};
  friend bool operator==(const TextPaintBatch&, const TextPaintBatch&) = default;
};

struct TextPaintPlan final {
  std::vector<TextPaintBatch> batches;
  friend bool operator==(const TextPaintPlan&, const TextPaintPlan&) = default;
};

#include "vecto/core/artistic_text_evaluation.inc"

#include "vecto/core/evaluator_mapping_types.inc"

// Disposable, ordered source appearance evaluated into its owning generator's
// local space. The enclosing DrawItem path is the canonical generated geometry.
// Stroke settings retain sampled appearance values, including Boolean overrides.
struct EvaluatedAppearanceLayer final {
  Uuid source;
  std::shared_ptr<const CanonicalPath> path;
  Color color;
  // Maps the compact source-local path into the enclosing generated item's
  // local space. Keeping this transform separate prevents sparse Boolean-local
  // bounds from becoming renderer cache allocation bounds.
  AffineTransform replay_transform;
  // Stable only for the lifetime of an evaluator process. This disposable
  // identity follows immutable source geometry. Replay transforms are explicit
  // cache inputs, so translation-only animation can reuse the source raster.
  std::uint64_t geometry_fingerprint{};
  AppearanceEntryKind kind{AppearanceEntryKind::fill};
  double stroke_width{4.0};
  StrokeCap stroke_cap{StrokeCap::round};
  double opacity{1.0};
  bool clip_to_result{true};
  FillMaterialIntent material{};
  Rect mapping_bounds{};
  AffineTransform mapping_world{};
  std::vector<EvaluatedSdfSource> sdf_sources{};
  std::shared_ptr<const MaterialParameterMesh> material_mesh{};
  AffineTransform material_mapping_rebase{};
  BlendMode blend_mode{BlendMode::normal};
  StrokeAlignment stroke_alignment{StrokeAlignment::center};
  StrokeJoin stroke_join{StrokeJoin::miter};
  double miter_limit{4.0};
  std::vector<double> dash_pattern{};
  double dash_offset{};
  friend bool operator==(const EvaluatedAppearanceLayer&,
                          const EvaluatedAppearanceLayer&) = default;
};

enum class DrawRole : std::uint8_t { fill, stroke };

struct EvaluatedBlendPaintSource final {
  FillMaterialIntent material;
  Color color;
  Rect mapping_bounds{};
  AffineTransform mapping_world{};
  friend bool operator==(const EvaluatedBlendPaintSource&,
                         const EvaluatedBlendPaintSource&) = default;
};

struct EvaluatedBlendPaintProgram final {
  EvaluatedBlendPaintSource source_a;
  EvaluatedBlendPaintSource source_b;
  double amount{};
  BlendColorSpace color_space{BlendColorSpace::oklch};
  bool longest_hue_route{};
  friend bool operator==(const EvaluatedBlendPaintProgram&,
                         const EvaluatedBlendPaintProgram&) = default;
};

struct EvaluatedPerspectiveStroke;
struct EvaluatedAppearanceEntry final {
  Uuid entry;
  std::optional<Uuid> tag;
  Uuid definition;
  AppearanceEntryKind kind{AppearanceEntryKind::fill};
  Color color;
  double stroke_width{3.0};
  std::vector<StrokeWidthKnot> stroke_width_profile;
  std::vector<std::shared_ptr<const geometry::StrokeWidthModulation>> stroke_width_modulations;
  double stroke_pressure_influence{0.0};
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  Color brush_secondary_color{kBrushSecondaryColorDefault};
  std::vector<BrushArtShape> brush_art;
  SharedBrushBehavior brush_behavior;
  std::shared_ptr<const geometry::BrushCoverage> brush_coverage;
  std::shared_ptr<const EvaluatedPerspectiveStroke> perspective_stroke;
  std::vector<PathPressureKnot> source_pressure_profile;
  StrokeAlignment stroke_alignment{StrokeAlignment::center};
  StrokeCap stroke_cap{StrokeCap::round};
  bool stroke_fit_endpoints{false};
  StrokeJoin stroke_join{StrokeJoin::miter};
  double miter_limit{4.0};
  std::vector<double> dash_pattern;
  double dash_offset{};
  double opacity{1.0};
  FillMaterialIntent material;
  // Cross-family Blend paint remains an evaluated renderer program; it is
  // never serialized into either source material.
  std::optional<EvaluatedBlendPaintProgram> blend_paint;
  // Owner pre-modifier local bounds and transform captured before deformation.
  // These are disposable mapping metadata, not document or geometry intent.
  Rect mapping_bounds{};
  AffineTransform mapping_world{};
  std::optional<PathLengthMaterialIntent> path_length_material;
  std::shared_ptr<const geometry::ArcLengthTable> path_length_table;
  std::vector<EvaluatedSdfSource> sdf_sources;
  // Pattern fill: the referenced Pattern's evaluated tile, bound after scopes.
  std::shared_ptr<const EvaluatedPatternTile> pattern_tile;
  std::shared_ptr<const MaterialParameterMesh> material_mesh;
  AffineTransform material_mapping_rebase{};
  BlendMode blend_mode{BlendMode::normal};
  bool overprint{};  // Print intent; screen rendering composites normally.
  friend bool operator==(const EvaluatedAppearanceEntry&,
                         const EvaluatedAppearanceEntry&) = default;
};

struct EvaluatedPerspectiveStroke final {
  std::shared_ptr<const CanonicalPath> path;
  std::shared_ptr<const EvaluatedAppearanceEntry> source;
  ProjectiveTransform source_to_output;
  AffineTransform source_world;
  Rect output_bounds;
};

#include "vecto/core/evaluator_appearance_program.inc"
struct EvaluatedStyleProgram final {
  Uuid tag;
  Uuid definition;
  EvaluatedAppearanceProgram entries{};
  std::vector<EvaluatedEffect> effects{};
  friend bool operator==(const EvaluatedStyleProgram&,
                         const EvaluatedStyleProgram&) = default;
};

// A clip is the union of its curve members, each retaining its own fill rule.
// Coordinates are relative to ObjectCompositeScope::clip_to_world.
struct EvaluatedClipPath final {
  std::shared_ptr<const CanonicalPath> path;
  AffineTransform to_clip;
  friend bool operator==(const EvaluatedClipPath&, const EvaluatedClipPath&) = default;
};
struct EvaluatedShapeClip final {
  std::vector<EvaluatedClipPath> paths;
  Rect bounds;
  friend bool operator==(const EvaluatedShapeClip&, const EvaluatedShapeClip&) = default;
};
struct ObjectCompositeScope final {
  Uuid object;
  double opacity{1.0};
  BlendMode blend_mode{BlendMode::normal};
  std::optional<Rect> clip{};
  AffineTransform clip_to_world{};
  std::shared_ptr<const EvaluatedShapeClip> shape_clip{};
  bool particle_source_plane{}, linear_blend{}; // Prototype scope before camera projection; Linear Blend Math.
  SolidFrameOccurrence occurrence{};
  friend bool operator==(const ObjectCompositeScope& a, const ObjectCompositeScope& b) {
    return a.object == b.object && a.occurrence == b.occurrence && a.opacity == b.opacity && a.blend_mode == b.blend_mode &&
        a.clip == b.clip && a.clip_to_world == b.clip_to_world && a.particle_source_plane == b.particle_source_plane &&
        a.linear_blend == b.linear_blend && (a.shape_clip == b.shape_clip || (a.shape_clip && b.shape_clip && *a.shape_clip == *b.shape_clip));
  }
};

#include "vecto/core/evaluator_scene_types.inc"

struct CanvasCamera final {
  Point pan{};
  double zoom{1.0};
  // Logical extent the fitted zoom refers to; zero uses the projected extent.
  // A rotated view draws an enlarged working image but keeps the window's fit.
  double fit_width{}, fit_height{};
};

struct CanvasProjection final {
  double scale{1.0};
  Point offset{};
  double device_scale{1.0};
  // Screen rotation/mirror about the viewport center, in logical view pixels.
  // Renderer projections stay unrotated; the presenter turns the finished image.
  ViewOrientation orientation{};
  [[nodiscard]] Point world_to_view(Point world) const noexcept;
  [[nodiscard]] Point view_to_world(Point view) const noexcept;
  [[nodiscard]] Point world_to_physical(Point world) const noexcept;
  // World-space delta for a screen-space delta, and the reverse.
  [[nodiscard]] Point view_delta_to_world(Point view_delta) const noexcept;
  [[nodiscard]] Point world_delta_to_view(Point world_delta) const noexcept;
  // The same mappings as affine transforms (x' = a x + c y + tx, y' = b x + d y + ty).
  [[nodiscard]] AffineTransform world_to_view_transform() const noexcept;
  [[nodiscard]] AffineTransform view_to_world_transform() const noexcept;
  // This projection without the screen rotation: the renderer's working view.
  [[nodiscard]] CanvasProjection unrotated() const noexcept;
};

// The offset snaps to whole device pixels so retained tiles blit 1:1. Camera
// math that solves for a pan uses the exact offset (`snap = false`) to avoid
// compounding the rounding.
[[nodiscard]] CanvasProjection make_canvas_projection(
    Rect world_bounds, double logical_width, double logical_height,
    double device_scale, CanvasCamera camera, bool snap = true) noexcept;

#include "vecto/core/evaluator_metrics.inc"

struct EvaluationWarning final {
  std::optional<Uuid> owner;
  std::string detail;
  bool stale_cache{}, deterministic{};  // deterministic: from the inputs alone, cached with the branch
};

struct EvaluationResult final {
  const EvaluatedScene* scene{};
  std::optional<Rect> dirty_region{};
  std::optional<EvaluationWarning> warning{};
  EvaluationMetrics update{};
};

struct EvalContext;
struct CloneSpaceChain;
struct RenderedSourceRequest;
class PhysicsWorker;
class ConstraintSecondaryMotion;
class CollisionProxyCache;
struct PhysicsFracture;
class SceneItemBufferPool;
class SceneItemSpare;
struct PhysicsDefinition;
struct GraphPrimitiveFields;
struct DatamoshEvaluationState;
class RectangleEvaluator final {
 public:
  void set_appearance_probe_renderer(AppearanceProbeRenderer renderer);
  [[nodiscard]] AppearanceProbeResolver appearance_probe_resolver(const Document&, const Uuid& consumer);
  [[nodiscard]] AppearanceProbeResolver reference_appearance_resolver(const Document&, const Uuid& consumer);
#include "vecto/core/evaluator_physics_api.inc"
  // Last frame's solved rig chains (residuals, tips, problems) for overlays.
  [[nodiscard]] const std::vector<RigChainResult>& rig_chains() const noexcept { return constraint_pass_.chains; }
  [[nodiscard]] const ObjectConstraintResult& object_constraints() const noexcept { return constraint_pass_; }
  // The frame's Poses tag writes (rig_pose_layer); the published snapshot keeps the
  // rig's own values, as it does for graph writes.
  [[nodiscard]] const std::vector<AnimationSample>& rig_pose_writes() const noexcept { return pose_writes_; }
#include "vecto/core/evaluator_media_api.inc"
#include "vecto/core/evaluator_playback_api.inc"
  // A Growth Field source captured on its own, as it renders at the request's frame.
  [[nodiscard]] std::shared_ptr<const EvaluatedScene> rendered_field_source(const Document&,
      const RenderedSourceRequest&, std::string& error) const;
  // `outer`: the evaluation a nested one runs in (null at top level); a direct evaluate inherits
  // its frame inputs, both calls its graph capture chains.
  [[nodiscard]] EvaluationResult evaluate(const Document& document,
      std::optional<Uuid> active_artboard = std::nullopt, const EvalContext* outer = nullptr);
  // Disposable Curves comparison; applies only to sampled evaluation intent.
  void set_effect_compare_targets(std::vector<EffectSelection> targets, bool mask_preview = false);
  // Mask objects whose coverage the canvas displays (Mask mode), and how; `combined`
  // shows each one's whole target stack instead of the Mask alone.
  void set_mask_display(std::vector<Uuid> masks, MaskDisplay display, bool combined = false);
  // View-only Cryptomatte pick preview: these Masks evaluate with these matte lists instead
  // of their own (a canvas hover). Frames evaluated with it are not cached.
  void set_cryptomatte_preview(std::vector<std::pair<Uuid, std::vector<std::string>>> mattes) {
    cryptomatte_preview_ = std::move(mattes);
  }
  [[nodiscard]] const std::vector<std::pair<Uuid, std::vector<std::string>>>& cryptomatte_preview() const noexcept {
    return cryptomatte_preview_;
  }
  // A disposable preview candidate (e.g. an Add FX hover) is not the document the
  // playback cache keys describe: its frames are neither stored nor restored.
  void set_uncached_preview(bool value) noexcept { uncached_preview_ = value; }
  // A histogram reads FX stage inputs, which a cached interaction-only scene (Full Frames)
  // no longer carries: outside interactive evaluation, restore only complete scenes.
  void set_stage_inspection(bool value) noexcept { stage_inspection_ = value; }
  // View-only: these Rig Bindings show their rest (bind) pose, e.g. while a bound
  // cel is painted. Frames evaluated with them are not cached.
  void set_rest_bindings(std::vector<Uuid> bindings);
  void set_canvas_isolation(CanvasIsolation isolation);
  void set_fx_stage_preview(std::vector<FxStagePreviewSource> sources);
  // View-only: Material channel captures the 3D Preview panel shows (procedural-materials.md
  // 10), published in EvaluatedScene::material_channels with those meshes read. The
  // Materials' artboards join the frame's scope. Never authored or rendered.
  void set_material_channel_preview(std::vector<MaterialChannelRequest> requests);
  // View-only: objects whose canvas draws another graph output or the Viewer in place of
  // Main (procedural-materials.md 6.1). Render and export evaluators never set it.
  void set_graph_channel_views(GraphChannelViews views);
  // A graph Primitive node's wired Fields (procedural-materials.md, MAT-012b): the primitive it
  // names samples these layers from their own document instead of its own Fields list. Only the
  // private evaluation of that node sets it.
  void set_graph_primitive_fields(std::shared_ptr<const GraphPrimitiveFields> fields) noexcept {
    graph_primitive_fields_ = std::move(fields);
  }
  [[nodiscard]] const std::vector<Uuid>& rest_bindings() const noexcept { return rest_bindings_; }
  // View-only rig Setup Mode: Bones show their authored transforms (no keys or
  // poses), no constraint tag solves and no Rig Binding deforms. Not cached.
  void set_rig_setup(bool value) noexcept { rig_setup_ = value; }
  [[nodiscard]] bool rig_setup() const noexcept { return rig_setup_; }
  // Re-evaluate these owners on the next frame even though the incoming
  // document's change log does not name them (e.g. leaving a preview candidate).
  void invalidate_owners(const std::vector<Uuid>& owners) {
    forced_invalidations_.insert(forced_invalidations_.end(), owners.begin(), owners.end());
  }
  [[nodiscard]] EvaluationResult evaluate_frame(
      const Document& document, double frame,
      std::optional<Uuid> active_artboard = std::nullopt, const EvalContext* outer = nullptr);
  [[nodiscard]] EvaluationResult activate_artboard(const Uuid& active_artboard);
  // Command-only Final capture of an already sampled document. Does not evaluate ancestors/siblings or reuse/publish the subtree cache.
  [[nodiscard]] ActionResult capture_collapse_branch(const Document& sampled, const Uuid& root, std::vector<DrawItem>& output,
      std::shared_ptr<const EvaluatedPointSource>* points = nullptr) const;
  // Geometry only, scoped to this explicit subtree, animation-sampled input before graph writes/physics;
  // no readback. `keep_nonfatal` keeps geometry with a nonfatal warning (font fallback), as the canvas does.
  [[nodiscard]] ActionResult capture_graph_branch(const EvalContext& eval, const Document& sampled, const Uuid& root, double frame, std::vector<DrawItem>& output,
      const GeometryEvaluationContext& = {}, std::shared_ptr<const EvaluatedPointSource>* points = nullptr, const GraphEvaluation* graph_results = nullptr, bool keep_nonfatal = false);
  // Final drawable capture of the subtree at `root` at `frame` (3D particle Sprite frames): its items with the scene bindings the
  // canvas applies (FX Fields, masks, filter scopes, materials), on its artboard; `keep_nonfatal` as above. Null with `error`.
  [[nodiscard]] std::optional<EvaluatedScene> capture_drawable_branch(const EvalContext& eval, const Document& sampled, const Uuid& root, double frame, std::string& error, bool keep_nonfatal = false);
  [[nodiscard]] const EvaluatedScene& scene() const noexcept;
  void enable_workspace_playback() noexcept { workspace_playback_ = true; }
  // Read-only sampled intent for inspector/handle display; never an authoring target.
  [[nodiscard]] const Document* frame_document() const noexcept { return animation_document_ ? &*animation_document_ : nullptr; }
  // Artboards whose animation frame_document() sampled (artboard_scope_includes); null: every owner.
  [[nodiscard]] const std::unordered_set<Uuid>* frame_scope() const noexcept {
    return frame_scope_root_ ? &frame_scope_boards_ : nullptr;
  }
  [[nodiscard]] const GraphEvaluation& graph_evaluation() const noexcept { return graph_evaluation_; }
  [[nodiscard]] const EvaluationMetrics& totals() const noexcept;
  void fail_next(std::string reason);
  void fail_next_bend_auxiliary(std::string reason);
  void fail_next_boolean(std::string reason);
  void prune_to(const Document& document, const std::vector<Uuid>* changed = nullptr, std::uint64_t changed_since = 0);
  // Drops the caches of nodes `document` no longer has. Evaluation state and cached
  // playback stay: for a removal the evaluator has already evaluated as an ordinary edit.
  void prune_removed(const Document& document);
  [[nodiscard]] bool accept_text_publication(std::uint64_t document_generation,
                                             std::uint64_t fingerprint) noexcept;
  [[nodiscard]] bool accept_boolean_publication(std::uint64_t document_generation,
                                                const Uuid& owner,
                                                std::uint64_t fingerprint) noexcept;
  // Disposable accepted font bytes for immutable output, never font paths.
  [[nodiscard]] TextFontResources accepted_text_fonts(const Uuid& text) const;
  void set_output_fonts(std::unordered_map<std::string, TextFontResources> resources);
  void set_output_artboard(Uuid id) { output_artboard_ = std::move(id); }
  // Output evaluation leaves Guide objects out, as if hidden (Stage 12a).
  void set_exclude_guides(bool exclude) noexcept { exclude_guides_ = exclude; }
  void refresh_fonts(std::uint64_t environment_generation,
                      std::vector<std::string> available_families = {},
                      std::vector<Uuid> affected_texts = {});
  void set_text_cache_budget(std::size_t bytes) noexcept;
  // Data Sources (data-sources.md 3.2, 10.1): the pinned tables later frames read. Sources whose
  // revision changed against the previous tables invalidate exactly their reader owners in
  // `document`; the tables' identity is part of the playback cache identity.
  void set_data_tables(std::shared_ptr<const DataTableSnapshot> tables, const Document& document);
  [[nodiscard]] const DataTableSnapshot* data_tables() const noexcept { return data_tables_.get(); }
  void set_quality(EvaluationQuality quality) noexcept;
  [[nodiscard]] bool set_view_scale(double device_pixels_per_document_unit) noexcept;
  [[nodiscard]] EvaluationQuality quality() const noexcept;
  // Ends waits for shared analyses (Depth, Optical Flow, video cadence) once requested,
  // e.g. a cancelled output job; the analyses keep running for their other clients.
  void set_video_analysis_stop(std::stop_token stop) noexcept { video_analysis_stop_ = std::move(stop); }
  private:
   struct MaskSourceCacheEntry {
     Uuid source;
     MaskStage stage; bool uncomposited{};
     std::shared_ptr<const EvaluatedScene> scene;
     std::string channel;  // A Material channel capture (material_object_surface.hpp).
     Uuid viewer;          // A Material Viewer capture (the 3D Preview panel's display).
   };
   std::vector<MaskSourceCacheEntry> mask_sources_;
   // Matte scenes of Cryptomatte Masks by captured source scene and matte list, so an
   // unchanged matte keeps its scene (and the renderer its matte texture) across frames.
   struct CryptomatteSceneEntry {
     std::weak_ptr<const EvaluatedScene> base;
     std::vector<std::string> mattes;
     bool display{};  // the Mask mode ID Colors scene, not the matte
     std::shared_ptr<const EvaluatedScene> scene;
   };
   std::vector<CryptomatteSceneEntry> cryptomatte_scenes_;
   // Packed metallic/roughness captures of the last publication by their two channel captures,
   // so an unchanged pair keeps its scene (and the renderers its texture) across frames.
   struct PackedChannelsEntry {
     std::string key;
     std::shared_ptr<const EvaluatedScene> metallic;
     std::shared_ptr<const EvaluatedScene> roughness;
     std::shared_ptr<const EvaluatedScene> scene;
   };
   std::vector<PackedChannelsEntry> packed_material_channels_;
   std::shared_ptr<std::vector<MaskSourceCacheEntry>> mask_pending_sources_;
   const Document* mask_source_document_{}; bool mask_temporal_capture_{true};
   bool edge_smoothing_temporal_capture_{true};
   void bind_mask_sources(const Document&, EvaluatedScene&, std::optional<EvaluationWarning>&);
   std::shared_ptr<InflatePreparedCache> inflate_prepared_cache_;
   std::shared_ptr<FitCurveCache> fit_curve_cache_;
   std::shared_ptr<EffectFieldMapCache> effect_field_maps_;
   EffectFieldMapCache* bind_scene_effect_fields(const Document&, EvaluatedScene&, bool capture);
   void begin_extend_frame(const Document&, double, std::vector<Uuid>&);
   bool capture_extend_input(const GenerateModifierIntent&, const Uuid&, AffineTransform, const std::vector<DrawItem>&);
   std::vector<geometry::ExtendCurveSample> sample_extend_inputs(const GenerateModifierIntent&, const Uuid&,
       std::span<const DrawItem* const>, std::optional<EvaluationWarning>&);
   std::shared_ptr<ExtendStabilizationState> extend_stabilization_;
   bool begin_trail_frame(const Document&, double, std::optional<Uuid>, std::vector<Uuid>&);
   std::vector<DrawItem> apply_trail(const Document&, const GenerateModifierIntent&, const ArtboardIntent&,
       const Uuid&, AffineTransform, std::span<const DrawItem>, const PointSourceResolver&,
       std::optional<EvaluationWarning>&, bool);
  std::shared_ptr<TrailEvaluationState> trail_state_;
  std::shared_ptr<struct AutomataEvaluationState> automata_state_;
  void bind_echo_history(const Document&, double, std::optional<Uuid>, EvaluationResult&);
  void bind_image_trace_history(const Document&, const Uuid& artboard, std::vector<DrawItem>&);
  bool image_trace_source_capture_{};
  // Temporal history captures on the paused canvas: provisional video frames ask their source
  // for a background exact decode (VideoFrameSource::request_exact).
  bool exact_video_requests_{};
  std::optional<double> echo_frame_;
  std::uint64_t temporal_source_revision_{};
  // Exact captures of each frozen Temporal Shift, by owner and effect. Its source times
  // do not follow the playhead, so they stay valid while the authored document and the
  // requested times are unchanged: scrubbing and playback never recapture or show a
  // provisional frame from the decoder (echo_evaluator.cpp).
  struct FrozenTemporalCapture final {
    Uuid document;
    std::uint64_t revision{};
    EvaluationQuality quality{};
    double view_scale{};
    std::vector<double> times;
    std::vector<EvaluatedTemporalSample> samples;
  };
  std::unordered_map<std::string, FrozenTemporalCapture> frozen_temporal_;
  std::optional<Rect> echo_previous_bounds_;
  std::shared_ptr<RectangleEvaluator> echo_evaluator_;
  // Motion Blur, Object + deformation: evaluates the shutter's snapshot times (FX-012).
  std::shared_ptr<RectangleEvaluator> deformation_evaluator_;
  // The quality its snapshots were taken at: interactive frames take fewer of them.
  EvaluationQuality deformation_quality_{};
  std::shared_ptr<DatamoshEvaluationState> datamosh_state_;
  void bind_datamosh_history(const Document&, DrawItem&, EvaluatedEffect&, const EvaluatedPaintScope*, double);
  std::unordered_map<std::string, std::shared_ptr<const ImagePixels>> image_pixels_;
  std::unordered_map<std::string, std::shared_ptr<const SoundAudioData>> sound_audio_;
  void prune_sound_audio(const Document& document);
  struct CacheEntry final {
    double width{};
    double height{};
    double radius{};
    std::shared_ptr<const CanonicalPath> path;
    std::vector<PatternGridMember> pattern_members{};
    std::shared_ptr<const std::string> barcode_diagnostic{};
  };
  std::shared_ptr<BarcodeRuntime> barcode_runtime_;
  friend class EvaluationSession;
  bool retain_barcode_runtime_{};
  std::unordered_map<std::string, std::shared_ptr<const CanonicalPath>> physics_deformed_paths_;
  std::unordered_map<std::string,AffineTransform> physics_clone_poses_;
  // Broken Breakable clones by clone id, with document-space fragment matrices.
  std::unordered_map<std::string,std::shared_ptr<const PhysicsFracture>> physics_clone_fractures_;
  std::vector<DrawItem> physics_clone_rest_;
  std::vector<DrawItem> physics_loom_rest_;
  void prepare_clone_rest(const Document&);
  void apply_clone_poses(const Document&,std::vector<DrawItem>&);
  // Replaces each broken Breakable leaf's geometry with its fragments at this frame.
  void apply_physics_fractures(const Document&,const std::vector<PhysicsFracture>&,std::vector<Uuid>& changed);
  void apply_loom_rope_scene(const GenerateModifierIntent&,std::vector<DrawItem>&,bool);
  struct TextCacheEntry final {
    std::uint64_t shape_fingerprint{};
    std::shared_ptr<const EvaluatedTextLayout> layout;
    std::shared_ptr<const CanonicalPath> path;
    std::shared_ptr<const CanonicalPath> clip_path;
    std::size_t bytes{};
    std::uint64_t sequence{};
  };
  struct BendCacheEntry final {
    std::weak_ptr<const CanonicalPath> input;  // pruning only: the key holds its content
    std::shared_ptr<const CanonicalPath> output;
    std::uint64_t reference_fingerprint{};
  };
  struct BendLastValid final {
    std::shared_ptr<const CanonicalPath> path;
    std::shared_ptr<const TextPaintPlan> text_paint_plan;
    std::shared_ptr<const CanonicalPath> clip_path;
    std::vector<EvaluatedAppearanceLayer> appearance_layers;
  };
  struct BooleanCacheEntry final {
    std::shared_ptr<const CanonicalPath> output;
    std::uint64_t fingerprint{};
    ContentFingerprint configuration;  // one entry per owner configuration
  };
  struct BooleanLastValid final {
    std::shared_ptr<const CanonicalPath> path;
    std::vector<EvaluatedAppearanceLayer> layers;
    std::uint64_t fingerprint{};
  };
  struct GenerateCachePath final {
    std::shared_ptr<const CanonicalPath> path;
    std::uint8_t role{};
    std::optional<std::size_t> source_index;
    std::optional<std::uint32_t> member_slot;
    // Published output after generated-selection tagging; hits reuse it while
    // the entry's selection settings match instead of copying and retagging.
    std::shared_ptr<const CanonicalPath> selected{};
  };
  struct GenerateCacheEntry final {
    std::vector<std::weak_ptr<const CanonicalPath>> inputs;  // pruning only
    std::vector<GenerateCachePath> paths;
    std::uint32_t member_slots{};
    GenerateModifierKind selected_kind{};
    OutlineOutputMode selected_outline_mode{};
    GeneratedSelectionOutputs selected_outputs;
  };
#include "vecto/core/evaluator_subtree_cache.inc"
  void clear_text_cache() noexcept;
  std::vector<DrawItem> make_dimension_items(const Document&, const GroupIntent&, const ArtboardIntent&, const Uuid&, AffineTransform,
      EvaluationMetrics&, std::optional<EvaluationWarning>&, const GeometryReferenceResolver&, bool& reference_scope);
  void prepare_path_length_materials(
      DrawItem& item, EvaluationMetrics& update,
      std::optional<EvaluationWarning>& warning);
  void enforce_text_cache_budget(EvaluationMetrics* update = nullptr) noexcept;
  [[nodiscard]] std::optional<DrawItem> make_text_item(
      const Document& document, const TextIntent& text, const ArtboardIntent& artboard,
      const Uuid& owner, AffineTransform world_matrix, EvaluationMetrics& update,
      std::optional<EvaluationWarning>& warning);
  [[nodiscard]] std::optional<DrawItem> make_path_item(
      const PathIntent& path, const BasePaint& paint, const ArtboardIntent& artboard,
      const Uuid& owner, AffineTransform world_matrix, EvaluationMetrics& update,
      std::optional<EvaluationWarning>& warning, ParallelWalkWrites* writes = nullptr);
  [[nodiscard]] std::optional<DrawItem> make_primitive_item(
      const PrimitiveIntent& primitive, const BasePaint& paint, const ArtboardIntent& artboard,
      const Uuid& owner, AffineTransform world_matrix, EvaluationMetrics& update, std::optional<EvaluationWarning>& warning,
      std::vector<PatternGridMember>* members = nullptr, ParallelWalkWrites* writes = nullptr, const PrimitivePointFields* points = nullptr);
  [[nodiscard]] std::vector<DrawItem> apply_boolean(
      const Document& document, const BooleanIntent& boolean,
      const ArtboardIntent& artboard,
      const Uuid& owner, AffineTransform boolean_matrix,
      std::vector<DrawItem> items, EvaluationMetrics& update,
      std::optional<EvaluationWarning>& warning, std::optional<EvaluationWarning>& nonfatal_warning);
  // Live Fill: fills under the group's line art (docs/features/fill.md).
  [[nodiscard]] std::vector<DrawItem> apply_live_paint(const Document& document, const GroupIntent& group,
      const ArtboardIntent& artboard, const Uuid& owner, AffineTransform group_matrix, std::vector<DrawItem> items,
      std::optional<EvaluationWarning>& nonfatal_warning);
  // The fills a Live Fill draws on `lines`: the face under its own position, then its clicked fills.
  [[nodiscard]] std::vector<DrawItem> live_fill_items(const Document& document, const GroupIntent& group,
      const ArtboardIntent& artboard, const Uuid& owner, AffineTransform group_matrix, std::span<const DrawItem> lines,
      std::optional<EvaluationWarning>& nonfatal_warning);
  [[nodiscard]] std::vector<DrawItem> apply_generate(
      const Document& document, const GenerateModifierIntent& generate, const ArtboardIntent& artboard,
      const Uuid& owner, AffineTransform generate_matrix, std::vector<DrawItem> items, EvaluationMetrics& update,
      std::optional<EvaluationWarning>& warning, std::optional<EvaluationWarning>& nonfatal_warning,
      bool output_paint_visible = true, const PointSourceResolver& points = {}, const GeometryReferenceResolver& geometry = {},
      EvaluatedOccurrences* occurrences = nullptr, std::span<const EvaluatedOccurrences> source_occurrences = {});
  // apply_generate on the parts its Input selects; `residual`: each item's unselected contours.
  [[nodiscard]] std::vector<DrawItem> generate_items(const Document&, const GenerateModifierIntent&, const ArtboardIntent&,
      const Uuid& owner, AffineTransform, std::vector<DrawItem>, EvaluationMetrics&, std::optional<EvaluationWarning>&,
      std::optional<EvaluationWarning>&, bool, const PointSourceResolver&, const GeometryReferenceResolver&,
      EvaluatedOccurrences*, std::span<const EvaluatedOccurrences>, std::span<const std::shared_ptr<const CanonicalPath>> residual);
  // Repeat runs `chain`, its direct leaf modifiers, once per iteration (repeat_evaluator.cpp).
  [[nodiscard]] std::vector<DrawItem> apply_repeat(const Document& document, const GenerateModifierIntent& repeat,
      AffineTransform repeat_matrix, std::vector<DrawItem> source, const std::function<std::vector<DrawItem>(std::vector<DrawItem>, bool first)>& chain,
      std::optional<EvaluationWarning>& warning, std::optional<EvaluationWarning>& nonfatal_warning);
  [[nodiscard]] bool rebuild_scene(const EvalContext& eval,  // outlives the walk
      const Document& document, std::optional<Uuid> active_artboard,
      EvaluationMetrics& update, std::optional<EvaluationWarning>& warning,
      std::optional<EvaluationWarning>& nonfatal_warning,
      std::optional<Rect>& dirty, const Uuid* capture_root = nullptr,
      std::vector<DrawItem>* capture_output = nullptr, EvaluatedScene* capture_scene = nullptr,
      const Uuid* excluded = nullptr, std::shared_ptr<const EvaluatedPointSource>* capture_points = nullptr);
  std::shared_ptr<PointSourceCache> point_source_cache_; std::shared_ptr<class MaterialFieldMapCache> material_field_cache_;
  std::shared_ptr<DependencyIndex> dependency_index_;
  // The reverse-dependency index, synchronized with `document`.
  [[nodiscard]] const DependencyIndex& dependencies(const Document& document);
  FingerprintCache<CacheEntry> paths_;
  std::unordered_map<std::uint64_t, TextCacheEntry> text_cache_;
  // The shape each Text currently shows, per Clone-space copy (data-sources.md 9.6): a
  // copy evaluated with its own Field values must not evict the others' shapes.
  struct TextShapeSlot final {
    Uuid text;
    std::uint64_t copy{};  // 0 outside clone space, else the flattened ordinal + 1
    friend bool operator==(const TextShapeSlot&, const TextShapeSlot&) = default;
  };
  struct TextShapeSlotHash final {
    std::size_t operator()(const TextShapeSlot& slot) const noexcept {
      return std::hash<Uuid>{}(slot.text) ^ (std::hash<std::uint64_t>{}(slot.copy) * 0x9e3779b97f4a7c15ULL);
    }
  };
  [[nodiscard]] TextShapeSlot text_shape_slot(const Uuid& text) const noexcept;
  std::unordered_map<TextShapeSlot, std::uint64_t, TextShapeSlotHash> active_text_shapes_;
  std::unordered_map<Uuid, std::size_t> item_indices_;
  std::unordered_map<Uuid, std::size_t> artboard_indices_;
  FingerprintCache<BendCacheEntry> bend_cache_;
  std::unordered_map<std::string, BendLastValid> bend_last_valid_;
  FingerprintCache<BooleanCacheEntry> boolean_cache_;
  std::unordered_map<std::string, BooleanLastValid> boolean_last_valid_;
  std::unordered_map<Uuid, std::vector<DrawItem>> blend_last_valid_;
  // Live Paint faces per group by line-art fingerprint, and each fill's last
  // painted face for when its lines no longer enclose one (bounded).
  struct LivePaintCacheEntry { ContentFingerprint key; std::shared_ptr<const LivePaintFaces> faces; };
  std::unordered_map<Uuid, LivePaintCacheEntry> live_paint_cache_;
  std::unordered_map<Uuid, std::shared_ptr<const CanonicalPath>> live_paint_last_valid_;
  std::unordered_map<Uuid, std::uint64_t> active_boolean_fingerprints_;
  std::shared_ptr<PackingCache> packing_cache_;
  std::shared_ptr<struct CirclePackingCache> circle_packing_cache_;
  std::shared_ptr<struct PuzzleCache> puzzle_cache_;
  std::shared_ptr<MorphCache> morph_cache_;
  std::shared_ptr<KnifeCache> knife_cache_;
  // Cloner Time Offset (cloner_time_offset.cpp): per-Cloner lanes and their retained frames.
  std::shared_ptr<struct ClonerTimeOffsetCache> time_offset_cache_;
  unsigned time_offset_depth_{};
  struct TimeOffsetCapture* time_offset_capture_{};  // set while a lane walks its Cloner
  bool capture_keeps_nonfatal_{};  // set by capture_graph_branch(keep_nonfatal)
  [[nodiscard]] struct TimeShiftedBuckets time_shifted_cloner_sources(const Document& document,
      const GenerateModifierIntent& cloner, std::span<const double> delays, std::span<const Uuid> roots);
  FingerprintCache<GenerateCacheEntry> generate_cache_;
  std::unordered_map<Uuid, SubtreeCacheEntry> subtree_cache_;
  InstanceOverlaysSlot instance_overlays_;
  std::unordered_map<Uuid, PerspectiveRigCacheEntry> perspective_last_valid_;
  std::unordered_map<Uuid, std::pair<Rect, std::shared_ptr<const CanonicalPath>>> perspective_face_cache_;
  geometry::ArcLengthTableCache arc_length_cache_{256};
  std::optional<std::size_t> active_artboard_index_;
  EvaluatedScene scene_;
  // Borrowed only during fresh evaluation; evaluate_frame retains the cached owner.
  const EvaluatedScene* layer_revision_baseline_{};
#include "vecto/core/evaluator_navigation_state.inc"
  std::shared_ptr<SceneItemBufferPool> scene_item_buffers_;
  std::shared_ptr<SceneItemBufferPool> branch_item_buffers_;
  // Owned by this evaluator alone; a copied evaluator makes its own (scene_item_spare()).
  std::shared_ptr<SceneItemSpare> scene_item_spare_;
  [[nodiscard]] SceneItemSpare& scene_item_spare();
  EvaluationMetrics totals_;
  std::optional<std::string> fail_next_;
  std::optional<std::string> fail_next_bend_auxiliary_;
  std::optional<std::string> fail_next_boolean_;
  std::uint64_t document_revision_{}, structural_revision_{};
  // What the last publication drew, for the next one to compare with: an evaluation of the
  // same render revision and frame that republishes every item and paint scope as it was
  // draws the same picture (EvaluatedScene::dirty_region).
  std::uint64_t published_render_revision_{};
  double published_frame_{};
  bool paint_scopes_changed_{};  // the scene rebuild of this evaluation found other paint scopes
  std::vector<EffectSelection> effect_compare_targets_;
  bool effect_compare_masks_{};
  std::vector<Uuid> mask_display_targets_;
  MaskDisplay mask_display_{MaskDisplay::none};
  bool mask_display_combined_{};
  std::vector<std::pair<Uuid, std::vector<std::string>>> cryptomatte_preview_;
  std::vector<EffectSelection> history_unused_effects_; // History evaluators only.
  bool uncached_preview_{};
  bool stage_inspection_{};
  std::vector<Uuid> rest_bindings_;
  CanvasIsolation canvas_isolation_;
  std::vector<FxStagePreviewSource> fx_stage_preview_;
  std::vector<MaterialChannelRequest> material_channel_preview_;
  GraphChannelViews graph_channel_views_;
  bool rig_setup_{};
  std::shared_ptr<const GraphPrimitiveFields> graph_primitive_fields_;
  std::vector<Uuid> forced_invalidations_;
  std::vector<Uuid> effect_compare_invalidated_definitions_;
#include "vecto/core/evaluator_physics_state.inc"
  ObjectConstraintResult constraint_pass_;
  std::vector<AnimationSample> pose_writes_;
  // Spring and Delay history (constraint_secondary_motion.hpp), created on first use.
  std::shared_ptr<ConstraintSecondaryMotion> secondary_motion_;
#include "vecto/core/evaluator_animation_state.inc"
  std::stop_token video_analysis_stop_;
#include "vecto/core/evaluator_composition_state.inc"
#include "vecto/core/evaluator_workspace_state.inc"
  std::optional<std::unordered_map<std::string, TextFontResources>> output_fonts_;
  std::uint64_t font_environment_generation_{1};
  std::shared_ptr<const DataTableSnapshot> data_tables_;
  std::uint64_t text_cache_sequence_{};
  std::size_t text_cache_bytes_{};
  std::size_t text_cache_budget_{32U * 1024U * 1024U};
  std::vector<std::string> available_font_families_{"Noto Sans", "Noto Sans Arabic"};
  std::vector<Uuid> pending_text_invalidations_;
  std::string document_id_;
  EvaluationQuality quality_{EvaluationQuality::preview};
  // Set when a frame sampled an Optical Flow Field still being analyzed; parallel walks share it.
  struct PendingFlag { std::atomic<bool> value{}; PendingFlag() = default; PendingFlag(const PendingFlag&) {} PendingFlag& operator=(const PendingFlag&) { return *this; } } optical_flow_pending_;
  AppearanceProbeRenderer appearance_probe_renderer_;
  mutable std::shared_ptr<AppearanceProbeCache> appearance_probe_cache_;
  std::shared_ptr<struct HalftoneEvaluationCache> halftone_cache_;
  std::shared_ptr<struct ImageTraceEvaluationCache> image_trace_cache_;
  unsigned appearance_probe_depth_{};
  [[nodiscard]] AppearanceProbeResult sample_appearance(const Document&, const Uuid&, const Uuid&, std::span<const Point>);
  [[nodiscard]] AppearanceProbeResult sample_reference_appearance(const Document&, const Uuid&, const Uuid&, std::span<const Point>);
  // `solving_field`: the capture feeds that Field's solve, so it keeps nonfatal source warnings
  // and refuses to solve the same Field again further down.
  [[nodiscard]] std::optional<EvaluatedScene> capture_reference_scene(Document, const Uuid&, const Uuid&, double, std::string&,
      const Uuid* solving_field = nullptr) const;
  std::vector<Uuid> solving_fields_;  // Fields whose sources are being captured around this evaluator.
  double view_scale_{1.0};
  // Borrowed from evaluate_frame (the frame's inputs) and from evaluate/rebuild_scene (the walk).
  const EvalContext* frame_context_{}, *context_{};
  [[nodiscard]] const EvalContext& eval_context() const noexcept;
};

[[nodiscard]] CanonicalPath expand_canonical_stroke(
    const CanonicalPath& path, double width, StrokeCap cap, StrokeJoin join,
    double miter_limit, const std::vector<double>& dash_pattern = {},
    double dash_offset = 0.0);

[[nodiscard]] bool point_in_path(const CanonicalPath& path, Point local, bool close_open = false) noexcept;
[[nodiscard]] bool point_on_stroke(const CanonicalPath& path, Point local,
                                   double width, StrokeCap cap,
                                   double tolerance = 0.0) noexcept;
[[nodiscard]] bool hit_test_draw_item(const DrawItem& item, Point world,
                                      double view_tolerance = 0.0) noexcept;
// Topmost-first pick candidates at a workspace point: projected depth order inside
// 3D runs, reverse paint order elsewhere.
[[nodiscard]] std::vector<const DrawItem*> hit_order(const EvaluatedScene& scene, Point world);
// Pin-aware picks that also return the unpinned point: pick_draw_item / pick_scene_item (corner_pin.hpp).
[[nodiscard]] std::shared_ptr<const CanonicalPath> transform_canonical_path(
    const std::shared_ptr<const CanonicalPath>& path, AffineTransform transform);
// input_to_host maps source geometry into the cage/context frame before deformation.
[[nodiscard]] BendEvaluationResult evaluate_bend_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& bend,
    Rect scope_bounds, const BendEvaluationContext& context = {},
    AffineTransform input_to_host = {});
[[nodiscard]] Point bend_point(Point point, const BendIntent& bend,
                               Rect scope_bounds) noexcept;
[[nodiscard]] bool deformer_is_identity(const BendIntent& deformer) noexcept;
[[nodiscard]] DeformerPointMapResult map_deformer_point(
    Point point, const BendIntent& deformer, Rect scope_bounds,
    const BendEvaluationContext& context = {}) noexcept;
#include "vecto/core/evaluator_material_mapping_api.inc"
// Internal family dispatch is public only to keep modifier implementations split
// into navigable translation units; callers normally use evaluate_bend_path().
[[nodiscard]] Point advanced_deformer_point(Point point, const BendIntent& deformer,
                                            Rect scope_bounds,
                                            const BendEvaluationContext& context = {}) noexcept;
[[nodiscard]] BendEvaluationResult evaluate_advanced_deformer_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& deformer,
    Rect scope_bounds, const BendEvaluationContext& context = {});

struct BooleanEvaluationOptions final {
  EvaluationQuality quality{EvaluationQuality::preview};
  double tolerance{0.25};
  FillRule compound_fill_rule{FillRule::non_zero};
};

struct BooleanPathOperationResult final {
  std::shared_ptr<const CanonicalPath> path;
  std::optional<std::string> warning;
  std::size_t input_contours{};
  std::size_t input_segments{};
  std::size_t result_contours{};
  std::size_t result_segments{};
};
// Implemented behind the geometry adapter. Public and authoritative types stay
// application-owned; a production adapter may use Skia PathOps internally.
[[nodiscard]] BooleanPathOperationResult evaluate_boolean_paths(
    const std::vector<std::shared_ptr<const CanonicalPath>>& operands,
    BooleanMode mode, const BooleanEvaluationOptions& options = {});
// Resolve a filled path's internal overlaps while retaining holes. Output uses
// non-zero winding so independently normalized glyphs can be concatenated.
[[nodiscard]] BooleanPathOperationResult normalize_canonical_fill(
    const CanonicalPath& path);
[[nodiscard]] bool robust_boolean_backend_available() noexcept;
[[nodiscard]] std::vector<EvaluatedAppearanceEntry> resolve_appearance(
    const Document& document, const Uuid& owner,
    std::optional<EvaluationWarning>* warning = nullptr);
[[nodiscard]] std::vector<EvaluatedStyleProgram> resolve_style_effects(
    const Document& document, const Uuid& owner,
    std::optional<EvaluationWarning>* warning = nullptr);
[[nodiscard]] double effect_support_radius(double public_radius) noexcept;
[[nodiscard]] Rect effect_visual_bounds(Rect input, const EvaluatedEffect& effect,
                                        AffineTransform owner_to_document) noexcept;
// Where an FX Graph Merge draws `front` after its Front transform (the Transform FX's bounds).
[[nodiscard]] Rect merge_front_bounds(Rect front, const EvaluatedEffect& merge,
                                      AffineTransform owner_to_document) noexcept;
[[nodiscard]] Rect effect_stack_visual_bounds(Rect input,
    const std::vector<EvaluatedEffect>& effects, AffineTransform owner_to_document) noexcept;
[[nodiscard]] Rect bind_effect_input_bounds(Rect owner_local_input, std::vector<EvaluatedEffect>& effects,
                                           Rect reference = {}) noexcept;
void apply_appearance_program(const Document& document, const Uuid& owner,
                              DrawItem& item,
                              std::optional<EvaluationWarning>* warning = nullptr);
void bind_sdf_material_sources(
    const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>* warning = nullptr);
void bind_path_blur_sources(
    const EvalContext& eval, const Document& document, DrawItem& item, EvaluationQuality quality,
    std::optional<EvaluationWarning>* warning = nullptr);
[[nodiscard]] std::vector<EvaluatedPathBlurSegment> flatten_path_blur_source(
    const CanonicalPath&, AffineTransform, EvaluationQuality);
void bind_path_blur_sources(
    const EvalContext& eval, const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>* warning = nullptr);
void bind_effect_fields(const EvalContext&, const Document&, DrawItem&, EvaluationQuality, bool temporal_phase = false, EffectFieldMapCache* = nullptr);
void bind_effect_fields(const EvalContext&, const Document&, EvaluatedPaintScope&, EvaluationQuality, bool temporal_phase = false, EffectFieldMapCache* = nullptr);
// Conservative item-local Stroke reach, including profiles, joins and caps.
[[nodiscard]] double stroke_outward_extent(
    const EvaluatedAppearanceEntry& entry) noexcept;
[[nodiscard]] double stroke_outward_extent(
    const EvaluatedAppearanceLayer& layer) noexcept;
void update_appearance_visual_bounds(DrawItem& item);
// Whether two published draw items paint identically: the comparison behind the
// evaluator's scene damage. Renderers use it to retain unchanged subtrees.
[[nodiscard]] bool same_draw_item(const DrawItem& left, const DrawItem& right) noexcept;
// The same comparison without the identity of the outlines (`path`, `local_clip_path`), for
// items of evaluators that share no path cache: there an unchanged outline is a new
// allocation, and the caller compares outlines by content.
[[nodiscard]] bool same_draw_item_besides_outlines(const DrawItem& left, const DrawItem& right) noexcept;
// Whether two captures of a Material channel (EvaluatedScene::material_channels) draw the same
// image, whichever evaluator made each and at whatever quality: outlines, compiled FX
// schedules and the scenes of graph image sources are compared by content. The live frame
// and the frames the playback cache fills come from different evaluators, so an unchanged
// capture has another identity in each.
[[nodiscard]] bool same_material_channel_capture(const EvaluatedScene& left, const EvaluatedScene& right);
}  // namespace vecto::core

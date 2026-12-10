// Scene publication and manipulation proxies; included inside vecto::core.
struct EvaluatedScene;
struct Layer3DScene;
struct ResolvedSurfaceMaterial;
struct OutputPixelGrid;
// Disposable provenance. Outer generators preserve inner occurrence identities.
struct CloneOccurrence {
  Uuid cloner, source;
  std::string path;
  std::uint32_t index{};
  AffineTransform source_to_world, placement;
  // The clone's placement inside a 3D Layer when it has depth (Position Z, Rotation X/Y,
  // Scale Z), in the same generator-local space as `placement`; empty when it has none.
  std::optional<SpatialMatrix> spatial_placement{};
  friend bool operator==(const CloneOccurrence&,const CloneOccurrence&)=default;
};
// What a Material's Clone Info node reads (shader-graph.md 5.3): the Cloner's and its
// Effectors' values for one clone. Nested Cloners: the outermost clone's identity and
// placement; colors compose like the paint they vary.
struct CloneShading final {
  // The Cloner/Effector color with their Hue, Saturation and Lightness applied (white
  // when they set none); alpha is the clone's Opacity.
  Color color{1.0, 1.0, 1.0, 1.0};
  double hue{};         // Degrees added (Effector Hue).
  double saturation{};  // Added, -1..1 (Effector Saturation).
  double lightness{};   // Added, -1..1 (Effector Lightness).
  double value{1.0};    // The Value channel, 0..1.
  double opacity{1.0};
  std::uint32_t index{};      // The clone's index, as the Cloner numbers it.
  std::uint32_t member{};     // Its place among the shown clones, 0..count-1.
  std::uint32_t count{1};     // The shown clones.
  double random{};            // 0..1, stable per clone index.
  // The clone's placement in its Cloner's space after the Effectors: document pixels
  // (X right, Y down, Z away), degrees, factors. Z, Rotation X/Y and Scale Z are its depth.
  std::array<double, 3> position{}, rotation{}, scale{1.0, 1.0, 1.0};
  friend bool operator==(const CloneShading&, const CloneShading&) = default;
};
// Last complete viewport mesh, in document-world space. Never serialized/exported.
struct PhysicsMeshPreview final {
  Uuid owner;
  std::vector<Point> vertices;
  std::vector<std::array<std::size_t,2>> edges;
  std::size_t triangles{};
};
struct SpatialCard;
struct ParticleFrame;
struct ParticleSpatialPose;
struct ParticlePaint;
struct ParticleInstanceBatch;
struct EditorCameraView;
struct CameraView;
struct BlendContinuousEndpoints;
struct InstancePlacement;  // eval_context.hpp
struct DrawItem final {
  Uuid owner;
  std::shared_ptr<const CanonicalPath> path;
  TransformIntent artboard_transform;
  TransformIntent transform;
  Color color;
  Uuid artboard_owner;
  Rect local_bounds{};
  Rect transformed_bounds{};
  Rect visual_bounds{};
  std::optional<Rect> local_clip{};
  std::shared_ptr<const CanonicalPath> local_clip_path{};
  bool stale{};
  AffineTransform world_matrix{};
  Uuid source{};
  std::optional<std::uint32_t> loom_strand{}; // stable generated strand identity, not a document object
  std::shared_ptr<const EvaluatedTextLayout> text_layout{};
  std::shared_ptr<const TextPaintPlan> text_paint_plan{};
  double text_path_scale{1.0};
  std::vector<Uuid> modifiers{};
  std::vector<ModifierMapping> modifier_mappings{};
  // Disposable plane-space curve for source-space authoring (Width, gradients,
  // curve tools). The displayed path above remains evaluated geometry.
  std::shared_ptr<const CanonicalPath> perspective_source_path{};
  // Sampled 3D source retained by occurrences; the planar path is only its
  // selection footprint. Both solid renderers evaluate this same source.
  std::shared_ptr<const Parametric3DIntent> parametric_3d{};
  // A parametric 3D primitive's Material: its own or an inherited Material tag, else the
  // matte fallback (SurfaceMaterialFamily::resolve_object). Absent for every other item.
  std::shared_ptr<const ResolvedSurfaceMaterial> surface_material{};
  std::shared_ptr<const DrawItem> perspective_source_item{};
  std::optional<ProjectiveTransform> perspective_source_to_world{};
  EvaluatedSharedVector<EvaluatedAppearanceLayer> appearance_layers{};
  EvaluatedAppearanceProgram appearance_program{};
  EvaluatedSharedVector<EvaluatedStyleProgram> style_program{};
  std::vector<ObjectCompositeScope> composite_scopes{};
  // Bottom-up hierarchy clip exclusions; never affect opacity or isolation.
  std::optional<Uuid> ignore_parent_clip{};
  bool ignore_ancestor_clips{};
  bool appearance_resolved{};
  // Mesh shared edges stay centered; boundary contours use the authored alignment.
  bool independent_stroke_contours{};
  // Hidden descendants can remain disposable geometry inputs to a live Path
  // Outline without becoming paint-visible scene items.
  bool paint_visible{true};
  bool canonical_filled_region{true};
  // Disposable Cloner occurrence metadata. Geometry and resolved appearance
  // remain shared through immutable pointers/program storage; no document node
  // exists for an occurrence.
  bool generated_instance{};
  bool particle_instance{}; // Solved artboard poses never inherit the emitter again.
  std::shared_ptr<const ParticlePaint> particle_paint{}; // Compact tint of shared solid artwork.
  // Interactive planar particle population: one item, compact per-instance poses.
  // Bounds are world-space unions; consumers needing members expand it.
  std::shared_ptr<const ParticleInstanceBatch> particle_batch{};
  bool halftone_mark{}; // Built-in vector mark eligible for bounded viewport batching.
  // Ordered whole members of the outermost generating collection. Every draw
  // item in a member shares this pair, irrespective of its number of contours.
  std::uint32_t member_index{};
  std::uint32_t member_count{1};
  // Graph geometry marked by Set Appearance nodes (GraphGeometry::Member): the nodes whose fills
  // and whose strokes draw this item in place of its owner's. Empty keeps the owner's.
  Uuid graph_fill_appearance{};
  Uuid graph_stroke_appearance{};
  // The per-shape values of those looks (GraphGeometry::Member::appearance_values).
  std::shared_ptr<const GraphAppearanceValues> graph_appearance_values{};
  // Effector Draw Order offset of this member, consumed (reset) by its generator's paint-order sort.
  double member_draw_order{};
  std::optional<Uuid> knife_piece_owner{};
  std::uint32_t knife_piece_index{};
  bool knife_piece_boundary{}; // Original edge paint belonging to this filled piece.
  std::optional<Uuid> continuous_blend_owner{}; double continuous_blend_parameter{};
  BlendColorSpace blend_color_space{BlendColorSpace::oklch};
  bool blend_longest_hue_route{};
  std::shared_ptr<const CanonicalPath> continuous_blend_path{};
  std::shared_ptr<const BlendProgressRamp> continuous_blend_fill_progress{};
  // Color Spline tangents of this sample's segment (solid fills); null is Linear.
  std::shared_ptr<const BlendColorSplineSegment> continuous_blend_color_spline{};
  // The true sources of a sweep covering part of its transition (Blend Start,
  // End and Offset); null when the first and last samples are the sources.
  std::shared_ptr<const BlendContinuousEndpoints> continuous_blend_endpoints{};
  std::uint32_t instance_index{};
  std::uint32_t instance_source_index{};
  Uuid instance_source_root{};
  std::vector<CloneOccurrence> clone_occurrences{}; // Innermost first.
  // Clone Info values of a Cloner member (shared by its items); null outside Cloners.
  std::shared_ptr<const CloneShading> clone_shading{};
  OccurrenceExpansionPath expansion_path{};
  // The Instances this item is drawn for, innermost first: their FX place Fields inside an
  // Instance's source with that Instance. Null outside Instances.
  std::shared_ptr<const std::vector<InstancePlacement>> instance_placements{};
  std::vector<SelectionSetRef> instance_selections{}; // Whole-member masks keep source geometry shared.
  ClonerViewportDisplay instance_viewport_display{ClonerViewportDisplay::full};
  bool instance_show_index{};
  DrawRole role{DrawRole::fill};
  std::optional<StrokeIntent> stroke{};
  std::string image_key{};
  std::shared_ptr<const ImagePixels> image_pixels{};
  bool image_pending{}; // Held asynchronous video preview; never a cacheable frame.
  std::optional<ScanCleanup> scan_cleanup{}; // Paper Cleanup of a streamed scan (Stage 12a)
  // Source frame and domain of the dropped image_pixels in a cached full frame (see displayed_source_plate).
  std::shared_ptr<const SourcePlate> image_plate{};
  // Fractional retimed video source time: frame B plus interpolation settings.
  std::shared_ptr<const VideoRetimeDraw> video_retime{};
  std::shared_ptr<const VideoProvenance> video_provenance{};
  // Paint Layer raster: immutable tiles shared with document intent.
  std::shared_ptr<const PaintRaster> paint_raster{};
  // Deformer warp of an image or paint cel; positions are in this item's local
  // space, rest positions in the source frame the pixels are laid out in.
  std::shared_ptr<const RasterWarpMesh> raster_warp{};
  // Scalar channels for Data Gradient fills (fluid speed, foam...), item-local.
  std::shared_ptr<const DataGradientField> data_field{};
  // Temporal Filter Layer input: immutable evaluated paint only, never document state.
  std::shared_ptr<const EvaluatedScene> filter_input{};
  // This item stands for an FX Layer's scope: its input is the artwork behind the layer.
  bool reached_artwork_input{};
  bool composition_input{};
  // Maze-local immutable solution, independent of its optional red preview paint.
  std::shared_ptr<const CanonicalPath> maze_solution{};
  std::shared_ptr<const SpatialCard> spatial_card{};
  // Independent evaluated particle plane, retained across camera-only reprojection.
  std::shared_ptr<const ParticleSpatialPose> particle_pose{};
};
struct BlendContinuousEndpoints final {
  DrawItem a;
  DrawItem b;
};

// Evaluator-internal run of items shared between the subtree cache and the
// branches built from it, never part of a scene. Readers apply `offset`, a
// world-space translation, to every item (see translate_draw_item).
struct DrawItemRun final {
  EvaluatedSharedVector<DrawItem> items;
  Point offset{};
};

// Half-open ranges into scene.items. Includes existing opacity/isolation scopes
// so filters and hierarchy compositing share a single ordered render program.
struct EvaluatedPaintScope final {
  Uuid owner;
  std::size_t begin{}, end{}, order{};
  Rect input_bounds{}, visual_bounds{};
  double opacity{1.0};
  BlendMode blend_mode{BlendMode::pass_through};
  bool linear_blend{};  // Group Blend Math Linear: the contents blend in linear channels.
  std::vector<EvaluatedStyleProgram> filters;
  bool filter_layer{};
  // An FX Layer, unlike a Group with FX: the range is artwork it reached behind itself.
  bool reaches_artwork{};
  std::optional<Rect> clip;
  AffineTransform clip_to_world;
  std::shared_ptr<const EvaluatedShapeClip> shape_clip;
  // Source-world to output-world projection of an instanced prototype's clip.
  std::optional<ProjectiveTransform> particle_clip_projection;
  // A single card's own opacity/blend is composited at each depth fragment,
  // rather than becoming a hierarchy-ordered boundary between spatial cards.
  bool depth_ordered_card{};
  SolidFrameOccurrence occurrence{};
  // Pattern output: the range's items are drawn only through this repeated tile.
  std::shared_ptr<const EvaluatedPatternTile> pattern;
  friend bool operator==(const EvaluatedPaintScope&, const EvaluatedPaintScope&) = default;
};

struct EvaluatedArtboard final {
  Uuid id;
  std::string name;
  double width{};
  double height{};
  TransformIntent transform;
  Color color{255, 255, 255, 255};
  Rect world_bounds{};
  std::array<Point, 4> world_quad{};
  bool active{};
  ArtboardSeamless seamless{ArtboardSeamless::off};
  // The tile a seamless board repeats, board-local; empty means the whole board.
  // Output bleed grows the board around the authored page, which stays the tile.
  Rect seamless_page{};
  // The board's Material Output Size (procedural-materials.md, MAT-013): texture pixels on
  // the board's longer side; 0 when the board holds no Material.
  std::uint32_t material_output_size{};
  // The size the canvas, the 3D Preview and material tags draw that Material at: Output Size
  // limited by its Preview Size (material_preview_texture_size); 0 without a Material.
  std::uint32_t material_preview_size{};
  // That Material, whose graph the canvas draws from one preview-size texture; empty without one.
  Uuid material{};
  friend bool operator==(const EvaluatedArtboard&, const EvaluatedArtboard&) = default;
};

// Disposable branch geometry used only for direct manipulation. Every visible
// authoritative hierarchy node contributes a proxy before procedural parents
// replace its render output, so descendant transform handles remain available
// through current and future modifiers.
struct ManipulationProxy final {
  Uuid owner;
  Rect local_bounds{};
  AffineTransform world_matrix;
  // Ordered pointwise mappings applied after the authoritative source. Canvas
  // parameter widgets use these mappings even when a procedural parent has
  // replaced every source DrawItem.
  std::vector<ModifierMapping> modifier_mappings;
  // Disposable empty-parent handle frame, never procedural geometry bounds.
  bool empty_parent{false};
  friend bool operator==(const ManipulationProxy&,
                         const ManipulationProxy&) = default;
};

struct EvaluatedPointSource final {
  std::vector<PointCloudPoint> points;
  std::optional<Rect> bounds;
  std::optional<std::string> warning;
};
using GeometryReferenceResolver = std::function<std::vector<DrawItem>(const Uuid&)>;
using PointSourceResolver = std::function<std::shared_ptr<const EvaluatedPointSource>(const Uuid&)>;
struct SpatialFragment final {
  std::size_t item{};
  std::vector<Point> polygon; // Output workspace world, convex depth fragment.
  // outer_edges[i]: edge i -> i+1 lies on the card outline, not on a depth split.
  std::vector<bool> outer_edges;
};
struct SpatialRun final {
  std::size_t begin{}, end{};
  std::vector<SpatialFragment> fragments; // Back to front, stable hierarchy ties.
};
// Editor-only onion skin: a neighbouring distinct drawing of a Drawing Layer.
// Drawn tinted beneath the artwork; never hit-tested or rendered to output.
struct OnionGhost final {
  std::vector<DrawItem> items;
  bool previous{};
  double opacity{};
  Color tint{};
  Uuid drawing{};  // the ghosted drawing (shift-and-trace offsets are keyed by it)
  bool pinned{};
  AffineTransform trace{};  // shift-and-trace: world-space offset applied when drawn
};
// Editor-only Tween bar match line (world space): a point of key cel A and its partner
// on key cel B; `pair` numbers the shape pair for coloring. Never rendered to output.
struct TweenMatchLine final {
  Point a, b;
  std::uint32_t pair{};
  friend bool operator==(const TweenMatchLine&, const TweenMatchLine&) = default;
};
struct EvaluatedScene final {
  // Canvas-only intermediate outputs, published by the evaluation worker.
  std::vector<std::pair<FxStagePreviewSource, std::shared_ptr<const EvaluatedScene>>> fx_stage_previews;
  // Material channels the scene's meshes read (material_object_surface.hpp), by capture key:
  // the Material alone showing that channel, which the renderers draw into the mesh texture.
  std::vector<std::pair<std::string, std::shared_ptr<const EvaluatedScene>>> material_channels;
  PlaybackFrameKey playback;
  PlaybackValue playback_image;
  std::string playback_view;
  // Lifetime token for bounded renderer scope caches; new evaluated inputs get
  // a new token. Copies of an immutable scene share it.
  std::shared_ptr<const std::uint8_t> paint_identity;
  // ICC-008: the document CMYK converter (null: uncalibrated fallback). Renderers
  // install it on their thread so CMYK paint resolves as it did during evaluation.
  std::shared_ptr<const CmykConverter> cmyk_converter;
  // Named-ink alternates sampled for this frame; renderers install it with the converter.
  std::shared_ptr<const InkTable> ink_table;
  // Document blend-mode domain; renderers install it like the CMYK converter.
  // Nested filter/mask scenes leave it unset and keep the outer one.
  std::optional<BlendModeSpace> blend_mode_space;
  // Document compositing precision (canvas/output target), installed like the blend space.
  std::optional<CompositingPrecision> compositing_precision;
  // Pixel-art output of one render setting (output_pixel_grid.hpp); null elsewhere.
  std::shared_ptr<const OutputPixelGrid> pixel_grid;
  // Effective precision of objects in branches with a Precision override; other
  // objects use compositing_precision. Null when no object overrides it.
  std::shared_ptr<const std::unordered_map<Uuid, CompositingPrecision>> object_precision;
  std::unordered_map<Uuid, std::shared_ptr<const EvaluatedPointSource>> point_sources;
  // Evaluated cutter guides in the consuming Slice Extend modifier's local space.
  std::unordered_map<Uuid, std::shared_ptr<const CanonicalPath>> slice_cutter_paths;
  // Mesh Rig Bindings solved at this frame, in each binding's own space (canvas mesh overlay).
  std::unordered_map<Uuid, std::shared_ptr<const PuppetPlan>> rig_mesh_plans;
  std::uint64_t generation{};
  std::uint64_t document_generation{};
  EvaluationQuality quality{EvaluationQuality::preview};
  Rect artboard_bounds{};
  double artboard_width{};
  double artboard_height{};
  TransformIntent artboard_transform;
  Color artboard_color{255, 255, 255, 255};
  std::vector<EvaluatedArtboard> artboards;
  // Frame publications share the display list; writable access isolates edits.
  EvaluatedSharedVector<DrawItem> items;
  std::vector<OnionGhost> onion_ghosts;
  std::vector<TweenMatchLine> tween_match_lines;
  std::vector<EvaluatedPaintScope> paint_scopes;
  std::shared_ptr<const Layer3DScene> layers_3d;
  // The output camera each artboard's 3-D cards are projected through on this frame, graph writes
  // included (a Solved Camera's pose and lens). An editor-camera reprojection keeps it, so the canvas
  // can draw that camera's gizmo from a free view.
  std::vector<std::pair<Uuid, std::shared_ptr<const CameraView>>> output_cameras;
  EvaluatedOccurrences occurrences;
  std::vector<SpatialRun> spatial_runs;
  std::vector<ManipulationProxy> manipulation_proxies;
  std::vector<Uuid> stale_perspective_grids;
  std::vector<PerspectivePlaneMapping> perspective_planes;
  // What changed since the scene published just before this one, unless `full_redraw`. An
  // empty rectangle says the picture is that scene's: only handles, labels or other editor
  // state differ. No value means the change is not known, and readers redraw the scene.
  std::optional<Rect> dirty_region;
  std::vector<std::size_t> dirty_item_indices;
  bool full_redraw{true};
};

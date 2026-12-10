#pragma once
// Paint Layer commands: creating and painting Paint Layers, their pixel format, resampling and
// resolution, and pixel selections on them.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/paint_field.hpp"
#include "vecto/core/paint_liquify.hpp"
#include "vecto/core/paint_fill.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
struct ContentFillImage;

// Renders `scene` (already reduced to one branch) into width x height pixels with
// workspace point `origin` at pixel (0, 0) and `scale` pixels per unit, artboard
// backgrounds transparent. Rows of linear premultiplied pixels stream to `row`
// in order. The desktop supplies it from the Final output renderer.
using RasterRowConsumer = std::function<void(std::uint32_t, std::span<const PaintPixel>)>;
using BranchRasterizer = std::function<ActionResult(const EvaluatedScene&, Point origin, double scale,
                                                    std::uint32_t width, std::uint32_t height,
                                                    const RasterRowConsumer& row)>;

// Edit › Trim: the edge each object is trimmed to, in its own artboard's space.
enum class TrimBounds : std::uint8_t { artboard, bleed };
// An object Trim left unchanged. `code` is a stable token for the API; `reason`
// completes a sentence starting with the object's name.
struct TrimSkip final {
  Uuid id;
  std::string name, code, reason;
};
struct TrimReport final {
  ActionResult result;
  std::vector<Uuid> trimmed;
  std::vector<TrimSkip> skipped;
  std::size_t inside{};  // Objects that already end inside the bounds; left as they are.
};
// Trim works on still images and Paint Layers. Video, image sequences, 3D references
// and audio are not trimmed.
[[nodiscard]] bool trim_applies(const Document&, const Uuid&) noexcept;
// Every object in the document Trim works on, for Trim All.
[[nodiscard]] std::vector<Uuid> trim_targets(const Document&);

// A Live Paint group's faces in its own space, and that space's world matrix.
struct LivePaintView final {
  std::shared_ptr<const LivePaintFaces> faces;
  AffineTransform to_world;
};

// A drawing's line art and its Color layer (both the layer itself outside one).
struct DrawingSublayers final {
  Uuid lines, areas;
};

// What Convert to Indexed Color would make: its entry count (above the limit it
// is refused) and the partly transparent pixels that keep their alpha as coverage.
struct IndexedConversionSummary final {
  std::size_t colors{}, soft_pixels{};
};

// Owned by Editor as `paint_layers`; borrows the owning Editor, which outlives it.
class PaintLayerCommands final {
 public:
  explicit PaintLayerCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PaintLayerCommands(const PaintLayerCommands&) = delete;
  PaintLayerCommands& operator=(const PaintLayerCommands&) = delete;
  // Creates an empty Paint Layer whose local origin is the creation target's origin.
  ActionResult create_paint_layer(CreationMode mode = CreationMode::normal);
  // Begin a stroke on the selected layer/cel, creating a layer when needed.
  // Cancellation and undo remove its first stroke and layer together.
  ActionResult begin_paint_layer_stroke(std::string label);
  // Painting replaces a Paint Layer's tiles while a transaction is open; commit
  // once per stroke so each stroke is one undo step.
  ActionResult stream_paint_layer_tiles(const Uuid& layer, PaintTileMap tiles);
  // A finished stroke's result arriving late: replaces the layer's pixels within the
  // stroke's own undo step, only while the layer still holds `expected` and no edit is open.
  bool refine_paint_layer_tiles(const Uuid& layer, const PaintTileMap& expected, PaintTileMap tiles);
  // Liquify's session for a layer holding `pixels`: strokes continue it while the
  // layer still holds what its last stroke left, and otherwise (undo, another
  // tool) a new one starts from what is there.
  [[nodiscard]] std::shared_ptr<PaintLiquifySession> liquify_session(const Uuid& layer, const PaintTileMap& pixels);
  // After a stroke, its sessions continue from the pixels it left. A session that could
  // not warp or commit ends, as its field no longer matches them. False if the GPU failed.
  [[nodiscard]] bool finish_liquify_sessions(bool committed);
  // Frees the sessions' textures; the next Liquify stroke starts over.
  void clear_liquify_sessions() noexcept { liquify_sessions_.clear(); }
  // A layer's Liquify snapshot: pixels Reconstruct can always return to, whatever
  // happened since. Session state: not an undo step, not saved with the document.
  void set_liquify_snapshot(const Uuid& layer, PaintTileMap pixels);
  // Also ends the layer's Liquify session, so Reconstruct has nothing left to return to.
  void clear_liquify_snapshot(const Uuid& layer);
  [[nodiscard]] bool has_liquify_snapshot(const Uuid& layer);
  // How a Reconstruct stroke on a layer holding `pixels` works. With `snapshot` it
  // brushes those pixels back. Otherwise it unwinds the warp field if `unwinds`:
  // when the session still leads back to the snapshot, or there is no snapshot and
  // the session continues. Neither means there is nothing to restore.
  struct LiquifyReconstruct final {
    std::shared_ptr<const PaintTileMap> snapshot;
    bool unwinds{};
  };
  [[nodiscard]] LiquifyReconstruct liquify_reconstruct(const Uuid& layer, const PaintTileMap& pixels);
  [[nodiscard]] const PixelSelectionState& pixel_selection_state() const noexcept;
  // The active selection on `layer`'s own pixel grid, or null when nothing is
  // selected. A layer on another grid gets a cached reprojection; the pointer stays
  // valid until the selection changes. Failed projection returns an empty mask
  // that blocks writes, retaining the original selection.
  [[nodiscard]] const PixelMask* pixel_selection_for(const Uuid& layer) const;
  // A Paint Layer's pixel grid in world space at the displayed frame.
  [[nodiscard]] std::optional<AffineTransform> paint_pixels_to_world(const Uuid& layer) const;
  [[nodiscard]] std::optional<Uuid> pixel_selection_target() const;
  [[nodiscard]] PixelRect pixel_selection_domain(const Uuid& layer) const;
  // `amend` (live retune) replaces the result of the last step when that step,
  // with the same label, is still the newest and nothing changed the selection since.
  ActionResult set_pixel_selection(const Uuid& layer, PixelMask, std::string label = "Select Pixels", bool amend = false);
  ActionResult deselect_pixels(bool reselect = false);
  // Load Selection (Ctrl+click on an Object Manager thumbnail): `source`'s
  // coverage on the selection target's pixel grid, inverted within its domain
  // when asked, combined with the active selection as one undo step. A Paint
  // Layer loads its own alpha; other objects load their Final-quality branch
  // output through `rasterizer`.
  ActionResult load_pixel_selection(const Uuid& source, PixelSelectionCombine combine, bool invert,
                                    const BranchRasterizer& rasterizer);
  ActionResult stream_pixel_selection(const Uuid& layer, PixelMask, std::optional<PaintTileMap> tiles = {});
  // Previews a pixel transform: optional remaining tiles plus lifted pixels
  // drawn through their matrix. stream_pixel_selection's tiles replace both.
  ActionResult stream_floating_pixels(const Uuid& layer, std::optional<PaintTileMap> tiles,
                                      std::shared_ptr<const PaintFloatingPixels> floating);
  ActionResult delete_selected_pixels();
  // Edit › Copy and Cut with a pixel selection: the selection target's selected
  // pixels, weighted by coverage, become the copied pixels with their layer's
  // pixel grid and world placement. They belong to the process (any open project
  // pastes them) and are not saved. Cut also erases them, one undo step.
  ActionResult copy_selected_pixels();
  ActionResult cut_selected_pixels();
  // Edit › Paste of copied pixels: a new Paint Layer of them directly above the
  // selected object, where they were in the world, selected. One undo step.
  ActionResult paste_pixels();
  [[nodiscard]] static bool has_copied_pixels() noexcept;
  // Content-Aware Fill (Pixel Select). Sample All Layers: the visible artwork at
  // the current frame, over the artboard color, resampled onto `rect` of the
  // layer's own pixel grid.
  ActionResult sample_visible_pixels(const Uuid& layer, PixelRect rect, const BranchRasterizer&, ContentFillImage& out);
  // One undo step: `tiles` replace the layer's tiles, or with `new_layer` become a
  // new Paint Layer on the same pixel grid directly above the selected object.
  ActionResult apply_content_fill(const Uuid& layer, PaintTileMap tiles, bool new_layer);
  // Refine Edge's Apply outputs, one undo step each: `pixels` become a new Paint
  // Layer above the selected object; `field` becomes a Paint Field directly above
  // `layer` on its placement, masking `layer` through a new Mask when `mask_layer`.
  ActionResult add_refined_layer(const Uuid& layer, PaintTileMap pixels);
  ActionResult add_selection_field(const Uuid& layer, PaintFieldGrid field, bool mask_layer);
  // Selection › Make Path: the selection's outline (coverage above half) fitted as
  // closed curves within `tolerance` layer pixels, as a new path directly above
  // `layer` on its placement. One undo step; the path becomes selected.
  ActionResult make_path_from_selection(const Uuid& layer, double tolerance);
  // Saved selections (Selection › Save Selection), kept in the document like
  // channels; each change is one undo step. Save stores the active selection
  // under `name`, replacing a saved selection of that name. Load reprojects the
  // saved selection (`saved` is its id or name) onto the selection target's grid,
  // inverts it within the target's domain when asked and combines it with the
  // active selection.
  ActionResult save_pixel_selection(std::string name);
  ActionResult load_saved_pixel_selection(std::string_view saved, PixelSelectionCombine combine, bool invert);
  ActionResult delete_saved_pixel_selection(std::string_view saved);
  // Fill tool (docs/features/fill.md). Fill Reference marks line art; it is tool
  // state, one undo step, and never animated.
  ActionResult set_fill_reference(const std::vector<Uuid>& ids, bool value);
  // The layer a fill writes: the selection's exposed Paint Layer, or the Color
  // layer below it when it is Fill Reference line art. Unlocked and visible.
  [[nodiscard]] std::optional<Uuid> fill_target() const;
  // Fill Reference branches that bound fills on `target`.
  [[nodiscard]] std::vector<Uuid> fill_references(const Uuid& target) const;
  // Writes the region in `color` (linear premultiplied) as one undo step,
  // clipped by the layer's pixel selection. On Indexed Color layers the region
  // takes the entry linked to `swatch` (a Global swatch), else a private entry.
  ActionResult fill_paint_layer(const Uuid& layer, const PaintFillRegion& region, const PaintPixel& color, bool behind_lines,
                                PaintFillTarget target = PaintFillTarget::any, const Uuid& swatch = {});
  // The same inside an open transaction, so a whole fill gesture is one undo step.
  ActionResult stream_fill(const Uuid& layer, const PaintFillRegion& region, const PaintPixel& color, bool behind_lines,
                           PaintFillTarget target = PaintFillTarget::any, const Uuid& swatch = {});
  // Indexed Color (docs/features/fill.md, FILL-004). Pixels as displayed (an
  // indexed layer resolved with its current entry colors).
  [[nodiscard]] std::optional<PaintTileMap> paint_layer_pixels(const Uuid& layer) const;
  [[nodiscard]] std::optional<IndexedConversionSummary> indexed_conversion_summary(const Uuid& layer) const;
  ActionResult convert_to_indexed(const Uuid& layer);
  // Back to ordinary pixels as shown now; entry links and color keys are dropped.
  ActionResult flatten_indexed(const Uuid& layer);
  // Selects the pixels using one entry (by its coverage).
  ActionResult select_index_entry(const Uuid& layer, const Uuid& entry);
  // Lines mode inside an open transaction: recolors the line at (x, y), layer pixels.
  // Color is linear premultiplied, with opacity; selection clips writes and line alpha is retained.
  ActionResult stream_line_recolor(const Uuid& layer, PixelRect domain, int x, int y, const PaintPixel& color,
                                   double tolerance, const Uuid& swatch = {});
  // Absorbs unpainted specks up to `max_area` pixels into their neighbors' color.
  ActionResult fill_leftovers(const Uuid& layer, const PaintFillWalls& walls, int max_area);
  [[nodiscard]] DrawingSublayers drawing_sublayers(const Uuid& layer) const;
  // Live Paint (vector fills). The selection's Live Paint group, the faces of its
  // current line art, painting (or with `clear`, removing) the fill of the face
  // at a world point, and Expand, which bakes the fills into paths.
  [[nodiscard]] std::optional<Uuid> live_paint_target() const;
  [[nodiscard]] std::optional<LivePaintView> live_paint_view(const Uuid& group) const;
  ActionResult paint_live_face(const Uuid& group, Point world, const Color& color, bool clear = false,
                               const Uuid& swatch = {});
  ActionResult remove_live_paint_fill(const Uuid& group, const Uuid& fill);
  // The Fill tool's vector click: fills the area under `world`, wrapping line art
  // in a new Live Paint group with `gap` (document units) when needed; one undo
  // step. A Global `swatch` links the fill's color (Live Paint fills too).
  ActionResult fill_vector_at(Point world, const Color& color, double gap, bool clear = false, const Uuid& swatch = {});
  ActionResult expand_live_paint(const std::vector<Uuid>& groups);
  // Clears the listed Paint Layers' pixels as one undo step.
  ActionResult clear_paint_layers(const std::vector<Uuid>& layers);
  // Converts the listed layers' stored pixels; rgba16f -> rgba8 quantizes.
  ActionResult set_paint_layer_format(const std::vector<Uuid>& layers, PaintPixelFormat format);
  // Resampling for display, export and transforms (Nearest for pixel art).
  ActionResult set_paint_layer_resampling(const std::vector<Uuid>& layers, PaintResampling resampling);
  // Pixels per local unit; only empty layers accept a new density.
  ActionResult set_paint_layer_density(const std::vector<Uuid>& layers, double density);
  // Protect Alpha on Paint Layers and Drawing Layers (all of a Drawing Layer's
  // cels): painting then changes only the color of pixels that already show.
  // An editing preference stored as a lock, so never animated; one undo step.
  ActionResult set_protect_alpha(const std::vector<Uuid>& layers, bool enabled);
  // The listed ids that take Protect Alpha: Paint Layers and Drawing Layers.
  [[nodiscard]] std::vector<Uuid> protect_alpha_targets(const std::vector<Uuid>& ids) const;
  // The selection's Protect Alpha: on when every target in it paints protected.
  [[nodiscard]] bool selection_protects_alpha() const;
  // Turns the selection's Protect Alpha off when it is on, else on (the / key).
  ActionResult toggle_selection_protect_alpha();
  // Rasterize: renders each selected root's evaluated result at the current frame,
  // effects included, into a new Paint Layer in its hierarchy slot, as one undo
  // step. The root's opacity, blend mode and visibility stay live on the layer.
  // `keep_source` leaves the sources intact and places each copy above its source.
  ActionResult rasterize_selection(const BranchRasterizer& rasterizer, bool keep_source);
  // Rasterize Image: each selected image or video becomes a Paint Layer of its own
  // pixels at the current frame, under the same id and in the same local space.
  // Children, Styles, tags, transform and compositing stay live; one undo step.
  ActionResult rasterize_images(const BranchRasterizer& rasterizer);
  // The selected Paint Layers Merge Paint Layers would combine, bottom to top: two or
  // more, all Paint Layers under the same parent. Empty when the selection does not qualify.
  [[nodiscard]] std::vector<Uuid> mergeable_paint_layers() const;
  // Merge Paint Layers: composites the mergeable layers' evaluated result at the current
  // frame (opacity, blend modes, Styles, FX and children baked; hidden layers dropped)
  // into one new Paint Layer in the top layer's slot, named after it, and removes the
  // sources, as one undo step that selects the new layer.
  ActionResult merge_paint_layers(const BranchRasterizer& rasterizer);
  // Trim: clears the pixels past each target's artboard or bleed edge at the current
  // frame, as one undo step. An image reaching past the edge becomes a Paint Layer under
  // the same id (see rasterize_images) holding only what stays; one fully inside stays
  // linked. A target that cannot be trimmed is skipped and reported; it blocks no other.
  [[nodiscard]] TrimReport trim_to_bounds(const BranchRasterizer& rasterizer, const std::vector<Uuid>& targets,
                                          TrimBounds bounds);
  // Apply Scale: bakes each selected image's or Paint Layer's current Transform scale
  // into its pixels and resets the scale to 100%, keeping it where it is on the canvas.
  // An image becomes a Paint Layer at its own pixel density (the same id, as Rasterize
  // Image); a Paint Layer is resampled at its density. Direct children are compensated
  // so they stay in place. Refuses video, a child that would need shear and keyed
  // scale under children; without children, keyed scale is discarded. One undo step.
  ActionResult apply_scale(const BranchRasterizer& rasterizer);
  // The Fill tool with no Paint Layer selected, as one undo step that selects the
  // new layer. A click on a vector object makes a Paint Layer in its shape, and on
  // the background one filling the artboard. Selected or clicked Live Fill groups
  // still fill their areas (`gap`, `clear`, `swatch` apply there). On success the
  // message names a created layer. `rasterizer` is needed for shapes only.
  ActionResult fill_without_layer(Point world, const Color& color, double opacity, double gap, bool clear,
                                  const Uuid& swatch, const BranchRasterizer& rasterizer);
  // What such a click at `world` would fill, for the hover tint; none when it would
  // not make a new layer.
  struct FillLayerPreview final {
    std::shared_ptr<const PixelSelectionContours> outline;
    AffineTransform to_world;
  };
  [[nodiscard]] std::optional<FillLayerPreview> fill_layer_preview(Point world) const;
  // Shared atomic Paint Layer command: `edit` returns an error message or empty.
  ActionResult edit_paint_layers(const std::vector<Uuid>& layers, std::string_view label,
                                 const std::function<std::string(PaintLayerIntent&)>& edit);
 private:
  friend class Editor;
  friend class EditorCore;
  // Rasterize's scene of one branch at the Final `frame` (rasterize_editor.cpp).
  ActionResult isolate_branch(const Document& sampled, const EvaluatedScene& frame, const Uuid& root,
                              EvaluatedScene& out);
  // The scene of sibling `roots` (bottom to top) together. `live` names the root whose
  // opacity and blend mode stay live on the new layer; an empty id bakes them all.
  ActionResult isolate_branches(const Document& sampled, const EvaluatedScene& frame, std::span<const Uuid> roots,
                                const Uuid& live, EvaluatedScene& out);
  // Renders sibling `roots` as one Paint Layer named after the top root, positioned in
  // their parent's space. `merge` bakes every root's compositing instead of keeping the
  // root's on the layer. Fails with a message naming the problem.
  ActionResult render_roots_layer(const BranchRasterizer& rasterizer, const Document& sampled,
                                  const EvaluatedScene& frame, std::span<const Uuid> roots, bool merge,
                                  PaintLayerIntent& layer);
  // An image's or Paint Layer's own pixels at the sampled frame, children and Styles off.
  ActionResult capture_own_pixels(const Document& sampled, const Uuid& id, DrawItem& out);
  // Why the selection forbids a new filled layer: it holds a Paint Layer that cannot
  // take the fill. Empty when it does not (paint_fill_new_layer_editor.cpp).
  [[nodiscard]] std::string selected_paint_refusal() const;
  // The Live Fill group with an area at `world`.
  [[nodiscard]] std::optional<Uuid> live_fill_face_under(Point world) const;
  // What a Fill click with no Paint Layer selected fills at `world`: the region an
  // object's own drawn lines enclose there (in the object item's local space), on
  // the object or off it as in a ring's hole; a shape whose lines enclose a single
  // region fills with its own path. No item is the background. Throws when the
  // regions are too complex to arrange.
  struct FillRegion final {
    const DrawItem* item{};
    std::shared_ptr<const CanonicalPath> path;
    bool blocked{};  // an image or Paint Layer pixels on top: `item` names it
  };
  [[nodiscard]] FillRegion fill_region_at(Point world) const;
  // The regions `item`'s object's own lines enclose, in `item`'s local space.
  [[nodiscard]] std::shared_ptr<const LivePaintFaces> object_faces(const DrawItem& item) const;
  ActionResult commit_filled_layer(PaintLayerIntent layer, const AffineTransform& layer_world, Point pivot, const Uuid& board,
                                   std::optional<Uuid> parent, std::size_t index);
  // A new Paint Layer of `tiles` on `layer`'s pixel grid, directly above the
  // selected object (content_fill_editor.cpp).
  ActionResult add_layer_above(const Uuid& layer, PaintTileMap tiles, std::string name, std::string label);
  // `layer` as a new Paint Layer directly above `anchor`, one undo step. With
  // `world` (its local space to world) it keeps that world placement under the
  // anchor's parent; otherwise its own transform. `select` selects it.
  ActionResult place_layer_above(const Uuid& anchor, PaintLayerIntent layer, const std::optional<AffineTransform>& world,
                                 std::string label, bool select = false);
  EditorCore& editor_;
  struct LiquifySession final {
    Uuid layer;
    PaintTileMap last;  // the layer's pixels after the session's latest stroke
    std::shared_ptr<PaintLiquifySession> state;
  };
  std::vector<LiquifySession> liquify_sessions_;  // a companion layer has its own
  // Reprojections of the active selection onto other layer grids (pixel_selection_editor.cpp).
  struct ProjectedSelection final {
    Uuid layer;
    AffineTransform to_layer;
    PixelMask source, mask;
  };
  mutable std::list<ProjectedSelection> projected_selections_;
  // Recent objects' regions, most recent first, kept for the hover tint, which
  // asks on every move.
  struct ObjectRegions final {
    std::vector<LivePaintSource> sources;
    double tolerance{};
    std::shared_ptr<const LivePaintFaces> faces;
  };
  mutable std::vector<ObjectRegions> object_regions_;
  // `mask` (on a grid `mask_to_world` maps to world) on `layer`'s grid: a
  // whole-pixel shift when the grids align, bilinear otherwise. Throws on bad work.
  [[nodiscard]] PixelMask project_pixel_mask(const PixelMask& mask, const AffineTransform& mask_to_world,
                                             const Uuid& layer) const;
  // Snapshots belong to the open document, and are dropped when another one opens.
  void forget_liquify_snapshots_of_other_documents();
  struct LiquifySnapshot final {
    Uuid layer;
    std::shared_ptr<const PaintTileMap> pixels;
  };
  std::vector<LiquifySnapshot> liquify_snapshots_;
  std::uint64_t liquify_snapshot_document_{};
};

}  // namespace vecto::core

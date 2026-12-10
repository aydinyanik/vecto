#pragma once
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/paint_heal.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/paint_liquify.hpp"
#include "vecto/core/paint_mix_gpu.hpp"
#include "vecto/core/paint_texture.hpp"
#include "vecto/core/paint_tip.hpp"
#include "vecto/core/pattern_paint_wrap.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {

// Blur, Sharpen and Smudge are feedback tools: each dab reads the result of the
// dabs before it, in strict order, so passes within one stroke compound. Dodge
// and Burn compound the same way with Build Up, or cap one stroke at its
// exposure without it. Clone Stamp is not feedback: it lays the pre-stroke picture
// at a fixed offset under the stroke's accumulated coverage. Liquify moves paint
// through a displacement field and runs on the GPU only (paint_liquify.hpp). Spot
// Healing replaces the stroke's accumulated coverage with detail found around it
// (paint_heal.hpp), reading the pre-stroke picture and solving the whole stroke at once.
enum class PaintStrokeMode : std::uint8_t { paint, erase, blur, sharpen, smudge, dodge, burn, clone, liquify, heal };
// Which tones Dodge and Burn affect most, by the pixel's perceptual lightness.
enum class PaintTonalRange : std::uint8_t { shadows, midtones, highlights };

// A blurred image around a region, possibly on a coarser grid (blurred content
// is smooth, so cells upsampled bilinearly look the same and keep large brushes
// fast). Cell (i, j) is centered at ((x0 + i + .5) * factor, (y0 + j + .5) * factor).
struct PaintBlurField final {
  std::int64_t x0{}, y0{}, width{}, height{};
  int factor{1}, channels{4};
  std::vector<float> values;
  // The first `channels` components at layer pixel (x, y).
  [[nodiscard]] PaintPixel at(std::int64_t x, std::int64_t y) const noexcept;
};

// Sample All Layers: everything drawn below the layer, on the layer's pixel
// grid, which sampling strokes read under the layer's own pixels. Only the
// layer changes during a stroke, so each tile is rendered once on first request
// and kept; requests are thread-safe and different tiles render in parallel.
class PaintBackdrop final {
 public:
  using Pixels = std::vector<std::uint16_t>;  // 16-bit linear premultiplied RGBA
  // Renders one tile; null where nothing is drawn.
  using Renderer = std::function<std::shared_ptr<const Pixels>(PaintTileKey)>;
  explicit PaintBackdrop(Renderer render) : render_(std::move(render)) {}
  [[nodiscard]] std::shared_ptr<const Pixels> tile(PaintTileKey key) const;

 private:
  struct Entry { std::once_flag once; std::shared_ptr<const Pixels> pixels; };
  Renderer render_;
  mutable std::mutex mutex_;
  mutable std::map<PaintTileKey, std::shared_ptr<Entry>> tiles_;
};

// Per-stroke settings captured at stroke start; library edits never reach them.
struct PaintStrokeSettings final {
  PaintStrokeMode mode{PaintStrokeMode::paint};
  PaintPixel color{0, 0, 0, 1};  // linear straight RGB; alpha scales opacity
  double opacity{1};             // per-stroke cap on accumulated coverage
  bool dab_colors{};             // dabs carry their own colors (color dynamics)
  bool retain_tail{};            // keep a settled mask so the stroke end can be retapered
  bool aliased{};                // pixel art: pixels are covered or not, never partly
  // Layered Glaze: where the stroke returns to pixels it left more than a tip
  // length of travel ago, what it laid there becomes a layer under the new pass.
  bool layered{};
  std::shared_ptr<const PaintStrokeTexture> texture;  // texture layers and Dual Brush; null without
  // Effect modes. Strength (opacity) is the amount applied per brush diameter of
  // travel, so spacing never changes the result; for Dodge and Burn one pass at
  // full strength is about one stop.
  double blur_radius{4};  // Blur/Sharpen: blur radius (two sigma), layer pixels
  PaintTonalRange range{PaintTonalRange::midtones};
  bool build_up{true};    // Dodge/Burn: passes within one stroke keep adding
  // Clone Stamp: the source pixel of layer pixel (x, y) is (x + offset[0], y + offset[1]).
  // Whole layer pixels, so cloned paint is never resampled.
  std::array<std::int64_t, 2> clone_offset{};
  // With these tiles, the same stroke lays them back in place instead, transparent
  // pixels included: Liquify's Reconstruct returning to a snapshot.
  std::shared_ptr<const PaintTileMap> restore_tiles;
  // Liquify: the session the stroke adds to, the tool, and whether a tool with
  // a direction (Twirl, Push Left) runs the other way.
  std::shared_ptr<PaintLiquifySession> liquify;
  PaintLiquifyTool liquify_tool{PaintLiquifyTool::forward_warp};
  bool liquify_reverse{};
  // Spot Healing: where the replacement comes from and how it lands.
  PaintHealOptions heal{};
  // Wet media (Paint mode, from the preset). Wet edges gather pigment inside the
  // stroke's boundary, found from its accumulated coverage, so overlapping dabs
  // never leave rings. Mixing lays down fresh ink blended with paint the brush
  // picked up, dab by dab.
  // Burnt Edges darken the paint under the stroke's partly covered edges.
  float burnt_edges{};
  BrushBurntBlend burnt_blend{BrushBurntBlend::multiply};
  double wet_edge_width{};  // layer pixels; 0 turns wet edges off
  float wet_edge_darken{};  // how much pigment gathers along the rim, darkening it
  float wet_edge_amount{};  // how much paler the inside of the stroke is
  float wet_edge_variation{};  // how far the rim follows the dabs' pooling
  float wet_edge_grain{};      // how much paper grain breaks the rim up
  bool mixing{};
  bool mix_dull{};          // carry one averaged color instead of an image
  double wet{.5}, load{.8}, dry_out{};  // per brush diameter, as BrushWetMedia
  float mix_softening{};    // carried paint blends toward its average color
  std::shared_ptr<PaintMixGpu> mix_gpu;  // mixing runs on the GPU when available; null mixes on the CPU
  // The canvas shows GPU mixing from the GPU while the stroke paints: published
  // tiles then carry their pixels as Revision::gpu, and their bytes follow at
  // finish(). Other views (thumbnails, CPU canvases) show the bytes.
  bool mix_gpu_display{};
  // Sample All Layers (Blur, Sharpen, Smudge, Clone Stamp and mixing): they read the layer
  // over this backdrop and write to the layer only. Null samples the layer alone.
  // The layer is seen at its evaluated opacity and blend mode, and solved back
  // from what each effect makes of that view.
  std::shared_ptr<const PaintBackdrop> backdrop;
  float layer_opacity{1};
  BlendMode layer_blend{BlendMode::normal};
  BlendModeSpace layer_blend_space{BlendModeSpace::perceptual};  // Document blend-mode space.
  std::optional<PixelMask> selection; // Frozen layer-pixel coverage for this stroke.
  // Protect Alpha: every mode changes color only and each pixel keeps its
  // pre-stroke alpha (paint_alpha_protect.hpp). Paint blends straight color by
  // coverage; erasing changes nothing.
  bool protect_alpha{};
  std::optional<PaintWrap> wrap;       // Inside a Pattern: periodic, seamless storage.
};

// The stroke reads and rewrites its own result dab by dab.
[[nodiscard]] constexpr bool paint_stroke_feedback(const PaintStrokeSettings& s) noexcept {
  return s.mode == PaintStrokeMode::blur || s.mode == PaintStrokeMode::sharpen || s.mode == PaintStrokeMode::smudge ||
      s.mode == PaintStrokeMode::liquify || (s.mode == PaintStrokeMode::paint && s.mixing) ||
      ((s.mode == PaintStrokeMode::dodge || s.mode == PaintStrokeMode::burn) && s.build_up);
}

// The stroke reads the pixels around it, so Sample All Layers applies.
[[nodiscard]] constexpr bool paint_stroke_samples(const PaintStrokeSettings& s) noexcept {
  return s.mode == PaintStrokeMode::blur || s.mode == PaintStrokeMode::sharpen || s.mode == PaintStrokeMode::smudge ||
      s.mode == PaintStrokeMode::clone || s.mode == PaintStrokeMode::heal || (s.mode == PaintStrokeMode::paint && s.mixing);
}

// One dab in the layer's pixel space (local * density). `axes` maps the unit
// disc to pixel offsets, so dabs stay circular on screen under any transform.
struct PaintDab final {
  double x{}, y{};
  std::array<double, 4> axes{1, 0, 0, 1};  // column vectors (a, b) and (c, d)
  double hardness{1};                       // 0 soft .. 1 hard (1 px antialiased edge)
  double flow{1};                           // coverage added per dab
  double travel{};                          // distance along the stroke, layer pixels (Layered Glaze)
  std::shared_ptr<const PaintTipShape> tip;  // null: the analytic round tip
  PaintPixel color{};                       // linear straight RGB; used with dab_colors
  std::shared_ptr<const PaintTextureFrame> frame;  // texture frame; null without texture layers
  // Soft textured dabs: alphas of eight stacked discs of radius 1/8 .. 1, which
  // replace the hardness falloff (one dab instead of eight).
  std::shared_ptr<const std::array<float, 8>> rings;
  // Artwork strips are pieces of one shape: they combine by maximum, so their
  // overlapping cut edges never build up where the artwork is translucent.
  bool maximum{};
  // Intense Glaze: the dab raises coverage by flow only up to this multiple of
  // its flow coverage (its opacity before flow); 0 leaves Build Up unbounded.
  double ceiling{};
  // Wet mixing: this dab's scale of the picked-up share and of Wet (pressure
  // mix, wetness jitter), and the blur radius of the paint it lays down, layer pixels.
  float mix{1}, wetness{1}, mix_blur{};
  // Wet edges: how much paint this dab left to gather along the rim, 0..1. A
  // slow, firm stroke is wetter than a fast, light one.
  float pooling{1};
  std::array<float, 3> shading{};  // tilt amount and projection of unit-tip x/y onto the lean direction
};

// One step of a stroke's ordered work, for queues that interleave settling and
// end-of-stroke rewinding with ordinary dabs. Secondary dabs build the Dual
// Brush mask, which never settles or rewinds. Provisional dabs draw the stroke's
// still-changing end (a live end taper) and are undone by the next rewind.
// Art brushes paint a textured ribbon (as Clip Studio's ribbon brushes do): each
// ribbon vertex is a path point (dab.x/y) with its offset to the ribbon's left edge
// (dab.axes[0..1]), its distance along the stroke (length, layer pixels) and the
// texture frame its stretch of ribbon takes stroke textures from (dab.frame).
// With PaintArtworkMap::color_dynamics, dab.color holds the vertex's Hue shift
// (degrees), Saturation and Brightness instead of a color.
// An artwork length (layer pixels) re-fits the artwork along the stroke.
struct PaintStrokeOp final {
  enum class Kind : std::uint8_t { dab, settle, rewind_tail, secondary, provisional, artwork_length, ribbon_vertex };
  Kind kind{Kind::dab};
  PaintDab dab;
  double length{};
};

// Dabs only accumulate coverage by flow; publication composites it, capped by
// opacity and masked by the Dual Brush and stroke textures, over the pre-stroke
// tiles. Masking after accumulation keeps overlapping dabs from filling the
// texture's pits; tip textures alone mask each dab. Recomputing from base + mask
// avoids 8-bit drift, and compositing once per frame keeps large brushes cheap.
class PaintLayerStroke final {
 public:
  PaintLayerStroke(PaintTileMap base, PaintPixelFormat format, PaintStrokeSettings settings);
  void dab(const PaintDab& dab);
  // With retain_tail: `settle` repeats a dab already drawn once it can no longer
  // change, and `rewind_tail` restores every tile to its settled coverage so the
  // unsettled end of the stroke can be drawn again (tapered) with `dab`.
  void settle(const PaintDab& dab);
  void rewind_tail();
  void secondary(const PaintDab& dab);
  void provisional(const PaintDab& dab);
  void apply(const PaintStrokeOp& op);
  // Publishes fresh immutable tiles for regions changed since the last call.
  // Unchanged tiles keep their pointers. `finish` also drops emptied tiles.
  [[nodiscard]] const PaintTileMap& publish();
  [[nodiscard]] const PaintTileMap& finish();
  // The last publication left tiles out because the canvas still read every
  // displayable GPU copy: publish again shortly, even without new dabs.
  [[nodiscard]] bool publication_deferred() const noexcept { return deferred_; }
  [[nodiscard]] bool changed() const noexcept { return changed_; }
  [[nodiscard]] std::size_t touched_tiles() const noexcept { return work_.size(); }
  // Spot Healing checks this between solve steps and gives up when it turns true.
  void set_cancel_flag(const std::atomic<bool>* cancel) noexcept { cancel_ = cancel; }
  // Spot Healing found nothing around the stroke to take pixels from.
  [[nodiscard]] bool heal_found_no_sources() const noexcept { return heal_no_sources_; }

 private:
  // Inclusive tile-local pixel rectangle changed since the last publication.
  using DirtyRect = std::array<int, 4>;
  static constexpr DirtyRect kClean{kPaintTileSize, kPaintTileSize, -1, -1};
  struct Work {
    std::shared_ptr<const PaintTile> base;
    // Buffers are allocated by the tile's own lane on first use, so a large
    // first dab does not allocate and zero dozens of tiles on one thread.
    std::optional<PaintTile> result;
    std::vector<float> mask;     // accumulated stroke coverage
    std::vector<float> color;    // dab_colors: coverage-weighted RGB, 3 per pixel
    std::vector<float> settled, settled_color;  // retain_tail: settled copies
    // Layered Glaze: the opacity of the earlier passes under the mask's pass, and
    // the stroke travel at which a dab last covered the pixel.
    std::vector<float> under, reach, settled_under, settled_reach;
    std::vector<std::uint32_t> owner, settled_owner;  // frame index + 1 of the covering dab
    // Where a stroke crosses itself: the earlier pass under the owning one, so the
    // later pass composites over it instead of hiding it.
    std::vector<std::uint32_t> owner_prev, settled_owner_prev;
    std::vector<float> secondary;                     // Dual Brush coverage
    std::vector<float> shade;  // stroke texture per pixel; negative until (re)computed
    std::uint64_t live_sequence{};  // last live dab that touched the tile
    bool provisional{};             // a provisional dab touched it since the last rewind
    DirtyRect since_rewind{kClean};  // pixels live dabs changed since the last rewind
    DirtyRect painted{kClean};       // pixels live dabs ever changed (art re-fits recomposite them)
    DirtyRect healed{kClean};        // Spot Healing: pixels the stroke covers, all resolved together
    std::vector<std::uint32_t> quads;  // art ribbon quads touching the tile, in stroke order
    DirtyRect dirty{kClean};
    // GPU display: pixels published as Revision::gpu whose bytes are stale, and
    // the handle the next revision carries.
    DirtyRect shown{kClean};
    std::shared_ptr<const PaintTileGpuPixels> gpu_pixels;
    // Feedback modes: the current result as 16-bit linear premultiplied RGBA
    // (never 8-bit, so repeated passes do not drift), which pixels any dab
    // changed, and the pixels the current dab covers (its coverage is in mask).
    std::vector<std::uint16_t> working;
    std::vector<std::uint8_t> touched;
    DirtyRect footprint{kClean};
  };
  // Footprint dabs write one feedback dab's own coverage into the mask.
  enum class Target : std::uint8_t { live, settled, secondary, provisional, footprint };
  struct Texture {
    const PaintTextureLayer* layer{};
    const PaintTextureSource* source{};
    const PaintTextureSource* aux{};
  };
  Work* work(const PaintTileKey& key);
  void allocate(Work& tile) const;
  // With a wrap, renders every lattice copy reaching the domain and its apron
  // (paint_layer_wrap.cpp); render_once draws one dab, inside `clip_` when set.
  void render(const PaintDab& dab, Target target);
  void render_once(const PaintDab& dab, Target target);
  // One dab's kernel inputs and the tiles under it (paint_dab_setup.hpp); false
  // when the dab covers nothing.
  struct DabSetup;
  [[nodiscard]] bool setup_dab(const PaintDab& dab, Target target, DabSetup& setup);
  std::optional<std::array<std::int64_t, 4>> clip_;  // inclusive x0, y0, x1, y1 layer pixels
  void resolve_textures();
  // A frame's texture coordinates are affine in the pixel position, so they are
  // derived once per owning frame and reused while neighbouring pixels share it.
  struct FrameCoordinates {
    std::uint32_t owner{~0U};
    float pressure{.55F};
    std::array<double, 3> across{};  // edge distance: |a x + b y + c|, in half widths
    std::array<double, 3> along_px{}, across_px{};  // stroke coordinates in layer pixels
    std::array<std::array<double, 6>, 9> layers{};  // s and t, each a x + b y + c
    std::array<const PaintTextureParameters*, 9> parameters{};
  };
  void frame_coordinates(std::uint32_t owner, FrameCoordinates& frame) const;
  // Stroke grain, or with `dual` the Dual Brush grain that masks the secondary mask.
  [[nodiscard]] float stroke_texture(std::uint32_t owner, std::int64_t x, std::int64_t y, FrameCoordinates& frame,
                                     bool dual = false) const;
  // Composites rows [first_row, last_row] of the tile's changed region.
  void composite(const PaintTileKey& key, Work& tile, int first_row, int last_row) const;
  // Feedback modes (paint_layer_feedback.cpp).
  void feedback_dab(const PaintDab& dab);
  void composite_feedback(Work& tile, int first_row, int last_row) const;
  void composite_tonal(const PaintTileKey& key, Work& tile, int first_row, int last_row) const;
  void composite_clone(const PaintTileKey& key, Work& tile, int first_row, int last_row) const;
  void composite_restore(const PaintTileKey& key, Work& tile, int first_row, int last_row) const;
  void composite_heal(const PaintTileKey& key, Work& tile, int first_row, int last_row) const;
  // Linear premultiplied RGBA of pixels [x0, x1] x [y0, y1] (stroke result so
  // far, or the pre-stroke tiles), row-major into `out`.
  void read_region(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1, std::vector<float>& out) const;
  void read_row(std::int64_t x0, std::int64_t y, std::int64_t count, float* out) const;
  void read_row_once(std::int64_t x0, std::int64_t y, std::int64_t count, float* out) const;
  // Blur/Sharpen: the blurred pre-dab result around the dab.
  void blur_field(const std::array<std::int64_t, 4>& rect, PaintBlurField& field) const;
  void set_artwork_length(double length);
  void add_ribbon_vertex(const PaintStrokeOp& op);
  // Adds ribbon quad `q` to the tiles under it (once each) and marks them changed.
  void register_ribbon_quad(std::uint32_t q);
  // Collapses a loop of one edge (0 left, 1 right) ending at the newest vertex.
  void untangle_ribbon_edge(int side);
  // The artwork at a stroke position: alpha, and straight linear RGB.
  [[nodiscard]] float sample_artwork(double along, double across, std::array<float, 3>& rgb) const;
  // Fills the ribbon quads touching the tile into premultiplied RGBA, rows
  // [first_row, last_row], in stroke order, with each pixel's texture frame owner.
  void fill_ribbon(const PaintTileKey& key, const Work& tile, int first_row, int last_row,
                   std::vector<std::array<float, 4>>& out, std::vector<std::uint32_t>& owners) const;

  PaintTileMap base_, published_;
  PaintPixelFormat format_;
  PaintStrokeSettings settings_;
  PaintPixel source_{};  // premultiplied stroke color at full coverage
  std::map<PaintTileKey, Work> work_;
  std::size_t new_tiles_{};
  std::uint64_t live_dabs_{}, settled_dabs_{};
  std::vector<std::shared_ptr<const PaintTextureFrame>> frames_;
  std::vector<float> falloff_;  // render_once's round falloff table, kept for its capacity
  std::vector<Texture> textures_;  // resolved on first use (waits for bakes)
  bool textures_resolved_{};
  bool stroke_deposits_{};  // a canvas or along-stroke layer uses Dry deposition
  double artwork_length_{};  // art brushes: current stroke length, layer pixels
  // A ribbon vertex: path point, its left and right edge points, its distance
  // along the stroke and its texture frame. Inner edges are untangled: where an
  // edge loops back over itself in a sharp turn, the loop collapses to the point
  // where it crosses itself.
  struct RibbonVertex {
    double x, y, left_x, left_y, right_x, right_y, along;
    std::uint32_t owner;
    float hue, saturation, brightness;  // color dynamics at the vertex
  };
  std::vector<RibbonVertex> ribbon_;
  // Pattern brushes: the tiles planned for the current stroke length.
  struct PlannedTile { double center, length, stretch; const PaintArtImage* image; };
  std::vector<PlannedTile> plan_;
  double plan_max_half_length_{};
  void plan_pattern();
  [[nodiscard]] float sample_image(const PaintArtImage& image, double at, double across, std::array<float, 3>& rgb) const;
  bool changed_{};
  bool creates_tiles_{};  // the mode can spread paint into empty tiles
  std::vector<std::pair<PaintTileKey, Work*>> footprint_tiles_;
  std::optional<std::array<double, 2>> previous_center_;  // last feedback dab, layer pixels
  // Smudge: what the previous dab left under the brush, carried to the next one.
  std::vector<float> pickup_;
  std::array<std::int64_t, 4> pickup_rect_{};  // x0, y0, x1, y1
  std::array<std::int64_t, 2> pickup_center_{};
  bool picked_up_{};
  PaintBlurField blur_;
  // Mixing: fresh paint used so far (brush diameters travelled), the Dull
  // brush's carried color and the canvas under the dab before it painted.
  double travel_{};
  PaintPixel carried_{};
  std::vector<float> canvas_;
  std::vector<float> next_pickup_;  // Smear: the carried paint being picked up while the dab paints
  PaintBlurField held_blur_;  // Mix blur: the carried paint blurred under the dab
  // GPU mixing (paint_layer_feedback_gpu.cpp): begun on the first mixing dab,
  // dropped for the CPU after a failure.
  std::unique_ptr<PaintMixGpuStroke> mix_gpu_;
  bool mix_gpu_begun_{};
  bool deferred_{};   // see publication_deferred()
  bool finishing_{};  // finish(): GPU tiles are read back, never shown
  std::unique_ptr<PaintHealSolver> heal_;
  int heal_scale_{-1};  // the scale of the last solve; 0 is full resolution
  bool heal_no_sources_{};
  const std::atomic<bool>* cancel_{};
  PaintMixGpuDab gpu_dab_;  // reused, so its coverage buffer stays allocated
  struct GpuMixDab { std::array<std::int64_t, 4> rect; std::array<std::int64_t, 2> center, shift;
                     bool continuing; double step; float strength, fresh, pickup; std::array<double, 2> travel; };
  [[nodiscard]] bool gpu_mix_dab(const PaintDab& dab, const GpuMixDab& mix);
  // The stroke's GPU mixing, begun on first use; null for the CPU.
  [[nodiscard]] PaintMixGpuStroke* gpu_mixing();
  // A mixing dab's footprint is its whole box: mixing picks up the canvas over
  // the box, whatever its grain deposits, so the GPU can rasterize the coverage.
  void footprint_box(const DabSetup& setup);
  // Hands a footprint dab's coverage to the GPU (gpu_dab_.shape) instead of
  // rasterizing it; false when the CPU rasterizes it.
  [[nodiscard]] bool gpu_footprint(const PaintDab& dab, const DabSetup& setup);
  // Whether the GPU holds the tile's working pixels; their CPU copy is then stale.
  [[nodiscard]] bool gpu_resident(const PaintTileKey& key, const Work& tile) const;
  // Publishes the GPU's pixels of these dirty tiles into their results, or
  // shows them (Work::gpu_pixels); sets deferred_ when no copy is free.
  [[nodiscard]] bool publish_gpu(std::span<const std::pair<const PaintTileKey*, Work*>> tiles);
  // Hands the stroke back to the CPU, keeping what the GPU has painted.
  void drop_gpu();
  // Marks the pixels of these tile rects whose working value has changed.
  void mark_changed(std::span<const std::pair<Work*, DirtyRect>> tiles);
  // Wet edges: the stroke's blurred coverage around the region being composited.
  PaintBlurField wet_mask_;
  bool wet_edges_{};
  // Wet edge variation: the pooling of the first dab to reach each coarse cell
  // of wet_pool_cell_ layer pixels.
  std::unordered_map<std::uint64_t, float> wet_pool_;
  double wet_pool_cell_{};
  float wet_reference_{};  // the first dab's coverage
  void pool_dab(const PaintDab& dab);
  [[nodiscard]] float wet_pooling(std::int64_t x, std::int64_t y) const noexcept;
  // Grows the regions to composite by the reach of the edge blur and blurs the
  // stroke's coverage around them (paint_layer_wet.cpp).
  void prepare_wet_edges();
  void prepare_heal();
  [[nodiscard]] float wet_coverage(const Work& tile, std::size_t index) const noexcept;
  // A pixel's place in the stain a drying wash leaves: `rim` is how much pigment
  // gathered there (0..1) and `fade` scales its opacity where the edge bleeds out.
  struct WetEdge { float rim{}, fade{1}; };
  [[nodiscard]] WetEdge wet_edge(std::int64_t x, std::int64_t y) const noexcept;
  [[nodiscard]] float wet_alpha(float alpha, float rim) const noexcept;
  void wet_color(PaintPixel& source, float rim) const noexcept;
};

}  // namespace vecto::core

#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "vecto/core/brush_velocity.hpp"
#include "vecto/core/paint_layer_stroke.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {

struct PaintArtwork;
struct PaintArtPiece;
struct PaintArtStamp;

// The quick-settings brush and the layer mapping for one Paint Layer stroke.
struct PaintBrushSession final {
  double radius{1};                 // world units
  double hardness{1}, flow{1};
  bool pressure_size{}, pressure_strength{};  // used where the preset maps nothing
  bool aliased{};                   // pixel art: whole-pixel dabs with hard pixel edges
  // Blur, Sharpen, Smudge, Dodge and Burn: only the preset's tip, dynamics and
  // tip textures shape the effect. Art and pattern ribbons fall back to the tip;
  // end taper, color variation, stroke textures and the Dual Brush are off.
  bool feedback{};
  // Smudge and Liquify's travel tools move paint by the distance between dabs, so
  // their dabs stay a few layer pixels apart at any brush size.
  bool contact_steps{};
  PaintPixel color{0, 0, 0, 1};     // linear straight RGB
  double density{1};                // layer pixels per local unit
  AffineTransform inverse_world;    // world -> layer local
  double world_per_screen_pixel{1}; // velocity input is in screen pixels per second
};

// A mixing dab's wet media: pressure mix scales the picked-up share (light
// pressure lays fresh paint), and jitter reduces Wet and the mix blur per dab,
// keyed by dab ordinal like the other variations. Blur 1 is a quarter diameter.
inline void paint_wet_dab(PaintDab& dab, const BrushWetMedia& wet, double pressure, double diameter_px,
                          std::uint64_t seed, std::size_t ordinal) noexcept {
  const auto unit = [](double value) { return std::clamp(value, 0.0, 1.0); };
  dab.mix = static_cast<float>(std::lerp(1.0, unit(pressure), unit(wet.pressure_mix)));
  dab.wetness = static_cast<float>(1 - unit(wet.wetness_jitter) * brush_random(seed, ordinal, 80));
  dab.mix_blur = static_cast<float>(unit(wet.blur) * (1 - unit(wet.blur_jitter) * brush_random(seed, ordinal, 81)) *
                                    std::max(diameter_px, 0.0) / 4);
}

// One pointer sample in world space.
struct PaintBrushSample final {
  Point world;
  double pressure{1};
  Point tilt{};  // normalized x/y tilt in [-1, 1]
  double time{}; // seconds
  double roll{}; // barrel roll, [-1, 1) of a half turn
  double size{1}; // size factor on top of pressure and dynamics (a Shift-click line's end size)
};

// Painting with this preset mixes with the canvas paint: build its dabber with
// PaintBrushSession::feedback, as the effect modes do.
[[nodiscard]] bool paint_brush_mixes(const std::optional<AppearanceEntry>& preset) noexcept;

// Starts baking the preset's procedural textures in the background, so the
// first raster stroke with a new brush does not wait for them.
void prepare_paint_brush(const AppearanceEntry& preset);

// Turns pointer samples into Paint Layer dabs with a Brushes preset's tip, shape,
// spacing, dynamics, taper, color variation, textures, Dual Brush and artwork.
// It runs on the UI thread and is O(1) per dab; the stroke kernel does the pixel
// work. Without a preset it paints the session's round brush.
//
// Raster strokes have no known length while drawing, so stroke-relative inputs
// use brush-relative distances: taper 1 spans eight base diameters, and
// position-driven inputs (noise, sine, curves, smooth variation) advance by one
// unit every 32 base diameters. End taper keeps the last taper length
// unsettled and redraws it tapered at pen-up. Pattern and art brushes lay their
// start artwork live, repeat the middle, and fit the end artwork at pen-up the
// same way.
class PaintBrushDabber final {
 public:
  PaintBrushDabber(PaintBrushSession session, std::optional<AppearanceEntry> preset, std::uint64_t stroke_seed);
  // Kernel settings matching what this brush emits.
  [[nodiscard]] PaintStrokeSettings stroke_settings(PaintStrokeMode mode, double opacity) const;
  void add(const PaintBrushSample& sample, std::vector<PaintStrokeOp>& out);
  void finish(std::vector<PaintStrokeOp>& out);

 private:
  struct Pending {
    PaintDab dab;
    double distance{};
    double pressure{1};  // Taper Pressure narrows the live end taper by it
  };
  struct Input {
    BrushInput brush;
    Point world;
    Point tangent{1, 0};
    double size{1};  // the sample's size factor
  };
  // Per-stamp adjustments: textured grains, artwork tiles and ribbon strips.
  struct Stamp {
    double scale{1}, lateral{}, stretch{1}, across{1};  // stretch along / scale across the path
    bool rigid{};  // artwork strips follow the path without angle, scatter or jitter
    const PaintArtPiece* piece{};
  };
  // The Dual Brush's own dab stream along the same path.
  struct Secondary {
    std::shared_ptr<const PaintTipShape> tip;
    double diameter{}, step{}, scatter{}, angle{}, roundness{1};
    double size_jitter{}, angle_jitter{}, opacity_jitter{};  // per secondary dab (angle in radians)
    BrushTexture texture{BrushTexture::grain};
    double amount{};
    std::shared_ptr<const std::array<float, 8>> rings;
    double carry{};
    std::size_t count{};
  };

  [[nodiscard]] double channel(std::size_t index, double base, const BrushInput& input, bool relative = false) const;
  [[nodiscard]] double variation(std::size_t index, double position) const;
  [[nodiscard]] Input input_at(Point world, double pressure, Point tilt, double roll, Point tangent, double distance,
                               double size = 1.0) const;
  [[nodiscard]] double tilt_compression(const BrushInput& input) const;  // Tilt Size Compression factor
  [[nodiscard]] PaintDab pixel_dab(Point center, double diameter, double angle, double roundness,
                                   const std::array<double, 4>& source, double stretch) const;
  [[nodiscard]] std::optional<PaintDab> make_dab(const Input& input, double& diameter, const Stamp& stamp);
  [[nodiscard]] PaintTextureParameters texture_parameters(std::size_t index, const BrushInput& input, double diameter = 0) const;
  [[nodiscard]] std::shared_ptr<const PaintTextureFrame> frame_at(const Input& input, double diameter);
  [[nodiscard]] const PaintArtStamp& variant(std::size_t index) const;
  void grains(BrushTexture kind, double amount, double diameter, std::size_t stamp,
              const std::function<std::optional<PaintDab>(double scale, double lateral)>& make,
              std::vector<PaintDab>& out) const;
  void advance(const PaintBrushSample& sample, std::vector<PaintStrokeOp>& out);
  void curve(const PaintBrushSample& p0, const PaintBrushSample& p1, const PaintBrushSample& p2,
             const PaintBrushSample& p3, std::vector<PaintStrokeOp>& out);
  void place(const Input& input, std::vector<PaintStrokeOp>& out);
  void prepare_secondary(const AppearanceEntry& preset);  // paint_brush_secondary.cpp
  void place_secondary(Point world, Point tangent, std::vector<PaintStrokeOp>& out);
  [[nodiscard]] static std::shared_ptr<const std::array<float, 8>> soft_rings(double spacing, double amount);
  [[nodiscard]] bool ribbon_brush() const noexcept;
  [[nodiscard]] std::shared_ptr<const PaintArtworkMap> artwork_map() const;
  [[nodiscard]] double size_at(const Input& input) const;
  void snap(PaintDab& dab) const;
  [[nodiscard]] bool live_taper() const noexcept;
  void refresh_tail(std::vector<PaintStrokeOp>& out);
  void queue(PaintDab dab, std::vector<PaintStrokeOp>& out);

  PaintBrushSession session_;
  std::optional<AppearanceEntry> preset_;
  std::uint64_t seed_{};
  std::shared_ptr<const PaintTipShape> tip_;
  double base_diameter_{};       // world
  double minimum_spacing_{};     // world
  double pixels_per_world_{1};
  double tail_length_{};         // world; 0 without end taper or end artwork
  bool colored_{};
  // Textured family: stacked soft rings, or 2-5 smaller grain dabs per stamp.
  std::shared_ptr<const std::array<float, 8>> rings_;
  bool grains_{};
  std::shared_ptr<PaintStrokeTexture> texture_;
  std::vector<std::size_t> texture_layers_;  // authored index of each prepared layer
  std::uint32_t frames_{};
  std::shared_ptr<const PaintArtwork> artwork_;
  std::optional<Secondary> secondary_;
  std::deque<PaintBrushSample> raw_;  // newest pointer samples awaiting their curve segment
  std::optional<PaintBrushSample> last_;
  Point last_tangent_{1, 0};
  bool has_tangent_{};
  double carry_{}, distance_{}, curvature_{};
  BrushVelocity velocity_;       // fed by pointer samples, eased from dab to dab
  double velocity_distance_{};   // stroke distance velocity_ has eased up to, world
  double next_spacing_{};        // world distance to the next dab
  double along_extent_{};        // last dab's length along the stroke, world
  double tip_spacing_{};         // flattened nibs: spacing that keeps edge teeth subpixel, world
  std::size_t dabs_{};
  std::size_t copy_{};           // Shape Count: the current extra dab at this step
  double start_angle_{};         // degrees; random per stroke with Random start angle
  double queued_pressure_{1};    // pressure of the dab being queued into the tail
  std::deque<Pending> tail_;
  // Ribbon brushes: recent path points and their distances, for a steady direction.
  std::deque<std::pair<Point, double>> ribbon_path_;
};

}  // namespace vecto::core

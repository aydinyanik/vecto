#pragma once

#include "vecto/core/noise.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/copy_on_write.hpp"

#include <array>
#include <initializer_list>
#include <memory>
#include <cstdint>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>
#include <variant>
#include <string>

namespace vecto::core {

enum class BrushFamily : std::uint8_t { none, basic, calligraphic, art, pattern, scatter, textured };
enum class BrushTexture : std::uint8_t { grain, chalk, charcoal, soft, dry, watercolor, crayon };
// Image tips stamp the brush's embedded tip image (BrushBehavior::tip_image);
// without one they fall back to the round tip.
enum class BrushTip : std::uint8_t { round, stripe, star, leaf, image };
enum class BrushControl : std::uint8_t {
  none, pressure, direction, distance, tilt, tilt_direction, velocity,
  curvature, noise, sine_wave, custom_curve, roll
};
enum class BrushFitting : std::uint8_t { stretch, proportional, guides };
enum class BrushDirection : std::uint8_t { right, left, up, down };
enum class BrushColorization : std::uint8_t { original, stroke_color, tints, tints_and_shades, hue_shift };
enum class BrushMappingSpace : std::uint8_t { along_stroke, canvas, tip };
// Mask blends combine coverage `a` with a grain or secondary-tip value `b`
// (brush_mask_blend). Only modes meaningful on one grayscale channel exist.
enum class BrushMaskBlend : std::uint8_t {
  multiply, screen, overlay, subtract, minimum, maximum, color_burn, linear_burn, color_dodge, add,
  difference, exclusion, hard_light, soft_light, linear_light, divide
};
enum class BrushVariationSampling : std::uint8_t { along_stroke, per_stroke };
// How dabs within one stroke combine. Build Up accumulates their coverage; Glaze
// keeps the strongest dab at each point, so overlaps never exceed one dab's
// opacity and flow; Intense Glaze lets flow build up beneath the strongest dab's
// opacity, so pressure sets the ceiling a stroke builds toward. Layered Glaze is
// Glaze on a Paint Layer, except that a stroke going back over paint it laid
// earlier lays a second layer there, as a marker does; vector strokes Glaze.
enum class BrushRendering : std::uint8_t { build_up, glaze, intense_glaze, layered_glaze };
// How Burnt Edges darken the paint under a stroke's partly covered edges.
enum class BrushBurntBlend : std::uint8_t { multiply, linear_burn, color_burn };
enum class BrushVariationMethod : std::uint8_t { smooth_noise, independent };
// Which artwork groups a scatter/pattern stamp uses: every shape, one random
// variant group, or the variant groups in order.
enum class BrushVariants : std::uint8_t { all, random, cycle };
// Pattern brushes place start/end artwork once at the path ends around the
// repeating middle tile; other families use only middle artwork.
enum class BrushTilePart : std::uint8_t { middle, start, end };
// How a mixing brush carries the paint it picks up: an image of it, which
// streaks, or one averaged color, which blends flat.
enum class BrushMixCarry : std::uint8_t { smear, dull };

// A library artwork snapshot, normalized to a unit-height tile. Creating a brush
// from artwork is an explicit copy operation; applying it never expands its path.
// Polygon topology and source colors are edited by replacing the artwork snapshot.
struct BrushArtShape final {
  std::vector<std::vector<Point>> contours;
  Color color{34, 34, 34, 255};
  bool even_odd{};
  BrushTilePart part{BrushTilePart::middle};
  std::uint32_t variant{};  // shapes sharing a variant form one stamp choice
  friend bool operator==(const BrushArtShape&, const BrushArtShape&) = default;
};

template<class T> inline constexpr bool is_brush_mode =
    std::is_same_v<T, BrushFamily> ||
    std::is_same_v<T, BrushTexture> || std::is_same_v<T, BrushTip> ||
    std::is_same_v<T, BrushControl> || std::is_same_v<T, BrushFitting> ||
    std::is_same_v<T, BrushDirection> || std::is_same_v<T, BrushColorization> || std::is_same_v<T, BrushMixCarry> ||
    std::is_same_v<T, BrushMappingSpace> || std::is_same_v<T, BrushMaskBlend> ||
    std::is_same_v<T, BrushVariationSampling> || std::is_same_v<T, BrushVariationMethod> ||
    std::is_same_v<T, BrushRendering> || std::is_same_v<T, BrushBurntBlend> || std::is_same_v<T, BrushVariants> || std::is_same_v<T, ScalarNoiseFamily> ||
    std::is_same_v<T, ScalarNoiseCellularOutput> || std::is_same_v<T, ScalarNoiseCellularMetric> ||
    std::is_same_v<T, ScalarNoiseMapping>;

template<class T> constexpr auto brush_modes() {
  if constexpr (std::is_same_v<T, BrushFamily>) return std::array{
      std::pair{T::none, "none"}, std::pair{T::basic, "basic"},
      std::pair{T::calligraphic, "calligraphic"}, std::pair{T::art, "art"},
      std::pair{T::pattern, "pattern"}, std::pair{T::scatter, "scatter"},
      std::pair{T::textured, "textured"}};
  else if constexpr (std::is_same_v<T, BrushTexture>) return std::array{
      std::pair{T::grain, "grain"}, std::pair{T::chalk, "chalk"},
      std::pair{T::charcoal, "charcoal"}, std::pair{T::soft, "soft"},
       std::pair{T::dry, "dry"}, std::pair{T::watercolor, "watercolor"}, std::pair{T::crayon, "crayon"}};
  else if constexpr (std::is_same_v<T, BrushControl>) return std::array{
      std::pair{T::none, "none"}, std::pair{T::pressure, "pressure"},
      std::pair{T::direction, "direction"},
      std::pair{T::distance, "distance"}, std::pair{T::tilt, "tilt"},
      std::pair{T::tilt_direction, "tilt_direction"}, std::pair{T::velocity, "velocity"},
      std::pair{T::curvature, "curvature"}, std::pair{T::noise, "noise"},
      std::pair{T::sine_wave, "sine_wave"}, std::pair{T::custom_curve, "custom_curve"},
      std::pair{T::roll, "roll"}};
  else if constexpr (std::is_same_v<T, ScalarNoiseFamily>) return std::array{
      std::pair{T::smooth_fbm,"smooth_fbm"},std::pair{T::perlin,"perlin"},std::pair{T::simplex,"simplex"},
      std::pair{T::gabor,"gabor"},std::pair{T::turbulence,"turbulence"},std::pair{T::ridged,"ridged"},
      std::pair{T::curl_flow,"curl_flow"},std::pair{T::cellular,"cellular"},
      std::pair{T::phasor,"phasor"},std::pair{T::white,"white"},
      std::pair{T::box,"box"},std::pair{T::sparse,"sparse"},std::pair{T::ripple,"ripple"},
      std::pair{T::scratches,"scratches"},std::pair{T::paper,"paper"},std::pair{T::stone,"stone"},std::pair{T::wave,"wave"}};
  else if constexpr (std::is_same_v<T, ScalarNoiseMapping>) return std::array{
      std::pair{T::object_space,"object-space"},std::pair{T::canvas,"canvas"},std::pair{T::object_bounds,"object-bounds"}};
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularOutput>) return std::array{
      std::pair{T::f1,"f1"},std::pair{T::f2,"f2"},std::pair{T::f2_minus_f1,"f2_minus_f1"},
      std::pair{T::smooth_f1,"smooth_f1"},std::pair{T::cell_value,"cell_value"},
      std::pair{T::distance_to_edge,"distance_to_edge"},std::pair{T::n_sphere_radius,"n_sphere_radius"}};
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularMetric>) return std::array{
      std::pair{T::euclidean,"euclidean"},std::pair{T::manhattan,"manhattan"},
      std::pair{T::chebyshev,"chebyshev"},std::pair{T::minkowski,"minkowski"}};
  else if constexpr (std::is_same_v<T, BrushVariants>) return std::array{
      std::pair{T::all, "all"}, std::pair{T::random, "random"}, std::pair{T::cycle, "cycle"}};
  else if constexpr (std::is_same_v<T, BrushFitting>) return std::array{
      std::pair{T::stretch, "stretch"}, std::pair{T::proportional, "proportional"}, std::pair{T::guides, "guides"}};
  else if constexpr (std::is_same_v<T, BrushDirection>) return std::array{
      std::pair{T::right, "right"}, std::pair{T::left, "left"}, std::pair{T::up, "up"}, std::pair{T::down, "down"}};
  else if constexpr (std::is_same_v<T, BrushColorization>) return std::array{
      std::pair{T::original, "original"}, std::pair{T::stroke_color, "stroke_color"}, std::pair{T::tints, "tints"},
      std::pair{T::tints_and_shades, "tints_and_shades"}, std::pair{T::hue_shift, "hue_shift"}};
  else if constexpr (std::is_same_v<T, BrushMappingSpace>) return std::array{
      std::pair{T::along_stroke, "along_stroke"}, std::pair{T::canvas, "canvas"}, std::pair{T::tip, "tip"}};
  else if constexpr (std::is_same_v<T, BrushMaskBlend>) return std::array{
      std::pair{T::multiply, "multiply"}, std::pair{T::screen, "screen"}, std::pair{T::overlay, "overlay"},
      std::pair{T::subtract, "subtract"}, std::pair{T::minimum, "minimum"}, std::pair{T::maximum, "maximum"},
      std::pair{T::color_burn, "color_burn"}, std::pair{T::linear_burn, "linear_burn"},
      std::pair{T::color_dodge, "color_dodge"}, std::pair{T::add, "add"}, std::pair{T::difference, "difference"},
      std::pair{T::exclusion, "exclusion"}, std::pair{T::hard_light, "hard_light"},
      std::pair{T::soft_light, "soft_light"}, std::pair{T::linear_light, "linear_light"}, std::pair{T::divide, "divide"}};
  else if constexpr (std::is_same_v<T, BrushVariationSampling>) return std::array{
      std::pair{T::along_stroke, "along_stroke"}, std::pair{T::per_stroke, "per_stroke"}};
  else if constexpr (std::is_same_v<T, BrushVariationMethod>) return std::array{
      std::pair{T::smooth_noise,"smooth_noise"},std::pair{T::independent,"independent"}};
  else if constexpr (std::is_same_v<T, BrushRendering>) return std::array{
      std::pair{T::build_up, "build_up"}, std::pair{T::glaze, "glaze"}, std::pair{T::intense_glaze, "intense_glaze"},
      std::pair{T::layered_glaze, "layered_glaze"}};
  else if constexpr (std::is_same_v<T, BrushBurntBlend>) return std::array{
      std::pair{T::multiply, "multiply"}, std::pair{T::linear_burn, "linear_burn"}, std::pair{T::color_burn, "color_burn"}};
  else if constexpr (std::is_same_v<T, BrushMixCarry>) return std::array{
      std::pair{T::smear, "smear"}, std::pair{T::dull, "dull"}};
  else return std::array{std::pair{T::round, "round"}, std::pair{T::stripe, "stripe"},
      std::pair{T::star, "star"}, std::pair{T::leaf, "leaf"}, std::pair{T::image, "image"}};
}

inline std::vector<SplineProfilePoint> brush_curve_default() {
  static const std::vector<SplineProfilePoint> curve{
      {Uuid{"00000000-0000-7000-8000-000000000001"},0,0,{}, {1./3,1./3}},
      {Uuid{"00000000-0000-7000-8000-000000000002"},1,1,{-1./3,-1./3},{}}};
  return curve;
}
// Stable point IDs keep Bézier anchors and handles independently animatable.
struct BrushMapping final {
  BrushControl control{BrushControl::none};
  // Random spread around the value: at most this far below it and this far
  // above it. Size reads both as a fraction of the size; the rest in their own units.
  double variation_minus{};
  double variation_plus{};
  double minimum{};
  double maximum{1};
  std::vector<SplineProfilePoint> curve{brush_curve_default()};
  double input_range{1000}; // distance in local px; velocity in captured px/s
  double cycles{1};
  double phase{}; // cycles, shared by periodic inputs
  ScalarNoiseSettings noise;
  BrushVariationMethod variation_method{BrushVariationMethod::smooth_noise};
  ScalarNoiseSettings variation_noise;
  [[nodiscard]] bool varies() const noexcept { return variation_minus > 0 || variation_plus > 0; }
  // Whether the value differs from its base anywhere along a stroke.
  [[nodiscard]] bool active() const noexcept { return control != BrushControl::none || varies(); }
  friend bool operator==(const BrushMapping&, const BrushMapping&) = default;
};
// secondary_mix blends each dab's color from the Stroke color toward the
// brush's secondary color (0 = Stroke color, 1 = secondary color).
inline constexpr std::array<std::string_view, 14> brush_channels{
    "size", "angle", "flattening", "spacing", "taper_start", "taper_end",
    "scatter_x", "scatter_y", "hue", "saturation", "brightness", "opacity", "flow",
    "secondary_mix"};
inline constexpr std::size_t kBrushSizeChannel = 0;
inline constexpr std::size_t kBrushAngleChannel = 1;
inline constexpr std::size_t kBrushFlatteningChannel = 2;
inline constexpr std::size_t kBrushSpacingChannel = 3;
inline constexpr std::size_t kBrushTaperStartChannel = 4;
inline constexpr std::size_t kBrushTaperEndChannel = 5;
inline constexpr std::size_t kBrushScatterXChannel = 6;
inline constexpr std::size_t kBrushScatterYChannel = 7;
inline constexpr std::size_t kBrushHueChannel = 8;
inline constexpr std::size_t kBrushSaturationChannel = 9;
inline constexpr std::size_t kBrushBrightnessChannel = 10;
inline constexpr std::size_t kBrushOpacityChannel = 11;
inline constexpr std::size_t kBrushFlowChannel = 12;
inline constexpr std::size_t kBrushSecondaryMixChannel = 13;
inline constexpr Color kBrushSecondaryColorDefault{255, 255, 255, 255};
struct BrushParameter final {
  double value{};
  BrushMapping mapping{};
  friend bool operator==(const BrushParameter&, const BrushParameter&) = default;
};
// Immutable embedded image bytes with value semantics. Grain images reach
// kBrushTextureImageLimit² texels, so evaluated entries, masks and caches share one
// buffer instead of copying megabytes per evaluation; the content hash keys caches.
class BrushImagePixels final {
 public:
  BrushImagePixels() = default;
  BrushImagePixels(std::vector<std::uint8_t> bytes) { assign(std::move(bytes)); }  // NOLINT: implicit by design
  BrushImagePixels(std::initializer_list<std::uint8_t> bytes) { assign(std::vector<std::uint8_t>(bytes)); }
  BrushImagePixels& operator=(std::vector<std::uint8_t> bytes) { assign(std::move(bytes)); return *this; }
  BrushImagePixels& operator=(std::initializer_list<std::uint8_t> bytes) { assign(std::vector<std::uint8_t>(bytes)); return *this; }
  [[nodiscard]] bool empty() const noexcept { return !data_ || data_->bytes.empty(); }
  [[nodiscard]] std::size_t size() const noexcept { return data_ ? data_->bytes.size() : 0; }
  [[nodiscard]] const std::uint8_t* data() const noexcept { return data_ ? data_->bytes.data() : nullptr; }
  [[nodiscard]] std::uint8_t operator[](std::size_t i) const noexcept { return data_->bytes[i]; }
  [[nodiscard]] const std::uint8_t* begin() const noexcept { return data(); }
  [[nodiscard]] const std::uint8_t* end() const noexcept { return data() + size(); }
  [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept {
    static const std::vector<std::uint8_t> none;
    return data_ ? data_->bytes : none;
  }
  [[nodiscard]] std::uint64_t hash() const noexcept { return data_ ? data_->hash : 0; }
  friend bool operator==(const BrushImagePixels& a, const BrushImagePixels& b) noexcept {
    if (a.data_ == b.data_) return true;
    return a.hash() == b.hash() && a.bytes() == b.bytes();
  }

 private:
  struct Shared { std::vector<std::uint8_t> bytes; std::uint64_t hash{}; };
  void assign(std::vector<std::uint8_t> bytes);  // brush_mapping.cpp: hashes once
  std::shared_ptr<const Shared> data_;
};
// Largest embedded grain image side; imports downsample to fit.
inline constexpr std::uint32_t kBrushTextureImageLimit = 2048;
// Load limits for persisted brushes: a file-size sanity cap for brush libraries
// and a budget for the image bytes one document/library decode may allocate.
inline constexpr std::size_t kBrushLibraryFileLimit = std::size_t(512) << 20;
inline constexpr std::size_t kDecodedBrushImageBudget = std::size_t(1) << 30;
struct BrushTextureImage final {
  std::string name;
  std::uint32_t width{}, height{};
  // Embedded luminance/alpha mask, independent of the original file location.
  BrushImagePixels pixels;
  friend bool operator==(const BrushTextureImage&, const BrushTextureImage&) = default;
};
struct BrushTextureLayer final {
  Uuid id;
  std::string name{"Fine grain"};
  BrushTextureImage image;
  BrushTexture procedural{BrushTexture::grain};
  bool enabled{true};
  BrushMaskBlend blend{BrushMaskBlend::multiply};
  double opacity{1};
  BrushParameter strength{.65}, scale{1}, rotation{};
  BrushMappingSpace space{BrushMappingSpace::along_stroke};
  bool invert{}, lock_aspect{true}, deposition{};
  // Softens individual dry-grain boundaries while retaining solid pigment cores.
  double deposition_softness{};
  // Height blend: how far the grain acts as a relief the paint must rise over
  // (brush_grain_height) instead of a mask multiplied into the coverage.
  double height{};
  // Grain adjustments (brush_grain_value): random per-stroke offset in texture
  // periods, then brightness/contrast after invert.
  double offset_jitter{}, brightness{}, contrast{};
  // Along-stroke grain only: 1 rolls with the stroke, 0 travels with the brush
  // (the along coordinate is scaled, dragging the grain into streaks).
  double movement{1};
  // Along-stroke and tip grain: 1 follows the brush size, 0 keeps the paper's
  // document size (kBrushPaperTile units per scale); blended geometrically.
  double zoom{1};
  friend bool operator==(const BrushTextureLayer&, const BrushTextureLayer&) = default;
};
struct BrushMaskSource final {
  std::string name{"Pattern Dots"};
  BrushTip tip{BrushTip::round};
  BrushTexture texture{BrushTexture::grain};
  double texture_amount{}, flattening{}, angle{};
  std::vector<BrushArtShape> art;
  BrushTextureImage image;  // the captured preset's tip image (BrushTip::image)
  friend bool operator==(const BrushMaskSource&, const BrushMaskSource&) = default;
};
// Paint Layer wet media. Raster only and never animated: Paint Layer strokes
// become pixels, and vector strokes ignore these settings.
struct BrushWetMedia final {
  bool edges{};              // pigment gathers along the stroke's edges
  double edge_width{.25};    // brush diameters
  double edge_darken{.5};    // how much pigment gathers along the rim, darkening it
  double edge_amount{};      // how much paler the inside of the stroke is
  double edge_variation{.8}; // how far the rim follows how wet the stroke was (slow and firm is wetter)
  double edge_grain{.5};     // how much paper grain breaks the rim up
  bool mixing{};             // the brush picks up and mixes the paint it passes over
  BrushMixCarry carry{BrushMixCarry::smear};
  double wet{.5};            // canvas paint picked up per brush diameter
  double load{.8};           // share of fresh paint in what the brush lays down
  double dry_out{};          // fresh paint used up per brush diameter
  // Wet (pull) and Load (attack) above are Procreate's pull and attack.
  double pressure_mix{};     // light pressure lays fresh paint, firm pressure mixes
  double blur{};             // softens the picked-up paint laid down (radius, brush diameters / 4)
  double blur_jitter{};      // random per-dab reduction of the blur
  double softening{};        // carried paint blends toward its average color
  double wetness_jitter{};   // random per-dab reduction of Wet
  friend bool operator==(const BrushWetMedia&, const BrushWetMedia&) = default;
};
// Pen input processing applied while a stroke is captured (Pencil, Paint and
// the test pad). Tool data saved with the preset and never animated: the
// processed pressure and positions become the stroke's canonical input.
struct BrushPenInput final {
  double streamline{};          // 0..1 time-based lag of the drawn point behind the pen
  double stabilization{};       // 0..1 moving-average window over recent pen positions
  double pressure_smoothing{};  // 0..1 time-based smoothing of incoming pressure
  double pressure_response{};   // -1..1: positive = softer (more paint at light pressure)
  bool hover_fill{};            // Paint Layer cursor fills the tip with the brush color
  double hover_pressure{1};     // 0..1 pressure the hover cursor previews
  friend bool operator==(const BrushPenInput&, const BrushPenInput&) = default;
};
// BrushBehavior's defaults come from named functions, never lambdas in its member
// initializers: MSVC numbers such lambdas per translation unit, so two of them in one
// class can swap bodies when the linker folds them (the Windows Shadow Catcher crash).
[[nodiscard]] inline std::array<BrushMapping, brush_channels.size()> default_brush_mappings() {
  std::array<BrushMapping, brush_channels.size()> values;
  values[0].minimum = .05;
  values[kBrushAngleChannel].maximum = 360;
  values[kBrushHueChannel].minimum = -15;
  values[kBrushHueChannel].maximum = 15;
  return values;
}
[[nodiscard]] inline BrushTextureLayer default_dual_brush_texture() {
  BrushTextureLayer layer;
  layer.enabled = false;
  return layer;
}
struct BrushBehavior final {
  std::array<BrushMapping, brush_channels.size()> mappings = default_brush_mappings();
  std::vector<BrushTextureLayer> textures;
  // Bitmap tip for BrushTip::image (white = paint, alpha multiplied in), as a
  // texture layer's image is stored. Replaced only by a tip_image structure edit.
  BrushTextureImage tip_image;
  BrushMaskSource secondary;
  // The Dual Brush tip's own grain (brush.dual.texture.*), masking the secondary
  // stream before it blends with the primary. Off by default.
  BrushTextureLayer dual_texture = default_dual_brush_texture();
  BrushWetMedia wet;
  BrushPenInput pen;
  friend bool operator==(const BrushBehavior&, const BrushBehavior&) = default;
};
// Appearance entries hold brush settings behind a copy-on-write handle: entries
// that never edit them share one immutable default instead of ~29 KB each.
// Read with get(); write() detaches before mutating.
using SharedBrushBehavior = detail::CowValue<BrushBehavior>;
// The brush settings of `entry` with its constness: a mutable entry detaches,
// as non-const access to the document's copy-on-write storage does.
template <class Entry> auto& brush_behavior_of(Entry& entry) {
  if constexpr (std::is_const_v<Entry>) return entry.brush_behavior.get();
  else return entry.brush_behavior.write();
}
using BrushComponentValue = std::variant<double, bool, std::string>;
struct BrushComponentEdit final {
  std::string field;
  BrushComponentValue value;
  friend bool operator==(const BrushComponentEdit&, const BrushComponentEdit&) = default;
};
// Asset/topology commands preserve each target's authored companion parameters.
enum class BrushStructureAction { add, duplicate, remove, move, image, secondary, curve, tip_image, dual_image };
struct BrushStructureEdit final {
  BrushStructureAction action{BrushStructureAction::add};
  std::size_t index{}, destination{};
  BrushTextureLayer layer;
  BrushMaskSource secondary;
  std::string mapping;
  std::vector<SplineProfilePoint> points;
  std::vector<Uuid> previous_points;
  friend bool operator==(const BrushStructureEdit&, const BrushStructureEdit&) = default;
};

inline bool valid_brush_art(const std::vector<BrushArtShape>& art) noexcept {
  if (art.size() > 128) return false;
  std::size_t count{};
  for (const auto& shape : art) {
    if (!valid_color(shape.color) || shape.contours.empty() || shape.variant >= 128 ||
        shape.part > BrushTilePart::end) return false;
    for (const auto& contour : shape.contours) {
      count += contour.size();
      if (contour.size() < 3 || count > 16384) return false;
      for (const auto point : contour)
        if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
            std::abs(point.x) > 100 || std::abs(point.y) > 100) return false;
    }
  }
  return true;
}

}  // namespace vecto::core

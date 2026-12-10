#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "vecto/core/lens_model.hpp"

// The eight coordinates, clockwise from TL, in the incoming raster stage's owner-local space.
// Their meaning is the Coordinate Mode (docs/features/motion-tracking.md 8.1): Offsets from the
// incoming corners (the original semantics), or Destinations, absolute owner-local positions.
#define VECTO_CORNER_PIN_PROPERTIES(X) \
  X(top_left_x, 0., -1000000., 1000000.) \
  X(top_left_y, 0., -1000000., 1000000.) \
  X(top_right_x, 0., -1000000., 1000000.) \
  X(top_right_y, 0., -1000000., 1000000.) \
  X(bottom_right_x, 0., -1000000., 1000000.) \
  X(bottom_right_y, 0., -1000000., 1000000.) \
  X(bottom_left_x, 0., -1000000., 1000000.) \
  X(bottom_left_y, 0., -1000000., 1000000.) \
  X(strength, 1., 0., 1.)
// Optional lens of the pinned plane (TRACK-002, TRACK-004; docs/features/motion-tracking.md 11.2, 11.4,
// 12.2): with a lens other than the pinhole one (any distortion term nonzero, or a fisheye Lens Model)
// the four corners are raw (distorted) owner-local positions, the plane is the homography of their
// undistorted images, and every interior point is distorted back, so a pin on calibrated footage
// matches the tracked surface inside, not only at its corners. Owner-local principal point, focal
// length and pixel shape (Aspect, Skew: the lens basis of a non-uniformly scaled or non-square owner
// space, tracking_lens.hpp); the shared lens equation of lens_model.hpp (Lens Model, K1..K3, P1, P2)
// on x = P^-1 (p - c), the same model as the camera's (camera.lens_model, camera.distortion_*).
#define VECTO_CORNER_PIN_LENS_PROPERTIES(X) \
  X(lens_k1, 0., -2., 2.) \
  X(lens_k2, 0., -2., 2.) \
  X(lens_k3, 0., -2., 2.) \
  X(lens_p1, 0., -.5, .5) \
  X(lens_p2, 0., -.5, .5) \
  X(lens_focal, 1000., 1., 1000000.) \
  X(lens_center_x, 0., -1000000., 1000000.) \
  X(lens_center_y, 0., -1000000., 1000000.) \
  X(lens_aspect, 1., .01, 100.) \
  X(lens_skew, 0., -100., 100.)

namespace vecto::core {
struct Point;
struct Rect;
struct AffineTransform;
struct EvaluatedEffect;
struct EvaluatedScene;
struct DrawItem;
struct Uuid;
struct TrackingLens;
// One shared, animatable (Step) mode for the one coordinate set; never parallel arrays.
enum class CornerPinCoordinateMode : std::uint8_t { offsets, destinations };
template<class T> inline constexpr auto corner_pin_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto corner_pin_enum_names<CornerPinCoordinateMode> =
    std::array<std::string_view, 2>{"offsets", "destinations"};
// The lens's model (Step), by its persistent identity (lens_model.hpp).
template<> inline constexpr auto corner_pin_enum_names<LensModelKind> = kLensModelIds;
template<class T> constexpr std::string_view corner_pin_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < corner_pin_enum_names<T>.size() ? corner_pin_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_corner_pin_enum(std::string_view value) {
  for (std::size_t i = 0; i < corner_pin_enum_names<T>.size(); ++i)
    if (corner_pin_enum_names<T>[i] == value) return static_cast<T>(i);
  return {};
}
inline constexpr std::string_view kCornerPinCoordinateMode = "corner_pin.coordinate_mode";
inline constexpr std::string_view kCornerPinLensModel = "corner_pin.lens_model";
struct CornerPinSettings final {
#define VECTO_CORNER_MEMBER(NAME, DEFAULT, LOW, HIGH) double NAME{DEFAULT};
  VECTO_CORNER_PIN_PROPERTIES(VECTO_CORNER_MEMBER)
  VECTO_CORNER_PIN_LENS_PROPERTIES(VECTO_CORNER_MEMBER)
#undef VECTO_CORNER_MEMBER
  CornerPinCoordinateMode coordinate_mode{CornerPinCoordinateMode::offsets};
  LensModelKind lens_model{LensModelKind::brown_conrady};
  friend bool operator==(const CornerPinSettings&, const CornerPinSettings&) = default;
};
struct CornerPinPatch final {
#define VECTO_CORNER_MEMBER(NAME, DEFAULT, LOW, HIGH) std::optional<double> NAME;
  VECTO_CORNER_PIN_PROPERTIES(VECTO_CORNER_MEMBER)
  VECTO_CORNER_PIN_LENS_PROPERTIES(VECTO_CORNER_MEMBER)
#undef VECTO_CORNER_MEMBER
  std::optional<CornerPinCoordinateMode> coordinate_mode;
  std::optional<LensModelKind> lens_model;
  friend bool operator==(const CornerPinPatch&, const CornerPinPatch&) = default;
};
inline void apply_corner_pin_patch(CornerPinSettings& value, const CornerPinPatch& patch) {
#define VECTO_CORNER_APPLY(NAME, DEFAULT, LOW, HIGH) if (patch.NAME) value.NAME = *patch.NAME;
  VECTO_CORNER_PIN_PROPERTIES(VECTO_CORNER_APPLY)
  VECTO_CORNER_PIN_LENS_PROPERTIES(VECTO_CORNER_APPLY)
#undef VECTO_CORNER_APPLY
  if (patch.coordinate_mode) value.coordinate_mode = *patch.coordinate_mode;
  if (patch.lens_model) value.lens_model = *patch.lens_model;
}
inline bool valid_corner_pin(const CornerPinSettings& value) {
#define VECTO_CORNER_VALID(NAME, DEFAULT, LOW, HIGH) if (!std::isfinite(value.NAME) || value.NAME < LOW || value.NAME > HIGH) return false;
  VECTO_CORNER_PIN_PROPERTIES(VECTO_CORNER_VALID)
  VECTO_CORNER_PIN_LENS_PROPERTIES(VECTO_CORNER_VALID)
#undef VECTO_CORNER_VALID
  return value.coordinate_mode <= CornerPinCoordinateMode::destinations &&
      static_cast<std::size_t>(value.lens_model) < kLensModelIds.size();
}
inline constexpr std::array<double CornerPinSettings::*, 8> corner_pin_coordinates{
    &CornerPinSettings::top_left_x, &CornerPinSettings::top_left_y,
    &CornerPinSettings::top_right_x, &CornerPinSettings::top_right_y,
    &CornerPinSettings::bottom_right_x, &CornerPinSettings::bottom_right_y,
    &CornerPinSettings::bottom_left_x, &CornerPinSettings::bottom_left_y};
inline constexpr std::array<std::optional<double> CornerPinPatch::*, 8> corner_pin_patch_coordinates{
    &CornerPinPatch::top_left_x, &CornerPinPatch::top_left_y,
    &CornerPinPatch::top_right_x, &CornerPinPatch::top_right_y,
    &CornerPinPatch::bottom_right_x, &CornerPinPatch::bottom_right_y,
    &CornerPinPatch::bottom_left_x, &CornerPinPatch::bottom_left_y};
inline constexpr std::array<std::string_view, 9> corner_pin_property_names{
#define VECTO_CORNER_NAME(NAME, DEFAULT, LOW, HIGH) "corner_pin." #NAME,
    VECTO_CORNER_PIN_PROPERTIES(VECTO_CORNER_NAME)
#undef VECTO_CORNER_NAME
};
// The lens: its numbers, then the Lens Model (one coupled placement with the corners).
inline constexpr std::array<std::string_view, 11> corner_pin_lens_property_names{
#define VECTO_CORNER_NAME(NAME, DEFAULT, LOW, HIGH) "corner_pin." #NAME,
    VECTO_CORNER_PIN_LENS_PROPERTIES(VECTO_CORNER_NAME)
#undef VECTO_CORNER_NAME
    kCornerPinLensModel};
// The pin's lens as a calibration in owner-local units (inactive: the pinhole lens).
[[nodiscard]] TrackingLens corner_pin_lens(const CornerPinSettings&) noexcept;
// Where the pin puts the incoming rectangle's unit-square point `uv` (owner-local), lens included;
// none for a folded cage or outside the lens's invertible area.
[[nodiscard]] std::optional<Point> corner_pin_point(const CornerPinSettings&, Rect source, double strength, Point uv) noexcept;
// The shared native-stage resolution (bounds, handles and the Skia adapter): for incoming corner C
// (of `source`, the effect's corner_pin_source_bounds, so animated upstream bounds are followed)
// and stored coordinate P, delta = P (Offsets) or P - C (Destinations); a corner is C + s * delta.
[[nodiscard]] std::array<Point, 4> corner_pin_deltas(const CornerPinSettings&, Rect source) noexcept;
[[nodiscard]] std::array<Point, 4> corner_pin_quad(const CornerPinSettings&, Rect source, double strength = 1.) noexcept;
// The stored coordinate pair that leaves corner `corner` (0..3, TL..BL) where it comes in:
// zero offsets, or the incoming corner itself in Destinations mode (Reset).
[[nodiscard]] Point corner_pin_rest(CornerPinCoordinateMode, Rect source, std::size_t corner) noexcept;
// The coordinates (TL..BL x/y) that place the four corners at `quad` (owner-local) under `mode`.
[[nodiscard]] std::array<double, 8> corner_pin_coordinates_for(CornerPinCoordinateMode, Rect source,
                                                               const std::array<Point, 4>& quad) noexcept;
// Vector sharpness (8.1 Decision): the largest local magnification of the source-rectangle ->
// quad homography over the quad (>= 1, at most kCornerPinMaxMagnification); the upstream raster
// renders at this multiple so a pinned vector is never upsampled. 1 for a folded/collapsed quad.
inline constexpr double kCornerPinMaxMagnification = 16;
[[nodiscard]] double corner_pin_magnification(const CornerPinSettings&, Rect source, double strength) noexcept;
// Strength's largest value anywhere (its base value or a Field map's support maximum), 0..1.
[[nodiscard]] double corner_pin_peak_strength(const EvaluatedEffect&) noexcept;
[[nodiscard]] Rect corner_pin_effect_bounds(Rect input, const EvaluatedEffect&, AffineTransform) noexcept;
// The inverse warp of an evaluated Corner Pin at its base Strength: the owner-local point whose
// pixels the pin shows at owner-local `local`; none where it shows none of its input (canvas hit tests).
// `beyond_input` also maps points outside the pinned quad through the plane's extension (a drag that
// continues a pick); none only where the plane has no inverse (behind its horizon, outside the lens).
[[nodiscard]] std::optional<Point> corner_pin_source_point(const EvaluatedEffect&, Point local,
                                                           bool beyond_input = false) noexcept;
// The incoming rectangle (owner-local) a Corner Pin effect had in an evaluated scene: its
// corner_pin_source_bounds on the first draw item or filter scope carrying it; none when absent.
[[nodiscard]] std::optional<Rect> corner_pin_source_in(const EvaluatedScene&, const Uuid& effect) noexcept;

// Canvas picking through Corner Pins (docs/workflows/selection.md). A pick answers whether `item` shows
// at canvas point `world` and, on a hit, returns the pick point: `world` with every Corner Pin that moves
// the item's pixels undone (its FX groups' pins, then its own), in the same canvas space. Code that maps
// the click into the item's geometry afterwards maps this point instead of `world` (through world_matrix,
// a perspective plane or a 3-D card as before), so edits land where the pinned artwork is drawn. Without
// pins it is `world` itself; a pin below full opacity that leaves its input showing may also hit there.
//
// The FX-group (paint scope) pins of one evaluated scene, built once per published frame: the item-index
// runs sharing one chain of pinned scopes. Empty (picks pay nothing for scopes) without such a pin.
class SceneCornerPins final {
 public:
  SceneCornerPins() = default;
  explicit SceneCornerPins(const EvaluatedScene&);
  [[nodiscard]] bool empty() const noexcept { return runs_.empty(); }
  // Any pin in the scene, an item's own included (picks of its items skip all pin work otherwise).
  [[nodiscard]] bool any() const noexcept { return own_ || !runs_.empty(); }
  // The pinned paint-scope indices holding item `index`, outer scope first; O(log runs).
  [[nodiscard]] std::span<const std::size_t> scopes(std::size_t index) const noexcept;

 private:
  struct Run final { std::size_t begin{}, end{}, first{}, count{}; };
  std::vector<Run> runs_;
  std::vector<std::size_t> chains_;
  bool own_{};
};
// An item's own pins only (an item outside any published scene).
[[nodiscard]] std::optional<Point> pick_draw_item(const DrawItem&, Point world, double view_tolerance = 0) noexcept;
// A hit_order candidate of `scene` (`pins` built from that scene, never another): its FX groups' pins too. An item that is not
// one of `scene`'s items (nested scenes, 3-D Layer snapshots, particle templates) gets its own pins only.
[[nodiscard]] std::optional<Point> pick_scene_item(const EvaluatedScene&, const SceneCornerPins&, const DrawItem&,
                                                   Point world, double view_tolerance = 0) noexcept;
// pick_scene_item's yes/no for code that only needs the item (selection, hover): no pick point.
[[nodiscard]] bool hit_scene_item(const EvaluatedScene&, const SceneCornerPins&, const DrawItem&, Point world,
                                  double view_tolerance = 0) noexcept;
// Any canvas point through the same pins, beyond the pinned area too (corner_pin_source_point's
// `beyond_input`). `world` itself when nothing pins the item; none where the pins have no inverse.
[[nodiscard]] std::optional<Point> unpin_scene_point(const EvaluatedScene&, const SceneCornerPins&, const DrawItem&,
                                                     Point world) noexcept;
// The same mapping captured from one frame: a drag that continues a pick maps every pointer sample
// through the pins as they were at the press, so an edit that changes the pinned bounds (and with them
// a bounds-following pin) never feeds back into its own samples. Empty: nothing pins the item.
class CornerPinChain final {
 public:
  struct Pins;
  [[nodiscard]] bool empty() const noexcept { return !pins_; }
  [[nodiscard]] std::optional<Point> unpin(Point world) const noexcept;

 private:
  friend CornerPinChain corner_pin_chain(const EvaluatedScene&, const SceneCornerPins&, const DrawItem&);
  std::shared_ptr<const Pins> pins_;
};
[[nodiscard]] CornerPinChain corner_pin_chain(const EvaluatedScene&, const SceneCornerPins&, const DrawItem&);
} // namespace vecto::core

#pragma once
#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// The rig shape of a plain Null: a viewport-only control drawn on the canvas while
// View › Helpers is on, never rendered, cached or exported. It sits on the Null's
// pivot and follows its evaluated transform; picking it selects the Null.
enum class NullShape : std::uint8_t {
  none, point, cross, crosshair, circle, square, diamond, triangle, hexagon, star,
  arrow, double_arrow, four_arrows, rotate_arrow, eye, pin, numeric, slider, region
};
// The Null transform channel a Numeric shape shows (its sampled local value).
enum class NullValue : std::uint8_t { position_x, position_y, rotation, scale_x, scale_y };

struct NullDisplayIntent final {
  NullShape shape{NullShape::none};
  double size{40};         // height in Null space; width = size * aspect
  double aspect{1};
  double rotation{0};      // degrees, the shape only
  double line_width{1.5};  // screen pixels
  Color color{250, 196, 30, 255};
  bool fill{};             // translucent fill of closed outlines
  NullValue value{NullValue::position_x};
  double decimals{1};      // Numeric digits after the point, rounded
  // Slider and 2D Region controls: typed values inside the shape's frame, which the
  // Null's Transform positions. The handle shows the value clamped to Minimum..Maximum
  // (Y up on a region); Neutral is the reset value; Step snaps drags (0: continuous).
  double control_x{0}, control_y{0};
  double minimum_x{0}, maximum_x{1}, minimum_y{0}, maximum_y{1};
  double neutral_x{0}, neutral_y{0};
  double step{0};
  friend bool operator==(const NullDisplayIntent&, const NullDisplayIntent&) = default;
};

inline constexpr std::string_view kNullDisplayPrefix = "null.";
inline constexpr std::string_view kNullShape = "null.shape";
inline constexpr std::string_view kNullSize = "null.size";
inline constexpr std::string_view kNullAspect = "null.aspect";
inline constexpr std::string_view kNullRotation = "null.rotation";
inline constexpr std::string_view kNullLineWidth = "null.line_width";
inline constexpr std::string_view kNullColor = "null.color";
inline constexpr std::string_view kNullFill = "null.fill";
inline constexpr std::string_view kNullValue = "null.value";
inline constexpr std::string_view kNullDecimals = "null.decimals";
inline constexpr std::string_view kNullControlX = "null.control_x";
inline constexpr std::string_view kNullControlY = "null.control_y";
inline constexpr std::string_view kNullMinimumX = "null.minimum_x";
inline constexpr std::string_view kNullMaximumX = "null.maximum_x";
inline constexpr std::string_view kNullMinimumY = "null.minimum_y";
inline constexpr std::string_view kNullMaximumY = "null.maximum_y";
inline constexpr std::string_view kNullNeutralX = "null.neutral_x";
inline constexpr std::string_view kNullNeutralY = "null.neutral_y";
inline constexpr std::string_view kNullStep = "null.step";

[[nodiscard]] constexpr bool null_display_property(std::string_view id) noexcept {
  return id == kNullShape || id == kNullSize || id == kNullAspect || id == kNullRotation || id == kNullLineWidth ||
         id == kNullColor || id == kNullFill || id == kNullValue || id == kNullDecimals || id == kNullControlX ||
         id == kNullControlY || id == kNullMinimumX || id == kNullMaximumX || id == kNullMinimumY ||
         id == kNullMaximumY || id == kNullNeutralX || id == kNullNeutralY || id == kNullStep;
}

struct NullDisplayNumber final {
  std::string_view id;
  double NullDisplayIntent::* member;
  double minimum, maximum;
};
inline constexpr std::array kNullDisplayNumbers{
  NullDisplayNumber{kNullSize, &NullDisplayIntent::size, 0.1, 100000},
  NullDisplayNumber{kNullAspect, &NullDisplayIntent::aspect, 0.05, 20},
  NullDisplayNumber{kNullRotation, &NullDisplayIntent::rotation, -36000, 36000},
  NullDisplayNumber{kNullLineWidth, &NullDisplayIntent::line_width, 0.25, 20},
  NullDisplayNumber{kNullDecimals, &NullDisplayIntent::decimals, 0, 4},
  NullDisplayNumber{kNullControlX, &NullDisplayIntent::control_x, -1e9, 1e9},
  NullDisplayNumber{kNullControlY, &NullDisplayIntent::control_y, -1e9, 1e9},
  NullDisplayNumber{kNullMinimumX, &NullDisplayIntent::minimum_x, -1e9, 1e9},
  NullDisplayNumber{kNullMaximumX, &NullDisplayIntent::maximum_x, -1e9, 1e9},
  NullDisplayNumber{kNullMinimumY, &NullDisplayIntent::minimum_y, -1e9, 1e9},
  NullDisplayNumber{kNullMaximumY, &NullDisplayIntent::maximum_y, -1e9, 1e9},
  NullDisplayNumber{kNullNeutralX, &NullDisplayIntent::neutral_x, -1e9, 1e9},
  NullDisplayNumber{kNullNeutralY, &NullDisplayIntent::neutral_y, -1e9, 1e9},
  NullDisplayNumber{kNullStep, &NullDisplayIntent::step, 0, 1e9},
};

// Stored names, in enum order.
inline constexpr std::array<std::string_view, 19> kNullShapeNames{
  "none", "point", "cross", "crosshair", "circle", "square", "diamond", "triangle", "hexagon", "star",
  "arrow", "double_arrow", "four_arrows", "rotate_arrow", "eye", "pin", "numeric", "slider", "region"};
inline constexpr std::array<std::string_view, 5> kNullValueNames{
  "position_x", "position_y", "rotation", "scale_x", "scale_y"};
[[nodiscard]] constexpr std::string_view null_shape_name(NullShape value) noexcept {
  return kNullShapeNames[static_cast<std::size_t>(value)];
}
[[nodiscard]] constexpr std::string_view null_value_name(NullValue value) noexcept {
  return kNullValueNames[static_cast<std::size_t>(value)];
}
[[nodiscard]] constexpr std::optional<NullShape> parse_null_shape(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kNullShapeNames.size(); ++i)
    if (kNullShapeNames[i] == name) return static_cast<NullShape>(i);
  return std::nullopt;
}
[[nodiscard]] constexpr std::optional<NullValue> parse_null_value(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kNullValueNames.size(); ++i)
    if (kNullValueNames[i] == name) return static_cast<NullValue>(i);
  return std::nullopt;
}

// One outline of a rig shape, in the Null's local space.
struct NullShapeContour final {
  std::vector<Point> points;
  bool closed{};
  bool filled{};  // closed and drawn filled: translucent with Fill on
  bool solid{};   // filled opaque whatever Fill says (the Point, the Eye's iris)
  friend bool operator==(const NullShapeContour&, const NullShapeContour&) = default;
};
// The outlines of `display` centered on `center` (the Null's pivot). A Numeric shape
// draws `value` as segment digits; other shapes ignore it.
[[nodiscard]] std::vector<NullShapeContour> null_shape_contours(const NullDisplayIntent& display, Point center,
                                                                double value = 0);
// Slider and 2D Region shapes carry control values.
[[nodiscard]] constexpr bool null_control_shape(NullShape shape) noexcept {
  return shape == NullShape::slider || shape == NullShape::region;
}
// A control's value on one axis clamped to its range (a reversed range clamps too).
[[nodiscard]] double null_control_value(const NullDisplayIntent& display, bool y) noexcept;
// The control handle's center in Null space, for the shape centered on `center`.
[[nodiscard]] Point null_control_handle(const NullDisplayIntent& display, Point center) noexcept;
// The radius of the handle in Null space.
[[nodiscard]] double null_control_handle_radius(const NullDisplayIntent& display) noexcept;
// The X and Y values a Null-space handle position stands for, clamped and snapped
// to Step from Minimum. A slider leaves Y at its current value.
[[nodiscard]] std::array<double, 2> null_control_values_at(const NullDisplayIntent& display, Point center,
                                                           Point handle) noexcept;
// The text a Numeric shape shows for `value`: Decimals digits, never "-0".
[[nodiscard]] std::string null_numeric_text(const NullDisplayIntent& display, double value);

struct GroupIntent;
class Document;
// A Null without a specialized role (Layout, FX layer, Camera, Bone, Pattern, ...).
[[nodiscard]] bool plain_null(const GroupIntent& group) noexcept;
// The display of a plain Null; nullptr for any other object.
[[nodiscard]] const NullDisplayIntent* null_display_of(const Document& document, const Uuid& id) noexcept;
[[nodiscard]] NullDisplayIntent* mutable_null_display_of(Document& document, const Uuid& id);
// The sampled transform channel a Numeric shape shows (scale in percent).
[[nodiscard]] std::optional<double> null_display_value(const Document& document, const Uuid& id) noexcept;

}  // namespace vecto::core

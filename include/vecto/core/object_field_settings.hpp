#pragma once
// Object Field (docs/features/object-field.md): transform data of referenced objects,
// sampled across space.
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

enum class ObjectFieldAttribute : std::uint8_t {
  position, rotation, scale, origin, opacity, bounds_size, area, angular_velocity, scale_rate,
  object_index, random, hierarchy_depth, stacking_order,
  velocity, speed, acceleration, displacement, local_coordinate, distance_from_origin,
  angle_around_origin, distance_to_edge, coverage
};
enum class ObjectFieldComponent : std::uint8_t { whole, x, y, length, angle };
enum class ObjectFieldSpace : std::uint8_t { world, local };
enum class ObjectFieldCoordinates : std::uint8_t { bounds_uv, local_units };
enum class ObjectFieldHierarchy : std::uint8_t { per_root, per_object };
enum class ObjectFieldOverlap : std::uint8_t { topmost, maximum, average, sum };
enum class ObjectFieldOutside : std::uint8_t { none, spread };

template <class T> inline constexpr auto object_field_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto object_field_names<ObjectFieldAttribute> = std::array<std::string_view, 22>{
    "position", "rotation", "scale", "origin", "opacity", "bounds_size", "area", "angular_velocity", "scale_rate",
    "object_index", "random", "hierarchy_depth", "stacking_order",
    "velocity", "speed", "acceleration", "displacement", "local_coordinate", "distance_from_origin",
    "angle_around_origin", "distance_to_edge", "coverage"};
template <> inline constexpr auto object_field_names<ObjectFieldComponent> =
    std::array<std::string_view, 5>{"whole", "x", "y", "length", "angle"};
template <> inline constexpr auto object_field_names<ObjectFieldSpace> = std::array<std::string_view, 2>{"world", "local"};
template <> inline constexpr auto object_field_names<ObjectFieldCoordinates> =
    std::array<std::string_view, 2>{"bounds_uv", "local_units"};
template <> inline constexpr auto object_field_names<ObjectFieldHierarchy> =
    std::array<std::string_view, 2>{"per_root", "per_object"};
template <> inline constexpr auto object_field_names<ObjectFieldOverlap> =
    std::array<std::string_view, 4>{"topmost", "maximum", "average", "sum"};
template <> inline constexpr auto object_field_names<ObjectFieldOutside> = std::array<std::string_view, 2>{"none", "spread"};
template <class T> constexpr std::string_view object_field_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < object_field_names<T>.size() ? object_field_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_object_field(std::string_view text) noexcept {
  for (std::size_t i = 0; i < object_field_names<T>.size(); ++i)
    if (text == object_field_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

// Vector2 attributes offer every Component; scalar ones read their single value.
[[nodiscard]] constexpr bool object_field_vector(ObjectFieldAttribute value) noexcept {
  using A = ObjectFieldAttribute;
  return value == A::position || value == A::scale || value == A::origin || value == A::bounds_size ||
      value == A::scale_rate || value == A::velocity || value == A::acceleration || value == A::displacement ||
      value == A::local_coordinate;
}
// Attributes whose value varies inside one object (sampled per point, not per object).
[[nodiscard]] constexpr bool object_field_spatial(ObjectFieldAttribute value) noexcept {
  return value >= ObjectFieldAttribute::velocity;
}
// Attributes read from published object motion.
[[nodiscard]] constexpr bool object_field_motion(ObjectFieldAttribute value) noexcept {
  using A = ObjectFieldAttribute;
  return value == A::velocity || value == A::speed || value == A::acceleration || value == A::displacement ||
      value == A::angular_velocity || value == A::scale_rate;
}
// The input range that suits an attribute's typical values (applied when the Attribute
// changes while Input Min/Max still hold the previous Attribute's suggestion).
struct ObjectFieldRange final { double low, high; };
[[nodiscard]] constexpr ObjectFieldRange object_field_suggested_range(ObjectFieldAttribute value) noexcept {
  using A = ObjectFieldAttribute;
  switch (value) {
    case A::position: case A::displacement: return {-1000, 1000};
    case A::rotation: case A::angle_around_origin: return {-180, 180};
    case A::scale: return {0, 2};
    case A::origin: return {-500, 500};
    case A::opacity: case A::random: case A::local_coordinate: case A::coverage: return {0, 1};
    case A::bounds_size: return {0, 1000};
    case A::area: return {0, 100000};
    case A::angular_velocity: return {-360, 360};
    case A::scale_rate: return {-2, 2};
    case A::object_index: case A::hierarchy_depth: case A::stacking_order: return {0, 10};
    case A::velocity: return {-1000, 1000};
    case A::speed: return {0, 1000};
    case A::acceleration: return {-5000, 5000};
    case A::distance_from_origin: return {0, 500};
    case A::distance_to_edge: return {-50, 50};
  }
  return {0, 1};
}

inline constexpr std::size_t kMaxObjectFieldObjects = 256;
inline constexpr std::string_view kFieldObjectAttribute = "field.object.attribute";
inline constexpr std::string_view kFieldObjectInputLow = "field.object.input_low";
inline constexpr std::string_view kFieldObjectInputHigh = "field.object.input_high";
// Objects list edits (structural, not animatable): add an ID, clear, and per-entry
// "field.objects.<uuid>.source" (replace; empty removes) and ".remove".
inline constexpr std::string_view kFieldObjectsPrefix = "field.objects.";
inline constexpr std::string_view kFieldObjectsAdd = "field.objects.add";
inline constexpr std::string_view kFieldObjectsClear = "field.objects.clear";
// The same protocol serves the Curvature Field's Sources and Occluders lists under their
// own prefixes.
[[nodiscard]] inline std::string object_field_source_property(const Uuid& entry, std::string_view action,
                                                              std::string_view prefix = kFieldObjectsPrefix) {
  return std::string(prefix) + entry.text() + "." + std::string(action);
}
[[nodiscard]] inline std::optional<Uuid> object_field_source_entry(std::string_view property,
                                                                   std::string_view prefix = kFieldObjectsPrefix) {
  if (!property.starts_with(prefix)) return std::nullopt;
  property.remove_prefix(prefix.size());
  const auto dot = property.find('.');
  if (dot == std::string_view::npos) return std::nullopt;
  const std::string text(property.substr(0, dot));
  if (!is_uuid_v7(text)) return std::nullopt;
  return Uuid{text};
}
inline constexpr double kMaxObjectFieldDistance = 1e6;

struct ObjectFieldSettings final {
  ObjectFieldAttribute attribute{ObjectFieldAttribute::velocity};
  ObjectFieldComponent component{ObjectFieldComponent::whole};
  ObjectFieldSpace space{ObjectFieldSpace::world};
  ObjectFieldCoordinates coordinates{ObjectFieldCoordinates::bounds_uv};
  ObjectFieldHierarchy hierarchy{ObjectFieldHierarchy::per_root};
  ObjectFieldOverlap overlap{ObjectFieldOverlap::topmost};
  ObjectFieldOutside outside{ObjectFieldOutside::none};
  double radius{50.0};
  double blur{};
  double reference_frame{};
  double input_low{-1000.0};
  double input_high{1000.0};
  friend bool operator==(const ObjectFieldSettings&, const ObjectFieldSettings&) = default;
};

// Spread's soft edge, shared by the CPU sampler and the GPU program: the outline grows by
// `grow`, then a Gaussian of `sigma` softens it (document units). Radius sets where the
// fade ends; Blur widens the softening so neighbouring objects blend together.
struct ObjectFieldSoftness final { double grow{}, sigma{}; };
[[nodiscard]] inline ObjectFieldSoftness object_field_softness(const ObjectFieldSettings& value) noexcept {
  if (value.outside != ObjectFieldOutside::spread) return {};
  const double spread = value.radius / 4, blur = value.blur / 2;
  return {value.radius / 2, std::sqrt(spread * spread + blur * blur)};
}
// The weight `distance` units outside an outline (negative inside) under `softness`.
[[nodiscard]] inline double object_field_weight(ObjectFieldSoftness softness, double distance) noexcept {
  if (!(softness.sigma > 0)) return distance <= softness.grow ? 1.0 : 0.0;
  return 0.5 * std::erfc((distance - softness.grow) / (softness.sigma * 1.4142135623730951));
}
// Beyond this distance outside an outline the weight is below 1/1000.
[[nodiscard]] inline double object_field_reach(ObjectFieldSoftness softness) noexcept {
  return softness.grow + 3.1 * softness.sigma;
}

[[nodiscard]] inline bool valid_object_field(const ObjectFieldSettings& value) noexcept {
#define VECTO_OBJECT_FIELD_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_OBJECT_FIELD_CHOICE(P, M, LABEL, TYPE) if (object_field_name(value.M).empty()) return false;
#include "vecto/core/object_field_properties.inc"
#undef VECTO_OBJECT_FIELD_NUMBER
#undef VECTO_OBJECT_FIELD_CHOICE
  return true;
}
}  // namespace vecto::core

#pragma once

#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {

// Parametric source geometry, in object-local document units: X right, Y down,
// Z away from the default front camera. Placement belongs to TransformIntent.
enum class Parametric3DKind : std::uint8_t {
  box, slab, sphere, ellipsoid, dome, cylinder, cone, tube, disc, torus,
  capsule, tank, prism, pyramid, wedge, platonic, star, gear, arrow, elbow,
  helix, spiral, knot, twisted, ribbed, wireframe, orbital, outline, inflated,
  flower, crystal, perforated, beaded, stacked, wave, spool, cluster
};

struct Parametric3DType final {
  Parametric3DKind kind;
  std::string_view id;
  std::string_view label;
  bool abstract;
};

enum class Parametric3DEdge : std::uint8_t { none, bevel, fillet };

struct Parametric3DIntent final {
  Parametric3DKind kind{Parametric3DKind::box};
  double width{240};
  double height{240};
  double depth{240};
  double radius{120};
  double inner_radius{60};
  double top_radius{60};
  double tube_radius{16};
  double thickness{24};
  double sides{6};
  double count{8};
  double turns{3};
  double pitch{50};
  double taper{};
  double twist{180};
  double phase{};
  double amplitude{20};
  double frequency{4};
  double rib_depth{10};
  double cap_height{40};
  double hole_radius{50};
  double bevel_radius{8};
  double bevel_segments{6};
  double segments{64};
  double start_angle{};
  double sweep_angle{360};
  double latitude_start{};
  double latitude_end{180};
  double variant{};
  Parametric3DEdge edges{Parametric3DEdge::fillet};
  friend bool operator==(const Parametric3DIntent&, const Parametric3DIntent&) = default;
};

struct Parametric3DNumber final {
  std::string_view id;
  std::string_view label;
  std::string_view section;
  double Parametric3DIntent::*member;
  double minimum;
  double maximum;
  double step;
  bool integral;
  bool length;
  std::string_view help;
};

struct Parametric3DOption final { std::string_view value, label; };
struct Parametric3DChoice final {
  std::string_view id, label, help;
  std::span<const Parametric3DOption> options;
};

[[nodiscard]] std::span<const Parametric3DType> parametric_3d_types() noexcept;
[[nodiscard]] std::span<const Parametric3DNumber> parametric_3d_numbers() noexcept;
[[nodiscard]] std::span<const Parametric3DChoice> parametric_3d_choices() noexcept;
[[nodiscard]] const Parametric3DType* parametric_3d_type(Parametric3DKind) noexcept;
[[nodiscard]] std::optional<Parametric3DKind> parse_parametric_3d_kind(std::string_view) noexcept;
[[nodiscard]] bool parametric_3d_uses(Parametric3DKind, std::string_view property) noexcept;
[[nodiscard]] bool valid_parametric_3d(const Parametric3DIntent&) noexcept;
[[nodiscard]] Parametric3DIntent default_parametric_3d(Parametric3DKind) noexcept;
// Disposable implicit-surface parameters: keep sub-cell features resolvable on
// a bounded grid. Never assign this evaluation copy to authored document state.
[[nodiscard]] Parametric3DIntent parametric_3d_sampling_parameters(const Parametric3DIntent&) noexcept;
// Conservative object-local bounds; surface evaluation may adjust sizes to avoid
// overlap or unresolved features, but never writes them back to authored intent.
[[nodiscard]] std::array<double, 3> parametric_3d_half_extents(const Parametric3DIntent&) noexcept;
inline constexpr std::string_view kParametric3DPrefix = "primitive3d.";
inline constexpr std::string_view kParametric3DEdges = "primitive3d.edges";

}  // namespace vecto::core

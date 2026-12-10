#pragma once
// Growth Field: a front spreads from seed points through connected artwork. Each point
// stores the arrival time of the front, solved once per input change; every frame only
// compares that map with the growth clock (docs/features/growth-field.md).
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// What bounds the rings: the silhouette, or edges detected inside image colors.
enum class GrowthOutline : std::uint8_t { alpha, edges };
// What a source contributes to the solve: its render with its FX, or its input before them.
enum class GrowthSourceStage : std::uint8_t { final_output, pre_fx };
// What the Field outputs at a point, as a 0-1 signal.
enum class GrowthOutput : std::uint8_t { reveal, age, front, arrival, speed_map, direction };

template <class T> inline constexpr auto growth_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto growth_names<GrowthOutline> =
    std::array<std::string_view, 2>{"alpha", "edges"};
template <> inline constexpr auto growth_names<GrowthSourceStage> =
    std::array<std::string_view, 2>{"final_output", "pre_fx"};
template <> inline constexpr auto growth_names<GrowthOutput> =
    std::array<std::string_view, 6>{"reveal", "age", "front", "arrival", "speed_map", "direction"};
template <class T> constexpr std::string_view growth_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < growth_names<T>.size() ? growth_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_growth(std::string_view text) noexcept {
  for (std::size_t i = 0; i < growth_names<T>.size(); ++i)
    if (text == growth_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

// NUMBER(suffix, member, label, low, high, display scale), CHOICE(suffix, member, label, type),
// BOOL(suffix, member, label), under "field.growth.<suffix>".
//
// Time and Look settings only change how the solved map is read, so they animate freely
// and per frame. Solve settings change the map itself: they are static unless Re-solve
// Every Frame is on (growth_solve_property).
#define VECTO_GROWTH_FIELD_PROPERTIES(NUMBER, CHOICE, BOOL) \
  NUMBER("speed", speed, "Speed", -100000.0, 100000.0, 1.0) \
  NUMBER("delay", delay, "Delay", -3600.0, 3600.0, 1.0) \
  CHOICE("output", output, "Output", GrowthOutput) \
  NUMBER("trail_length", trail_length, "Trail Length", 0.001, 1000000.0, 1.0) \
  NUMBER("softness", softness, "Softness", 0.0, 10000.0, 1.0) \
  NUMBER("push", push, "Push", -100000.0, 100000.0, 1.0) \
  NUMBER("direction_smoothing", direction_smoothing, "Direction Smoothing", 0.0, 10000.0, 1.0) \
  CHOICE("source_stage", source_stage, "Source Stage", GrowthSourceStage) \
  CHOICE("outline", outline, "Outline", GrowthOutline) \
  NUMBER("threshold", threshold, "Threshold", 0.0, 1.0, 100.0) \
  NUMBER("smoothness", smoothness, "Smoothness", 0.0, 256.0, 1.0) \
  NUMBER("ring_influence", ring_influence, "Ring Influence", 0.0, 1.0, 100.0) \
  NUMBER("ring_count", ring_count, "Ring Count", 1.0, 256.0, 1.0) \
  NUMBER("ring_width", ring_width, "Ring Width", 0.01, 100000.0, 1.0) \
  NUMBER("ring_softness", ring_softness, "Ring Softness", 0.0, 1.0, 100.0) \
  NUMBER("edge_inset", edge_inset, "Edge Inset", -100000.0, 100000.0, 1.0) \
  NUMBER("ring_speed_variation", ring_speed_variation, "Speed Variation", 0.0, 1.0, 100.0) \
  NUMBER("ring_speed_seed", ring_speed_seed, "Variation Seed", 0.0, 100000.0, 1.0) \
  BOOL("ring_walk", ring_walk, "Ring Walk") \
  NUMBER("ring_wall_delay", ring_wall_delay, "Wall Delay", 0.0, 10.0, 100.0) \
  NUMBER("gap_speed", gap_speed, "Gap Speed", 0.0, 1.0, 100.0) \
  NUMBER("bridge_thickness", bridge_thickness, "Bridge Thickness", 0.0, 10000.0, 1.0) \
  NUMBER("seed_radius", seed_radius, "Seed Radius", 0.0, 10000.0, 1.0) \
  NUMBER("resolution", resolution, "Resolution", 0.05, 4.0, 100.0) \
  NUMBER("solve_frame", solve_frame, "Solve Frame", 0.0, 100000000.0, 1.0) \
  BOOL("resolve_every_frame", resolve_every_frame, "Re-solve Every Frame")

struct GrowthFieldSettings final {
  // Time: units per second along the fastest path, starting after Delay seconds.
  double speed{200.0};
  double delay{};
  // Look: Age and Front span Trail Length units behind the front.
  GrowthOutput output{GrowthOutput::age};
  double trail_length{400.0};
  double softness{2.0};
  // A Vector2 Value layer always receives the front's travel direction times Push,
  // fading over Trail Length. Direction Smoothing is how far around a point it is measured.
  double push{40.0};
  double direction_smoothing{6.0};
  // Solve.
  GrowthSourceStage source_stage{GrowthSourceStage::final_output};
  GrowthOutline outline{GrowthOutline::alpha};
  double threshold{0.1};
  double smoothness{3.0};
  double ring_influence{1.0};
  double ring_count{10.0};
  double ring_width{20.0};
  double ring_softness{0.5};
  double edge_inset{};
  // Each ring runs at its own speed, at most full Speed, repeatable by seed.
  double ring_speed_variation{};
  double ring_speed_seed{};
  // Rings become walls: only a collision opens the way into a neighbouring ring. Wall Delay is
  // how long a stranded ring waits before filling anyway, as a share of the distance around
  // the artwork's bounds.
  bool ring_walk{};
  double ring_wall_delay{1.0};
  double gap_speed{};  // Outside the artwork: 0 walls it off, higher lets the front cross gaps.
  double bridge_thickness{5.0};
  double seed_radius{10.0};
  double resolution{1.0};  // Solve texels per document unit.
  double solve_frame{};    // The frame whose artwork the map is solved from.
  bool resolve_every_frame{};
  friend bool operator==(const GrowthFieldSettings&, const GrowthFieldSettings&) = default;
};

[[nodiscard]] inline bool valid_growth_field(const GrowthFieldSettings& value) noexcept {
#define VECTO_GROWTH_VALID_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_GROWTH_VALID_CHOICE(S, M, LABEL, TYPE) if (growth_name(value.M).empty()) return false;
#define VECTO_GROWTH_VALID_BOOL(S, M, LABEL)
  VECTO_GROWTH_FIELD_PROPERTIES(VECTO_GROWTH_VALID_NUMBER, VECTO_GROWTH_VALID_CHOICE, VECTO_GROWTH_VALID_BOOL)
#undef VECTO_GROWTH_VALID_NUMBER
#undef VECTO_GROWTH_VALID_CHOICE
#undef VECTO_GROWTH_VALID_BOOL
  return true;
}

// Reference lists (structural, not animatable), with the Object Field list actions
// (add, clear and per-entry "<uuid>.source" / "<uuid>.remove").
inline constexpr std::string_view kFieldGrowthSourcesPrefix = "field.growth_sources.";
inline constexpr std::string_view kFieldGrowthSeedsPrefix = "field.growth_seeds.";
inline constexpr std::string_view kFieldGrowthBridgesPrefix = "field.growth_bridges.";

// True for settings that reshape the arrival map. They need Re-solve Every Frame to
// animate, because a static map cannot follow them over time.
[[nodiscard]] constexpr bool growth_solve_property(std::string_view property) noexcept {
  constexpr std::string_view prefix = "field.growth.";
  if (!property.starts_with(prefix)) return false;
  const auto suffix = property.substr(prefix.size());
  return suffix != "speed" && suffix != "delay" && suffix != "output" && suffix != "trail_length" &&
      suffix != "softness" && suffix != "push" && suffix != "direction_smoothing" &&
      suffix != "resolve_every_frame";
}

}  // namespace vecto::core

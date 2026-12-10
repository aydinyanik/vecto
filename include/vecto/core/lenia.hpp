#pragma once

#include "vecto/core/material.hpp"
#include "vecto/core/simulation_flow.hpp"
#include "vecto/core/reaction_diffusion.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

// Lenia: a continuous cellular automaton. Each cell holds one state A in [0, 1]. Each step
// the potential U is A convolved with a ring kernel of radius 24 cells, the growth
// G = 2 exp(-(U - mu)^2 / (2 sigma^2)) - 1 is added at dt = 1 / Time Resolution, and the
// result is clamped. Scale sets the cell size (the kernel radius in owner-local units),
// so creatures are identical at every zoom, quality tier and export scale.
// Live/Timeline, Freeze and When Frozen share Reaction Diffusion's types and session.

// Shape starts from the artwork's coverage; Soup from noise inside it; the tone modes from
// an image's dark or light areas inside its alpha. Creatures scatters creature-sized blobs
// inside the artwork (one per lattice cell of kLeniaCreatureSpacing kernel radii, kept with
// probability Seed Density); each becomes whatever creature the rule supports, or dies.
enum class LeniaSeed { shape, soup, dark_tones, light_tones, creatures };

inline constexpr std::array<std::string_view, 5> kLeniaSeedNames{
    "shape", "soup", "dark_tones", "light_tones", "creatures"};
inline constexpr std::array<std::string_view, 5> kLeniaSeedLabels{
    "Shape", "Soup", "Dark Tones", "Light Tones", "Creatures"};

// The value shown through the Color Map.
enum class LeniaDisplay { state, potential, growth };

inline constexpr std::array<std::string_view, 3> kLeniaDisplayNames{"state", "potential", "growth"};
inline constexpr std::array<std::string_view, 3> kLeniaDisplayLabels{"State", "Potential", "Growth"};

// From Value: empty cells are transparent, so creatures composite over the artwork.
// Opaque: the whole FX region takes the ramp, starting at its first color.
enum class LeniaAlpha { from_value, opaque };

inline constexpr std::array<std::string_view, 2> kLeniaAlphaNames{"from_value", "opaque"};
inline constexpr std::array<std::string_view, 2> kLeniaAlphaLabels{"From Value", "Opaque"};

template <class T, std::size_t N>
[[nodiscard]] constexpr std::string_view lenia_enum_name(T value, const std::array<std::string_view, N>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : std::string_view{};
}

template <class T, std::size_t N>
[[nodiscard]] constexpr std::optional<T> parse_lenia_enum(std::string_view text,
    const std::array<std::string_view, N>& names) noexcept {
  for (std::size_t index = 0; index < names.size(); ++index) {
    if (text == names[index]) return static_cast<T>(index);
  }
  return std::nullopt;
}

[[nodiscard]] constexpr std::string_view lenia_seed_name(LeniaSeed value) noexcept {
  return lenia_enum_name(value, kLeniaSeedNames);
}
[[nodiscard]] constexpr std::optional<LeniaSeed> parse_lenia_seed(std::string_view text) noexcept {
  return parse_lenia_enum<LeniaSeed>(text, kLeniaSeedNames);
}
[[nodiscard]] constexpr std::string_view lenia_display_name(LeniaDisplay value) noexcept {
  return lenia_enum_name(value, kLeniaDisplayNames);
}
[[nodiscard]] constexpr std::optional<LeniaDisplay> parse_lenia_display(std::string_view text) noexcept {
  return parse_lenia_enum<LeniaDisplay>(text, kLeniaDisplayNames);
}
[[nodiscard]] constexpr std::string_view lenia_alpha_name(LeniaAlpha value) noexcept {
  return lenia_enum_name(value, kLeniaAlphaNames);
}
[[nodiscard]] constexpr std::optional<LeniaAlpha> parse_lenia_alpha(std::string_view text) noexcept {
  return parse_lenia_enum<LeniaAlpha>(text, kLeniaAlphaNames);
}

inline constexpr int kLeniaMaximumRings = 3;
// Crowding: the local fill below this mean state is free; Crowding Radius in kernel radii.
inline constexpr double kLeniaCrowdingFloor = 0.02;
inline constexpr double kLeniaMinimumCrowdingRadius = 1;
inline constexpr double kLeniaMaximumCrowdingRadius = 6;

struct LeniaSettings final {
  ReactionDiffusionMode mode{ReactionDiffusionMode::timeline};
  double evolution{0};          // simulation steps at the playback-range start (Timeline)
  double speed{60};             // simulation steps per second
  double spread{250};           // Live: how far growth may reach beyond the source, owner-local units
  double scale{40};             // creature (kernel) radius in owner-local units
  // A glider rule from our own search (2026-11-12): blobs that survive become gliders, and
  // gliders that meet merge or die instead of filling the region.
  double growth_center{0.1258};  // mu
  double growth_width{0.0124};   // sigma
  double time_resolution{10};    // steps per unit of Lenia time; dt = 1 / T
  int rings{1};
  double ring_1{1};
  double ring_2{1};
  double ring_3{1};
  LeniaSeed seed{LeniaSeed::creatures};
  double seed_density{0.5};
  int seed_variation{0};
  bool keep_source{};
  // Creatures leaving one side of the artwork's bounds re-enter on the opposite side.
  bool wrap_edges{true};
  double habitat{1};
  double kill{0};
  double inject{0};
  // Positive growth is scaled by 1 - Crowding x (local fill - kLeniaCrowdingFloor), the local
  // fill being the mean state within Crowding Radius kernel radii; decay is unchanged. Lone
  // creatures barely notice; packed colonies thin out into separate creatures, not a grid.
  double crowding{0};
  double crowding_radius{3};
  SimulationFlowShape flow_shape{SimulationFlowShape::directional};
  double flow_strength{0};      // owner-local units per second
  double flow_angle{0};         // degrees
  LeniaDisplay display{LeniaDisplay::state};
  double range_start{0};
  double range_end{1};
  double gamma{1};
  LeniaAlpha alpha{LeniaAlpha::from_value};
  bool source_colors{};
  ReactionDiffusionFrozenPlayback frozen_playback{ReactionDiffusionFrozenPlayback::still};
  // A frozen Live capture: chemical 0 is A, chemical 1 the last potential U.
  std::shared_ptr<const ReactionDiffusionFrozen> frozen;
  friend bool operator==(const LeniaSettings&, const LeniaSettings&) = default;
};

struct LeniaPatch final {
  std::optional<ReactionDiffusionMode> mode;
  std::optional<double> evolution, speed, spread, scale, growth_center, growth_width, time_resolution;
  std::optional<int> rings;
  std::optional<double> ring_1, ring_2, ring_3;
  std::optional<LeniaSeed> seed;
  std::optional<double> seed_density;
  std::optional<int> seed_variation;
  std::optional<bool> keep_source;
  std::optional<bool> wrap_edges;
  std::optional<double> habitat, kill, inject, crowding, crowding_radius;
  std::optional<SimulationFlowShape> flow_shape;
  std::optional<double> flow_strength, flow_angle;
  std::optional<LeniaDisplay> display;
  std::optional<double> range_start, range_end, gamma;
  std::optional<LeniaAlpha> alpha;
  std::optional<bool> source_colors;
  std::optional<ReactionDiffusionFrozenPlayback> frozen_playback;
  // A value of nullptr unfreezes.
  std::optional<std::shared_ptr<const ReactionDiffusionFrozen>> frozen;
  friend bool operator==(const LeniaPatch&, const LeniaPatch&) = default;
};

// The real-valued properties: animated linearly and Field targets.
struct LeniaParameter final {
  std::string_view property, label;
  double LeniaSettings::* member;
  std::optional<double> LeniaPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  int decimals;
};

inline constexpr std::array<LeniaParameter, 21> kLeniaParameters{{
    {"lenia.growth_center", "Growth Center", &LeniaSettings::growth_center, &LeniaPatch::growth_center,
        0, 1, 0, 1, 0.001, 4},
    {"lenia.growth_width", "Growth Width", &LeniaSettings::growth_width, &LeniaPatch::growth_width,
        0.001, 0.5, 0.001, 1, 0.0005, 4},
    {"lenia.time_resolution", "Time Resolution", &LeniaSettings::time_resolution, &LeniaPatch::time_resolution,
        1, 100, 1, 1, 0.5, 1},
    {"lenia.ring_1", "Ring 1 Height", &LeniaSettings::ring_1, &LeniaPatch::ring_1, 0, 1, 0, 100, 1, 1},
    {"lenia.ring_2", "Ring 2 Height", &LeniaSettings::ring_2, &LeniaPatch::ring_2, 0, 1, 0, 100, 1, 1},
    {"lenia.ring_3", "Ring 3 Height", &LeniaSettings::ring_3, &LeniaPatch::ring_3, 0, 1, 0, 100, 1, 1},
    {"lenia.scale", "Scale", &LeniaSettings::scale, &LeniaPatch::scale, 1, 1000, 1, 1, 0.5, 2},
    {"lenia.speed", "Speed", &LeniaSettings::speed, &LeniaPatch::speed, 0, 2000, 0, 1, 1, 1},
    {"lenia.spread", "Spread", &LeniaSettings::spread, &LeniaPatch::spread, 0, 5000, 0, 1, 1, 1},
    {"lenia.evolution", "Evolution", &LeniaSettings::evolution, &LeniaPatch::evolution, 0, 1000000, 0, 1, 10, 1},
    {"lenia.seed_density", "Seed Density", &LeniaSettings::seed_density, &LeniaPatch::seed_density,
        0, 1, 0, 100, 1, 1},
    {"lenia.habitat", "Habitat", &LeniaSettings::habitat, &LeniaPatch::habitat, 0, 1, 1, 100, 1, 1},
    {"lenia.kill", "Kill", &LeniaSettings::kill, &LeniaPatch::kill, 0, 1, 0, 100, 1, 1},
    {"lenia.inject", "Inject", &LeniaSettings::inject, &LeniaPatch::inject, 0, 1, 0, 100, 1, 1},
    {"lenia.flow_strength", "Flow Strength", &LeniaSettings::flow_strength, &LeniaPatch::flow_strength,
        -1000, 1000, 0, 1, 1, 1},
    {"lenia.flow_angle", "Flow Angle", &LeniaSettings::flow_angle, &LeniaPatch::flow_angle,
        -3600, 3600, 0, 1, 1, 1},
    {"lenia.range_start", "Range Start", &LeniaSettings::range_start, &LeniaPatch::range_start,
        0, 1, 0, 100, 1, 1},
    {"lenia.range_end", "Range End", &LeniaSettings::range_end, &LeniaPatch::range_end, 0, 1, 1, 100, 1, 1},
    {"lenia.gamma", "Gamma", &LeniaSettings::gamma, &LeniaPatch::gamma, 0.1, 10, 1, 1, 0.01, 2},
    {"lenia.crowding", "Crowding", &LeniaSettings::crowding, &LeniaPatch::crowding, 0, 100, 0, 1, 0.5, 1},
    {"lenia.crowding_radius", "Crowding Radius", &LeniaSettings::crowding_radius, &LeniaPatch::crowding_radius,
        kLeniaMinimumCrowdingRadius, kLeniaMaximumCrowdingRadius, kLeniaMinimumCrowdingRadius, 1, 0.1, 1},
}};

// The stepped integer properties (animated with Step keys; also Field targets).
struct LeniaIntegerParameter final {
  std::string_view property, label;
  int LeniaSettings::* member;
  std::optional<int> LeniaPatch::* patch;
  int minimum, maximum;
};

inline constexpr std::array<LeniaIntegerParameter, 2> kLeniaIntegerParameters{{
    {"lenia.rings", "Rings", &LeniaSettings::rings, &LeniaPatch::rings, 1, kLeniaMaximumRings},
    {"lenia.seed_variation", "Seed Variation", &LeniaSettings::seed_variation, &LeniaPatch::seed_variation,
        0, 99999},
}};

// Kernel radius in cells. Scale maps it to owner-local units.
inline constexpr int kLeniaKernelRadius = 24;
// Scale Field: a cell may shrink its creatures to this fraction of Scale, never grow them.
inline constexpr double kLeniaMinimumScaleRatio = 0.25;

[[nodiscard]] double lenia_cells_per_unit(double scale) noexcept;

// The kernel shell at normalised radius `r` in [0, 1): ring heights over 1-3 concentric
// bands, each with the bump exp(4 - 1 / (x (1 - x))) across its band. Unnormalised.
[[nodiscard]] double lenia_kernel_shell(double r, int rings, const std::array<double, 3>& heights) noexcept;
[[nodiscard]] double lenia_growth(double potential, double center, double width) noexcept;

// Sum of each ring's bump over the taps of a kernel shrunk to `ratio` of the full radius,
// so a weighted sum with the ring heights normalises the kernel. The GPU uses a table.
[[nodiscard]] std::array<double, 3> lenia_ring_sums(int rings, double ratio) noexcept;
inline constexpr int kLeniaNormalisationSamples = 64;

// CPU reference (float32): the oracle for tests and preset thumbnails. Cells outside the
// grid are empty unless `wrap` makes it a torus. Field terms are uniform here.
struct LeniaRule final {
  double growth_center{0.14};
  double growth_width{0.013};
  double time_resolution{10};
  int rings{1};
  std::array<double, 3> heights{1, 1, 1};
  double habitat{1};
  double kill{0};
  double inject{0};
};

struct LeniaGrid final {
  int width{}, height{};
  std::vector<float> state;      // A per cell, row-major
  std::vector<float> potential;  // U from the last step
};

void step_lenia_reference(LeniaGrid&, const LeniaRule&, bool wrap, int steps = 1);
[[nodiscard]] double lenia_mass(const LeniaGrid&) noexcept;

// Seed noise shared with the GPU: smooth value noise on the owner-local cell lattice,
// 0..1, with a variation seed. Soup sets A to this noise where it passes Seed Density.
[[nodiscard]] float lenia_seed_noise(int x, int y, int variation) noexcept;
[[nodiscard]] float lenia_seed_value(LeniaSeed seed, float weight, float density, int x, int y, int variation) noexcept;

// Shared flow geometry: the per-step displacement in cells for Flow Strength in units per
// second at `speed` steps per second.
[[nodiscard]] double lenia_flow_cells_per_step(double strength, double speed, double cells_per_unit) noexcept;

// Color Map presets for the FX color ramp. Artwork colors, independent of the interface.
struct LeniaColorMapStop final {
  double offset;
  std::uint8_t r, g, b;
};
struct LeniaColorMap final {
  std::string_view name, label;
  std::span<const LeniaColorMapStop> stops;
};
[[nodiscard]] std::span<const LeniaColorMap> lenia_color_maps() noexcept;
[[nodiscard]] const LeniaColorMap* find_lenia_color_map(std::string_view name) noexcept;
[[nodiscard]] std::vector<GradientStop> lenia_color_map_stops(const LeniaColorMap&);
// The default ramp: the Lenia map (navy, blue, cyan, green, yellow, red).
[[nodiscard]] std::vector<GradientStop> default_lenia_stops();

// Fastest measured spread (gliders and filling fronts) in cells per step; the bounds use it.
inline constexpr double kLeniaFrontSpeed = 1.3;
// Seed noise period in cells: about a third of the kernel radius, blobs a creature can grow from.
inline constexpr double kLeniaSeedPeriod = kLeniaKernelRadius / 3.25;
// Creatures seed: lattice spacing in kernel radii, and the blob's half axes in kernel radii.
inline constexpr double kLeniaCreatureSpacing = 4;
inline constexpr double kLeniaCreatureLength = 0.7;
inline constexpr double kLeniaCreatureWidth = 0.56;
// Conservative outward reach in owner-local units after `steps`: growth plus Flow drift.
[[nodiscard]] double lenia_reach(double steps, double scale, double flow_strength, double speed) noexcept;

void apply_lenia_patch(LeniaSettings&, const LeniaPatch&);
[[nodiscard]] bool valid_lenia(const LeniaSettings&) noexcept;

} // namespace vecto::core

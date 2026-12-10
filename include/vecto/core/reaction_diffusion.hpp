#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Gray-Scott reaction-diffusion. Chemical A is food, chemical B consumes it
// (A + 2B -> 3B). Feed replenishes A and washes both out; Kill removes B.
// The simulation runs on a grid fixed in owner-local units, so the pattern is
// identical at every zoom level, quality tier and export scale.

// What starts the reaction. Shape seeds from coverage and may grow outside it;
// the tone modes seed from an image's dark or light areas and stay inside its alpha.
enum class ReactionDiffusionSeed { shape, dark_tones, light_tones };

inline constexpr std::array<std::string_view, 3> kReactionDiffusionSeedNames{
    "shape", "dark_tones", "light_tones"};
inline constexpr std::array<std::string_view, 3> kReactionDiffusionSeedLabels{
    "Shape", "Dark Tones", "Light Tones"};

[[nodiscard]] constexpr std::string_view reaction_diffusion_seed_name(ReactionDiffusionSeed value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kReactionDiffusionSeedNames.size() ? kReactionDiffusionSeedNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<ReactionDiffusionSeed> parse_reaction_diffusion_seed(
    std::string_view text) noexcept {
  for (std::size_t index = 0; index < kReactionDiffusionSeedNames.size(); ++index) {
    if (text == kReactionDiffusionSeedNames[index]) return static_cast<ReactionDiffusionSeed>(index);
  }
  return std::nullopt;
}

// Live grows continuously on the canvas in real time and morphs when edited;
// Timeline grows deterministically with the keyed Evolution.
enum class ReactionDiffusionMode { live, timeline };

inline constexpr std::array<std::string_view, 2> kReactionDiffusionModeNames{"live", "timeline"};
inline constexpr std::array<std::string_view, 2> kReactionDiffusionModeLabels{"Live", "Timeline"};

[[nodiscard]] constexpr std::string_view reaction_diffusion_mode_name(ReactionDiffusionMode value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kReactionDiffusionModeNames.size() ? kReactionDiffusionModeNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<ReactionDiffusionMode> parse_reaction_diffusion_mode(
    std::string_view text) noexcept {
  for (std::size_t index = 0; index < kReactionDiffusionModeNames.size(); ++index) {
    if (text == kReactionDiffusionModeNames[index]) return static_cast<ReactionDiffusionMode>(index);
  }
  return std::nullopt;
}

// A frozen Live state: Still shows it unchanged; Resume keeps growing from it on the canvas.
enum class ReactionDiffusionFrozenPlayback { still, resume };

inline constexpr std::array<std::string_view, 2> kReactionDiffusionFrozenNames{"still", "resume"};
inline constexpr std::array<std::string_view, 2> kReactionDiffusionFrozenLabels{"Still", "Resume"};

[[nodiscard]] constexpr std::string_view reaction_diffusion_frozen_name(
    ReactionDiffusionFrozenPlayback value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kReactionDiffusionFrozenNames.size() ? kReactionDiffusionFrozenNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<ReactionDiffusionFrozenPlayback> parse_reaction_diffusion_frozen(
    std::string_view text) noexcept {
  for (std::size_t index = 0; index < kReactionDiffusionFrozenNames.size(); ++index) {
    if (text == kReactionDiffusionFrozenNames[index]) return static_cast<ReactionDiffusionFrozenPlayback>(index);
  }
  return std::nullopt;
}

// A captured Live simulation, cropped to its active cells. Grid cell (0, 0) sits at
// owner-local (x, y); `scale` is cells per owner-local unit. Chemicals are A then B
// per cell in 16-bit fixed point; pigment is straight RGBA8 (alpha 0 where unset).
struct ReactionDiffusionFrozen final {
  int width{}, height{};
  double x{}, y{}, scale{1};
  double steps{};
  std::vector<std::uint16_t> chemicals;
  std::vector<std::uint8_t> pigment;
  friend bool operator==(const ReactionDiffusionFrozen&, const ReactionDiffusionFrozen&) = default;
};

[[nodiscard]] bool valid_reaction_diffusion_frozen(const ReactionDiffusionFrozen&) noexcept;
// Compact text for the document (zstd + base64 inside the scene) and back.
[[nodiscard]] std::string encode_reaction_diffusion_frozen(const ReactionDiffusionFrozen&);
[[nodiscard]] std::shared_ptr<const ReactionDiffusionFrozen> decode_reaction_diffusion_frozen(
    int width, int height, double x, double y, double scale, double steps, std::string_view data);

struct ReactionDiffusionSettings final {
  ReactionDiffusionMode mode{ReactionDiffusionMode::timeline};
  double evolution{5000};  // simulation steps at the playback-range start (Timeline)
  double speed{1200};      // simulation steps per second (Live; Timeline adds them to Evolution)
  double spread{250};      // how far Live growth may reach beyond the source, in owner-local units
  double scale{16};        // pattern period in owner-local units
  double mix{0};           // 0 = Pattern A, 1 = Pattern B, blended along the pattern map
  double feed{0.0545};
  double kill{0.062};
  double feed_b{0.0367};
  double kill_b{0.0649};
  ReactionDiffusionSeed seed{ReactionDiffusionSeed::shape};
  bool keep_source{};
  ReactionDiffusionFrozenPlayback frozen_playback{ReactionDiffusionFrozenPlayback::still};
  // Shared and immutable: undo snapshots and copies share one capture.
  std::shared_ptr<const ReactionDiffusionFrozen> frozen;
  friend bool operator==(const ReactionDiffusionSettings&, const ReactionDiffusionSettings&) = default;
};

struct ReactionDiffusionPatch final {
  std::optional<ReactionDiffusionMode> mode;
  std::optional<double> evolution;
  std::optional<double> speed;
  std::optional<double> spread;
  std::optional<double> scale;
  std::optional<double> mix;
  std::optional<double> feed;
  std::optional<double> kill;
  std::optional<double> feed_b;
  std::optional<double> kill_b;
  std::optional<ReactionDiffusionSeed> seed;
  std::optional<bool> keep_source;
  std::optional<ReactionDiffusionFrozenPlayback> frozen_playback;
  // A value of nullptr unfreezes.
  std::optional<std::shared_ptr<const ReactionDiffusionFrozen>> frozen;
  friend bool operator==(const ReactionDiffusionPatch&, const ReactionDiffusionPatch&) = default;
};

struct ReactionDiffusionParameter final {
  std::string_view property, label;
  double ReactionDiffusionSettings::* member;
  std::optional<double> ReactionDiffusionPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  int decimals;
};

inline constexpr std::array<ReactionDiffusionParameter, 9> kReactionDiffusionParameters{{
    {"reaction_diffusion.evolution", "Evolution", &ReactionDiffusionSettings::evolution,
        &ReactionDiffusionPatch::evolution, 0, 1000000, 0, 1, 10, 1},
    {"reaction_diffusion.scale", "Scale", &ReactionDiffusionSettings::scale,
        &ReactionDiffusionPatch::scale, 1, 1000, 1, 1, 0.5, 2},
    {"reaction_diffusion.mix", "Pattern Mix", &ReactionDiffusionSettings::mix,
        &ReactionDiffusionPatch::mix, 0, 1, 0, 100, 1, 1},
    {"reaction_diffusion.feed", "Feed", &ReactionDiffusionSettings::feed,
        &ReactionDiffusionPatch::feed, 0, 0.12, 0, 1, 0.0001, 5},
    {"reaction_diffusion.kill", "Kill", &ReactionDiffusionSettings::kill,
        &ReactionDiffusionPatch::kill, 0, 0.08, 0, 1, 0.0001, 5},
    {"reaction_diffusion.feed_b", "Feed B", &ReactionDiffusionSettings::feed_b,
        &ReactionDiffusionPatch::feed_b, 0, 0.12, 0, 1, 0.0001, 5},
    {"reaction_diffusion.kill_b", "Kill B", &ReactionDiffusionSettings::kill_b,
        &ReactionDiffusionPatch::kill_b, 0, 0.08, 0, 1, 0.0001, 5},
    {"reaction_diffusion.speed", "Speed", &ReactionDiffusionSettings::speed,
        &ReactionDiffusionPatch::speed, 0, 20000, 0, 1, 10, 1},
    {"reaction_diffusion.spread", "Spread", &ReactionDiffusionSettings::spread,
        &ReactionDiffusionPatch::spread, 0, 5000, 0, 1, 1, 1},
}};

// Simulation constants shared by the GPU renderer, the bounds and the CPU preview.
inline constexpr double kReactionDiffusionDiffusionA = 1.0;
inline constexpr double kReactionDiffusionDiffusionB = 0.5;
// Grid cells per pattern period (Scale). Smaller loses the round contour shape.
inline constexpr double kReactionDiffusionCellsPerPeriod = 12.0;
// Fastest measured front (wave region) in cells per step; the bounds use it.
inline constexpr double kReactionDiffusionFrontSpeed = 0.12;
// Concentration of B drawn as the pattern edge.
inline constexpr double kReactionDiffusionInkLevel = 0.2;
// Seeded state: A = 1 - 0.5 c; B = c times nuclei of 0.08-0.45 from value noise at
// half the pattern period, fixed to the owner-local cell lattice.

// The pattern map. The living patterns occupy a thin band along the curve
// k = sqrt(f) / 2 - f. Map y selects Feed linearly; map x spans that band at
// each Feed (measured edges), so every point of the unit square is a pattern.
// Points outside the unit square extrapolate and round-trip exactly.
struct ReactionDiffusionRates final {
  double feed{}, kill{};
  friend bool operator==(const ReactionDiffusionRates&, const ReactionDiffusionRates&) = default;
};
struct ReactionDiffusionMapPoint final {
  double x{}, y{};
  friend bool operator==(const ReactionDiffusionMapPoint&, const ReactionDiffusionMapPoint&) = default;
};
inline constexpr double kReactionDiffusionMapFeedMinimum = 0.017;
inline constexpr double kReactionDiffusionMapFeedMaximum = 0.072;
inline constexpr std::size_t kReactionDiffusionBandKnots = 11;
inline constexpr std::array<double, kReactionDiffusionBandKnots> kReactionDiffusionBandFeed{
    0.017, 0.022, 0.028, 0.034, 0.040, 0.046, 0.052, 0.058, 0.064, 0.070, 0.072};
// Band edges as offsets from the curve: left floods into holes, right thins into spots.
inline constexpr std::array<double, kReactionDiffusionBandKnots> kReactionDiffusionBandLeft{
    -0.0045, -0.0035, -0.0025, -0.0018, -0.0018, -0.0018, -0.0018, -0.0017, -0.0015, -0.0018, -0.0019};
inline constexpr std::array<double, kReactionDiffusionBandKnots> kReactionDiffusionBandRight{
    0.0090, 0.0088, 0.0078, 0.0068, 0.0060, 0.0058, 0.0048, 0.0028, 0.0010, -0.0012, -0.0017};

[[nodiscard]] ReactionDiffusionRates reaction_diffusion_rates(ReactionDiffusionMapPoint) noexcept;
[[nodiscard]] ReactionDiffusionMapPoint reaction_diffusion_map_point(ReactionDiffusionRates) noexcept;
// Pattern A and B blended along the map, so every in-between value is a pattern.
[[nodiscard]] ReactionDiffusionRates reaction_diffusion_mixed_rates(
    ReactionDiffusionRates a, ReactionDiffusionRates b, double mix) noexcept;

// Owner-local grid cell size for a pattern period.
[[nodiscard]] double reaction_diffusion_cell(double scale) noexcept;
// Conservative outward reach in owner-local units after `steps` at the largest Scale.
[[nodiscard]] double reaction_diffusion_reach(double steps, double scale) noexcept;

// CPU reference of the map for the inspector: one `cells` square simulation whose
// Feed and Kill follow the map at every cell, so patterns flow into each other,
// grown from a lattice of seed blocks for `steps`, as 8-bit ink coverage (row-major).
// Map y = 1 is the first row.
[[nodiscard]] std::vector<std::uint8_t> reaction_diffusion_map_preview(int cells, int steps);

void apply_reaction_diffusion_patch(ReactionDiffusionSettings&, const ReactionDiffusionPatch&);
[[nodiscard]] bool valid_reaction_diffusion(const ReactionDiffusionSettings&) noexcept;

} // namespace vecto::core

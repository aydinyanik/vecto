#pragma once

#include "vecto/core/rain_drops.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::geometry {
// The parameters a Field can vary per drop, as simulation floats.
struct RainDropParameters final {
#define VECTO_RAIN_PARAMETER(MEMBER, ...) float MEMBER{};
  VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_PARAMETER)
#undef VECTO_RAIN_PARAMETER
};
[[nodiscard]] RainDropParameters rain_drop_parameters(const core::RainDropsSettings&) noexcept;

// Values only drawing reads: they never touch motion, so editing one keeps the
// same rain and needs no replay.
[[nodiscard]] constexpr bool rain_drop_is_look(std::string_view id) noexcept {
  return id == "rain_drops.height" || id == "rain_drops.flatten" || id == "rain_drops.roundness" ||
      id == "rain_drops.neck" || id == "rain_drops.irregularity" || id == "rain_drops.condensation_size" || id == "rain_drops.fog_blur";
}

// Rewrites the Field-driven members for one drop at an owner-local position.
struct RainDropsFieldSampler final {
  std::function<void(float x, float y, std::uint32_t drop, RainDropParameters&)> sample;
  // Rain Amount and Mist need a density estimate before candidates are placed.
  bool drives_amount{};
  bool drives_mist{};
};

struct RainDropsDomain final {
  double x{}, y{}, width{}, height{};
  friend bool operator==(const RainDropsDomain&, const RainDropsDomain&) = default;
};

// One round body of water. Drops have no heading: what looks like a stretched
// sliding drop is this body fused with the trail water it has just laid.
// A merge or landing makes it ring along a fixed axis (wobble_x/y, amount `wobble`).
// A trail body has its distance to the next one in `spacing`, which sets how much it
// weighs in the field: a chain of them adds up to one smooth ridge of this radius.
struct RainDropInstance final {
  float x, y;
  float radius;
  float height;
  float neck;
  float roundness;
  float irregularity;
  float wobble;
  float wobble_x, wobble_y;
  float spacing;
};

// What rain has done to the glass, one RGBA8 texel per cell:
//   r = condensation grown back (0 just wiped, 1 full)
//   g = film thickness, b = film age as a share of its Film Fade, a = 255
struct RainDropsGlass final {
  std::shared_ptr<const std::vector<std::uint8_t>> pixels;
  int columns{}, rows{};
  float cell{1};
};

struct RainDropsFrame final {
  std::vector<RainDropInstance> drops;
  // The water running drops have left behind. It belongs to the glass, not the drop:
  // it stays when the drop stops, merges or leaves, and pinches into islands with age.
  std::vector<RainDropInstance> trail;
  RainDropsGlass glass;
  RainDropsDomain domain;
  // A Field varies Merge Neck or Roundness, so they need their own accumulation.
  bool look_varies{};
  std::uint64_t step{};
};

struct RainDropsStatistics final {
  std::size_t alive{}, moving{};
  std::uint64_t merges{}, splits{};
};

// Deterministic water simulation at a fixed 60 steps per second: the same
// domain, seed and inputs always give the same drops. Copying is a checkpoint.
//
// Sliding is a force balance. Gravity and wind pull on a drop's volume while
// its contact line pins it (r^2 against r^3), so small drops sit still and big
// ones run, and drag falls steeply with size, so heavy drops run far faster and
// split in two. Pinning varies over a fixed surface pattern: drops stall, break
// away and steer around it, which together with each drop's own drift bends every
// path. Neighbors within Attraction Range pull toward each other and release
// each other's pinning; on contact the smaller drop drains into the larger one.
//
// The glass remembers where water has been in a coarse grid. A running drop wipes
// the condensation there and takes its water, and leaves a film that stays while
// the fog slowly grows back. Drops look ahead on this grid, steer into wet tracks
// and run faster along them, so paths join instead of crossing.
//
// A running drop also lays a raised trail, and the water in it comes out of the drop,
// so a drop thins as it runs until it stalls. Taking on another drop or running over
// someone else's trail gives water back, so it swells and runs on.
class RainDropsSimulation final {
 public:
  static constexpr int kStepsPerSecond = 60;

  RainDropsSimulation(RainDropsDomain domain, std::uint32_t seed, std::int32_t max_drops);

  // Advances one step with the parameters of that moment.
  void step(const RainDropParameters& base, const RainDropsFieldSampler* fields = nullptr);

  // Drops positioned `blend` (0..1) of the way from the previous step to this one.
  // `look` supplies the drawing-only values (rain_drop_is_look) of drops no Field drives.
  [[nodiscard]] RainDropsFrame frame(double blend, const RainDropParameters& look) const;
  [[nodiscard]] RainDropsFrame frame(double blend) const { return frame(blend, base_); }
  [[nodiscard]] RainDropsStatistics statistics() const noexcept;
  // Speed of every moving drop with its radius, for checking the size law.
  [[nodiscard]] std::vector<std::pair<float, float>> moving_speeds() const;
  [[nodiscard]] std::uint64_t steps() const noexcept { return step_; }

 private:
  enum class DropMode : std::uint8_t { free, resting, moving, draining };
  struct Drop final {
    float x{}, y{}, previous_x{}, previous_y{};
    float velocity_x{}, velocity_y{};
    float radius{};
    float shape{}, shape_velocity{};
    float wobble_x{1}, wobble_y{};
    float drift{};
    float travel{}, next_bead{};
    float stamp_x{}, stamp_y{};
    float trail_step{};
    float still_time{};
    float age{};
    std::int32_t next{-1}, previous{-1}, cell{-1};
    std::int32_t sibling{-1};
    std::int32_t drain_target{-1};
    std::int32_t mover_index{-1};
    float sibling_time{};
    DropMode mode{DropMode::free};
  };
  // Water a running drop has left on the glass. Linked into the drop grid's cells
  // while alive, so a passing drop finds it; a negative cell marks a free slot.
  struct TrailPoint final {
    float x{}, y{};
    float body{};
    float settled{};
    float spacing{};
    float born{}, life{1}, shoulder{1};
    float grain{};
    float water{};
    float height{}, flatten{}, neck{}, roundness{}, irregularity{};
    std::int32_t owner{-1};
    std::int32_t next{-1}, previous{-1}, cell{-1};
  };
  // One cell of the glass's memory of water.
  struct GlassCell final {
    float swept{-1e9F};
    float film{};
    float regrow{1};
    float fade{1};
  };
  struct Random final {
    std::uint64_t state{};
    [[nodiscard]] std::uint32_t next() noexcept;
    [[nodiscard]] float unit() noexcept;
    [[nodiscard]] float range(float low, float high) noexcept;
    [[nodiscard]] float normal() noexcept;
    [[nodiscard]] int poisson(float mean) noexcept;
  };
  struct Neighbors final {
    float nearest_release{1};
    float pull_x{}, pull_y{};
  };

  [[nodiscard]] const RainDropParameters& parameters(std::int32_t slot) const noexcept;
  [[nodiscard]] std::int32_t allocate() noexcept;
  void release(std::int32_t slot) noexcept;
  void link(std::int32_t slot) noexcept;
  void unlink(std::int32_t slot) noexcept;
  void relink(std::int32_t slot) noexcept;
  void set_moving(std::int32_t slot) noexcept;
  void set_resting(std::int32_t slot) noexcept;
  void remove_mover(std::int32_t slot) noexcept;
  [[nodiscard]] std::int32_t spawn(float x, float y, float radius, const RainDropParameters& local, bool moving);

  void spawn_rain();
  void spawn_mist();
  void refresh_density();
  void update_movers();
  void update_mover(std::int32_t slot);
  [[nodiscard]] Neighbors interact(std::int32_t slot);
  void begin_drain(std::int32_t from, std::int32_t into);
  void update_draining();
  void deposit(std::int32_t slot, float distance);
  void lay_trail(std::int32_t slot, float distance);
  void absorb_trails(std::int32_t slot);
  void release_trail_point(std::int32_t index) noexcept;
  void expire_trails() noexcept;
  void maybe_split(std::int32_t slot, float speed);
  // Wipes the glass under a body of water; returns the condensation it took up, in area.
  float wipe_glass(float x, float y, float radius, const RainDropParameters&);
  [[nodiscard]] float wetness(float x, float y) const noexcept;
  void update_shape(Drop&, const RainDropParameters&) noexcept;
  void maintain_resting();

  RainDropsDomain domain_;
  std::int32_t max_drops_;
  std::uint32_t surface_seed_;
  Random random_;
  std::uint64_t step_{};
  double seconds_{};
  RainDropParameters base_{};
  const RainDropsFieldSampler* fields_{};

  std::vector<Drop> drops_;
  std::vector<RainDropParameters> local_;
  std::vector<std::int32_t> free_slots_;
  std::vector<std::int32_t> movers_;
  std::vector<std::int32_t> draining_;
  std::size_t alive_{};
  std::uint64_t merges_{}, splits_{};
  std::int32_t high_water_{};
  std::int32_t maintenance_cursor_{};
  float max_radius_{1};
  float observed_max_radius_{};

  float cell_size_{};
  std::int32_t columns_{}, rows_{};
  std::vector<std::int32_t> cells_;

  std::vector<TrailPoint> trail_;
  std::vector<std::int32_t> free_trail_;
  std::vector<std::int32_t> trail_cells_;
  std::size_t trail_alive_{};
  std::int32_t trail_capacity_{};
  std::size_t trail_cursor_{};
  std::vector<std::int32_t> free_paths_;

  float glass_cell_{};
  std::int32_t glass_columns_{}, glass_rows_{};
  std::vector<GlassCell> glass_;

  float amount_peak_{}, mist_peak_{};
};
} // namespace vecto::geometry

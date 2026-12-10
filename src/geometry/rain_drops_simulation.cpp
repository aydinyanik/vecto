#include "vecto/geometry/rain_drops_simulation.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::geometry {
namespace {
constexpr float kStep = 1.F / float(RainDropsSimulation::kStepsPerSecond);
// Gravity at which Stickiness is defined, so weaker gravity leaves more drops pinned.
constexpr float kReferenceGravity = 900.F;
// A drop with a radius this many px at full Stickiness just balances reference gravity.
constexpr float kLargestCriticalRadius = 24.F;
// Viscous drag per second of a drop this size at 100% Slide Speed; other sizes
// follow Heavy Speed's power law, so heavy drops run far faster than light ones.
constexpr float kDragReferenceRadius = 12.F;
constexpr float kDragAtReference = 3.7F;
constexpr float kAttractionAcceleration = 5200.F;
constexpr float kContactFraction = .9F;
constexpr float kDrainSeconds = .11F;
constexpr float kSiblingSeconds = .7F;
constexpr float kMinimumRadius = .2F;
constexpr float kStillSeconds = .3F;
// A fresh trail is nearly as wide as its drop, and settles over Stretch's time.
constexpr float kShoulder = .85F;
constexpr float kStretchSeconds = .3F;
constexpr float kStretchRadii = 6.F;
constexpr float kLongestShoulder = 1.5F;
// Water a trail takes per px, in r^3 volume per r^2, at 100% Thinning.
constexpr float kTrailWater = .03F;
constexpr float kSmallestTrailSpacing = 1.F;
constexpr std::int32_t kTrailPointsPerDrop = 4;
constexpr std::int32_t kFewestTrailPoints = 16384;
constexpr int kGlassLongestSide = 480;
constexpr float kSmallestGlassCell = 4.F;
// Condensation water a wiped cell gives the drop, in r^3 volume per unit of area.
constexpr float kCondensationWater = .03F;
constexpr float kDegrees = std::numbers::pi_v<float> / 180.F;

[[nodiscard]] inline float saturate(float value) noexcept {
  return std::clamp(value, 0.F, 1.F);
}

[[nodiscard]] inline float mix(float a, float b, float t) noexcept {
  return a + (b - a) * t;
}

[[nodiscard]] inline float cube(float value) noexcept {
  return value * value * value;
}

[[nodiscard]] inline float smooth(float low, float high, float value) noexcept {
  const float t = saturate((value - low) / (high - low));
  return t * t * (3.F - 2.F * t);
}

// Hermite value noise with its gradient, in units of the noise lattice.
struct NoiseSample final {
  float value{}, dx{}, dy{};
};

[[nodiscard]] inline float lattice(std::int32_t x, std::int32_t y, std::uint32_t seed) noexcept {
  auto h = std::uint32_t(x) * 0x27d4eb2dU ^ std::uint32_t(y) * 0x165667b1U ^ seed;
  h ^= h >> 15;
  h *= 0x2c1b3c6dU;
  h ^= h >> 12;
  h *= 0x297a2d39U;
  h ^= h >> 15;
  return float(h & 0xffffffU) / 16777215.F;
}

[[nodiscard]] NoiseSample value_noise(float x, float y, std::uint32_t seed) noexcept {
  const float fx = std::floor(x);
  const float fy = std::floor(y);
  const auto ix = std::int32_t(fx);
  const auto iy = std::int32_t(fy);
  const float tx = x - fx;
  const float ty = y - fy;
  const float sx = tx * tx * (3.F - 2.F * tx);
  const float sy = ty * ty * (3.F - 2.F * ty);
  const float dsx = 6.F * tx * (1.F - tx);
  const float dsy = 6.F * ty * (1.F - ty);
  const float a = lattice(ix, iy, seed);
  const float b = lattice(ix + 1, iy, seed);
  const float c = lattice(ix, iy + 1, seed);
  const float d = lattice(ix + 1, iy + 1, seed);
  const float across = a - b - c + d;
  return {a + (b - a) * sx + (c - a) * sy + across * sx * sy,
          ((b - a) + across * sy) * dsx,
          ((c - a) + across * sx) * dsy};
}

[[nodiscard]] float critical_radius(const RainDropParameters& local) noexcept {
  return std::max(.5F, kLargestCriticalRadius * local.stickiness);
}

// Pinning force per unit of volume at a drop's radius: contact line over volume.
[[nodiscard]] float pinning(const RainDropParameters& local, float radius) noexcept {
  const float ratio = critical_radius(local) / std::max(radius, .1F);
  return kReferenceGravity * ratio * ratio;
}

struct Drive final {
  float x{}, y{};
};

[[nodiscard]] Drive driving_force(const RainDropParameters& local, float radius, float x, float y, double seconds,
                                  std::uint32_t seed) noexcept {
  const float gravity_angle = local.gravity_angle * kDegrees;
  const float wind_angle = local.wind_direction * kDegrees;
  float wind = local.wind_strength;
  if (local.gust > 0.F) {
    const float time = float(seconds) * local.gust_speed;
    const auto gust = value_noise(time + x * .0007F, y * .0007F, seed ^ 0x9e3779b9U);
    wind *= std::max(0.F, 1.F + local.gust * (gust.value * 3.F - 1.5F));
  }
  // Wind pushes on a drop's area and gravity on its volume, so small drops feel more wind.
  const float exposure = std::clamp(std::sqrt(10.F / std::max(radius, .5F)), .45F, 2.F);
  return {local.gravity * std::cos(gravity_angle) + wind * exposure * std::cos(wind_angle),
          local.gravity * std::sin(gravity_angle) + wind * exposure * std::sin(wind_angle)};
}

[[nodiscard]] float rain_radius(float size, float variation, float limit, float gaussian) noexcept {
  const float grown = size * std::exp(variation * .75F * gaussian);
  return std::clamp(grown, .3F, std::max(limit, .3F));
}
} // namespace

RainDropParameters rain_drop_parameters(const core::RainDropsSettings& settings) noexcept {
  RainDropParameters result;
#define VECTO_RAIN_PARAMETER(MEMBER, ...) result.MEMBER = float(settings.MEMBER);
  VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_PARAMETER)
#undef VECTO_RAIN_PARAMETER
  return result;
}

std::uint32_t RainDropsSimulation::Random::next() noexcept {
  const auto old = state;
  state = old * 6364136223846793005ULL + 0xda3e39cb94b95bdbULL;
  const auto shifted = std::uint32_t(((old >> 18U) ^ old) >> 27U);
  const auto rotation = std::uint32_t(old >> 59U);
  return (shifted >> rotation) | (shifted << ((32U - rotation) & 31U));
}

float RainDropsSimulation::Random::unit() noexcept {
  return float(next() >> 8U) / 16777216.F;
}

float RainDropsSimulation::Random::range(float low, float high) noexcept {
  return low + (high - low) * unit();
}

float RainDropsSimulation::Random::normal() noexcept {
  // Sum of uniforms: bounded tails keep drop sizes away from extreme outliers.
  return (unit() + unit() + unit() + unit() - 2.F) * 1.732F;
}

int RainDropsSimulation::Random::poisson(float mean) noexcept {
  if (mean <= 0.F) return 0;
  if (mean > 24.F) return std::max(0, int(std::lround(mean + std::sqrt(mean) * normal())));
  const float limit = std::exp(-mean);
  float product = unit();
  int count = 0;
  while (product > limit) {
    ++count;
    product *= unit();
  }
  return count;
}

RainDropsSimulation::RainDropsSimulation(RainDropsDomain domain, std::uint32_t seed, std::int32_t max_drops)
    : domain_(domain), max_drops_(std::max(max_drops, 1)), surface_seed_(seed * 2654435761U + 12345U) {
  random_.state = (std::uint64_t(seed) << 32U | 0x853c49e6U) * 6364136223846793005ULL + 1ULL;
  cell_size_ = std::max(28.F, float(std::max(domain.width, domain.height)) / 256.F);
  columns_ = std::max(1, int(std::ceil(domain.width / cell_size_)));
  rows_ = std::max(1, int(std::ceil(domain.height / cell_size_)));
  cells_.assign(std::size_t(columns_) * std::size_t(rows_), -1);
  trail_cells_.assign(cells_.size(), -1);
  trail_capacity_ = std::max(max_drops_ * kTrailPointsPerDrop, kFewestTrailPoints);
  glass_cell_ = std::max(kSmallestGlassCell, float(std::max(domain.width, domain.height)) / kGlassLongestSide);
  glass_columns_ = std::max(1, int(std::ceil(domain.width / glass_cell_)));
  glass_rows_ = std::max(1, int(std::ceil(domain.height / glass_cell_)));
  glass_.assign(std::size_t(glass_columns_) * std::size_t(glass_rows_), GlassCell{});
  drops_.resize(std::size_t(max_drops_));
  free_slots_.reserve(std::size_t(max_drops_));
  for (std::int32_t slot = max_drops_ - 1; slot >= 0; --slot) free_slots_.push_back(slot);
}

const RainDropParameters& RainDropsSimulation::parameters(std::int32_t slot) const noexcept {
  return local_.empty() ? base_ : local_[std::size_t(slot)];
}

std::int32_t RainDropsSimulation::allocate() noexcept {
  if (free_slots_.empty()) return -1;
  const auto slot = free_slots_.back();
  free_slots_.pop_back();
  ++alive_;
  high_water_ = std::max(high_water_, slot + 1);
  return slot;
}

void RainDropsSimulation::link(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  const int column = std::clamp(int(std::floor((drop.x - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
  const int row = std::clamp(int(std::floor((drop.y - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
  drop.cell = row * columns_ + column;
  auto& head = cells_[std::size_t(drop.cell)];
  drop.previous = -1;
  drop.next = head;
  if (head >= 0) drops_[std::size_t(head)].previous = slot;
  head = slot;
}

void RainDropsSimulation::unlink(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  if (drop.cell < 0) return;
  if (drop.previous >= 0) {
    drops_[std::size_t(drop.previous)].next = drop.next;
  } else {
    cells_[std::size_t(drop.cell)] = drop.next;
  }
  if (drop.next >= 0) drops_[std::size_t(drop.next)].previous = drop.previous;
  drop.cell = -1;
  drop.next = -1;
  drop.previous = -1;
}

void RainDropsSimulation::relink(std::int32_t slot) noexcept {
  const auto& drop = drops_[std::size_t(slot)];
  const int column = std::clamp(int(std::floor((drop.x - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
  const int row = std::clamp(int(std::floor((drop.y - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
  if (row * columns_ + column == drop.cell) return;
  unlink(slot);
  link(slot);
}

void RainDropsSimulation::remove_mover(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  if (drop.mover_index < 0) return;
  const auto last = movers_.back();
  movers_[std::size_t(drop.mover_index)] = last;
  drops_[std::size_t(last)].mover_index = drop.mover_index;
  movers_.pop_back();
  drop.mover_index = -1;
}

void RainDropsSimulation::set_moving(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  if (drop.mode != DropMode::resting) return;
  drop.mode = DropMode::moving;
  drop.still_time = 0.F;
  drop.mover_index = std::int32_t(movers_.size());
  movers_.push_back(slot);
}

void RainDropsSimulation::set_resting(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  remove_mover(slot);
  drop.mode = DropMode::resting;
  drop.velocity_x = 0.F;
  drop.velocity_y = 0.F;
  drop.previous_x = drop.x;
  drop.previous_y = drop.y;
}

void RainDropsSimulation::release(std::int32_t slot) noexcept {
  auto& drop = drops_[std::size_t(slot)];
  remove_mover(slot);
  unlink(slot);
  drop.mode = DropMode::free;
  drop.radius = 0.F;
  free_slots_.push_back(slot);
  --alive_;
}

std::int32_t RainDropsSimulation::spawn(float x, float y, float radius, const RainDropParameters& local, bool moving) {
  const auto slot = allocate();
  if (slot < 0) return -1;
  auto& drop = drops_[std::size_t(slot)];
  drop = Drop{};
  drop.x = x;
  drop.y = y;
  drop.previous_x = x;
  drop.previous_y = y;
  drop.stamp_x = x;
  drop.stamp_y = y;
  drop.radius = radius;
  drop.drift = random_.range(-1.F, 1.F);
  drop.next_bead = random_.range(.4F, 1.4F);
  drop.mode = DropMode::resting;
  // A landing drop rings: it starts squashed and settles.
  drop.shape = moving ? -.16F : 0.F;
  drop.shape_velocity = moving ? random_.range(0.F, 3.F) : 0.F;
  const float axis = random_.range(0.F, std::numbers::pi_v<float>);
  drop.wobble_x = std::cos(axis);
  drop.wobble_y = std::sin(axis);
  if (!local_.empty()) local_[std::size_t(slot)] = local;
  max_radius_ = std::max(max_radius_, radius);
  link(slot);
  if (moving) set_moving(slot);
  return slot;
}

void RainDropsSimulation::refresh_density() {
  if (!fields_) {
    amount_peak_ = base_.amount;
    mist_peak_ = base_.mist;
    return;
  }
  if (step_ % 30 != 0 && step_ != 0) return;
  amount_peak_ = base_.amount;
  mist_peak_ = base_.mist;
  if (!fields_->drives_amount && !fields_->drives_mist) return;
  constexpr int kGrid = 6;
  for (int row = 0; row < kGrid; ++row) {
    for (int column = 0; column < kGrid; ++column) {
      auto local = base_;
      const float x = float(domain_.x + domain_.width * (column + .5) / kGrid);
      const float y = float(domain_.y + domain_.height * (row + .5) / kGrid);
      fields_->sample(x, y, 0, local);
      amount_peak_ = std::max(amount_peak_, local.amount);
      mist_peak_ = std::max(mist_peak_, local.mist);
    }
  }
}

void RainDropsSimulation::spawn_rain() {
  if (amount_peak_ <= 0.F) return;
  const float megapixels = float(domain_.width * domain_.height) / 1e6F;
  const int candidates = random_.poisson(amount_peak_ * megapixels * kStep);
  for (int index = 0; index < candidates; ++index) {
    const float x = float(domain_.x + domain_.width * random_.unit());
    const float y = float(domain_.y + domain_.height * random_.unit());
    const float gaussian = random_.normal();
    const float accept = random_.unit();
    const float splatter_roll = random_.unit();
    auto local = base_;
    if (fields_) fields_->sample(x, y, std::uint32_t(step_) + std::uint32_t(index), local);
    if (accept * amount_peak_ >= local.amount) continue;
    const float radius = rain_radius(local.drop_size, local.size_variation, local.max_size, gaussian);
    const auto slot = spawn(x, y, radius, local, true);
    if (slot < 0) return;
    if (splatter_roll >= local.splatter * saturate(radius / std::max(local.drop_size, .5F))) continue;
    // A hard impact throws satellites around the landing point.
    const int satellites = 2 + int(random_.unit() * 5.F);
    for (int satellite = 0; satellite < satellites; ++satellite) {
      const float angle = random_.range(0.F, 2.F * std::numbers::pi_v<float>);
      const float distance = radius * random_.range(1.5F, 3.6F);
      const float small = std::max(.3F, radius * random_.range(.07F, .24F));
      const float sx = x + std::cos(angle) * distance;
      const float sy = y + std::sin(angle) * distance;
      if (spawn(sx, sy, small, local, false) < 0) return;
    }
  }
}

void RainDropsSimulation::spawn_mist() {
  if (mist_peak_ <= 0.F) return;
  constexpr float kMistPerMegapixel = 500.F;
  const float megapixels = float(domain_.width * domain_.height) / 1e6F;
  const int candidates = random_.poisson(mist_peak_ * kMistPerMegapixel * megapixels * kStep);
  for (int index = 0; index < candidates; ++index) {
    const float x = float(domain_.x + domain_.width * random_.unit());
    const float y = float(domain_.y + domain_.height * random_.unit());
    const float accept = random_.unit();
    const float size_roll = random_.range(.45F, 1.45F);
    auto local = base_;
    if (fields_) fields_->sample(x, y, std::uint32_t(step_) ^ std::uint32_t(index) << 12U, local);
    if (accept * mist_peak_ >= local.mist) continue;
    const float radius = local.mist_size * size_roll;
    // Landing on water joins it at once instead of making a new body.
    const int column = std::clamp(int(std::floor((x - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
    const int row = std::clamp(int(std::floor((y - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
    std::int32_t joined = -1;
    for (int r = std::max(0, row - 1); r <= std::min(rows_ - 1, row + 1) && joined < 0; ++r) {
      for (int c = std::max(0, column - 1); c <= std::min(columns_ - 1, column + 1) && joined < 0; ++c) {
        for (auto other = cells_[std::size_t(r * columns_ + c)]; other >= 0; other = drops_[std::size_t(other)].next) {
          const auto& drop = drops_[std::size_t(other)];
          if (drop.mode == DropMode::draining) continue;
          const float dx = drop.x - x;
          const float dy = drop.y - y;
          const float contact = (drop.radius + radius) * kContactFraction;
          if (dx * dx + dy * dy < contact * contact) {
            joined = other;
            break;
          }
        }
      }
    }
    if (joined >= 0) {
      auto& drop = drops_[std::size_t(joined)];
      drop.radius = std::cbrt(cube(drop.radius) + cube(radius));
      continue;
    }
    if (spawn(x, y, radius, local, false) < 0) return;
  }
}

RainDropsSimulation::Neighbors RainDropsSimulation::interact(std::int32_t slot) {
  Neighbors result;
  auto& drop = drops_[std::size_t(slot)];
  const auto& local = parameters(slot);
  const float reach = (drop.radius + max_radius_) * local.attraction_range;
  const float origin_x = float(domain_.x);
  const float origin_y = float(domain_.y);
  const int column_from = std::clamp(int(std::floor((drop.x - reach - origin_x) / cell_size_)), 0, columns_ - 1);
  const int column_to = std::clamp(int(std::floor((drop.x + reach - origin_x) / cell_size_)), 0, columns_ - 1);
  const int row_from = std::clamp(int(std::floor((drop.y - reach - origin_y) / cell_size_)), 0, rows_ - 1);
  const int row_to = std::clamp(int(std::floor((drop.y + reach - origin_y) / cell_size_)), 0, rows_ - 1);
  const float own_volume = cube(drop.radius);
  std::int32_t contact_slot = -1;
  for (int row = row_from; row <= row_to; ++row) {
    for (int column = column_from; column <= column_to; ++column) {
      for (auto other = cells_[std::size_t(row * columns_ + column)]; other >= 0;
           other = drops_[std::size_t(other)].next) {
        if (other == slot) continue;
        auto& neighbor = drops_[std::size_t(other)];
        if (neighbor.mode == DropMode::draining) continue;
        // A bead just left behind is not pulled straight back into its parent.
        if ((drop.sibling == other && drop.sibling_time > 0.F) ||
            (neighbor.sibling == slot && neighbor.sibling_time > 0.F)) continue;
        const float dx = neighbor.x - drop.x;
        const float dy = neighbor.y - drop.y;
        const float sum = drop.radius + neighbor.radius;
        const float range = sum * local.attraction_range;
        const float squared = dx * dx + dy * dy;
        if (squared >= range * range) continue;
        const float distance = std::sqrt(squared);
        const float contact = sum * kContactFraction;
        if (distance < contact) {
          contact_slot = other;
          continue;
        }
        const float closeness = saturate(1.F - (distance - contact) / std::max(range - contact, .01F));
        const float strength = closeness * closeness * local.attraction;
        if (strength <= 0.F || distance <= 1e-4F) continue;
        // Capillary pull: the lighter partner does the travelling.
        const float other_volume = cube(neighbor.radius);
        const float share = other_volume / (other_volume + own_volume);
        const float acceleration = kAttractionAcceleration * strength * share;
        result.pull_x += dx / distance * acceleration;
        result.pull_y += dy / distance * acceleration;
        // The meeting water wets the glass between them and frees the contact line.
        result.nearest_release = std::min(result.nearest_release, 1.F - closeness * local.attraction);
        if (neighbor.mode == DropMode::resting && strength > .12F) set_moving(other);
      }
    }
  }
  if (contact_slot >= 0) {
    auto& neighbor = drops_[std::size_t(contact_slot)];
    if (neighbor.radius > drop.radius) {
      begin_drain(slot, contact_slot);
    } else {
      begin_drain(contact_slot, slot);
    }
  }
  return result;
}

void RainDropsSimulation::begin_drain(std::int32_t from, std::int32_t into) {
  auto& source = drops_[std::size_t(from)];
  auto& target = drops_[std::size_t(into)];
  remove_mover(from);
  source.mode = DropMode::draining;
  source.drain_target = into;
  source.still_time = kDrainSeconds;
  draining_.push_back(from);
  ++merges_;
  if (target.mode == DropMode::resting) set_moving(into);
}

void RainDropsSimulation::update_draining() {
  for (std::size_t index = 0; index < draining_.size();) {
    const auto slot = draining_[index];
    auto& source = drops_[std::size_t(slot)];
    bool valid_target = source.drain_target >= 0 &&
        drops_[std::size_t(source.drain_target)].mode != DropMode::free &&
        drops_[std::size_t(source.drain_target)].mode != DropMode::draining;
    if (valid_target) {
      // A reused slot is a different drop, which is too far away to merge with.
      const auto& partner = drops_[std::size_t(source.drain_target)];
      const float limit = (source.radius + partner.radius) * 2.5F + 2.F;
      valid_target = std::hypot(partner.x - source.x, partner.y - source.y) < limit;
    }
    if (!valid_target) {
      // Its partner already went elsewhere; the drop carries on as its own body.
      source.mode = DropMode::resting;
      source.drain_target = -1;
      set_moving(slot);
      draining_[index] = draining_.back();
      draining_.pop_back();
      continue;
    }
    auto& target = drops_[std::size_t(source.drain_target)];
    const auto& local = parameters(source.drain_target);
    const float share = saturate(kStep / std::max(source.still_time, kStep));
    const float source_volume = cube(source.radius);
    const float target_volume = cube(target.radius);
    const float moved = source_volume * share;
    const float total = std::max(source_volume + target_volume, 1e-6F);
    const float weight = source_volume / total;
    const float dx = source.x - target.x;
    const float dy = source.y - target.y;
    // The larger body lurches toward the water it takes on, conserving the center of mass.
    target.x += dx * weight * share;
    target.y += dy * weight * share;
    target.velocity_x += (source.velocity_x - target.velocity_x) * weight * share;
    target.velocity_y += (source.velocity_y - target.velocity_y) * weight * share;
    source.x -= dx * .32F;
    source.y -= dy * .32F;
    target.radius = std::min(std::cbrt(target_volume + moved), std::max(local.max_size, target.radius));
    source.radius = std::cbrt(std::max(source_volume - moved, 0.F));
    source.still_time -= kStep;
    max_radius_ = std::max(max_radius_, target.radius);
    relink(slot);
    relink(source.drain_target);
    if (source.still_time > 1e-4F && source.radius > kMinimumRadius) {
      ++index;
      continue;
    }
    // The merge rings through the larger drop along the line they met on.
    const float length = std::hypot(dx, dy);
    if (length > 1e-3F && std::abs(target.shape) < .05F) {
      target.wobble_x = dx / length;
      target.wobble_y = dy / length;
    }
    target.shape_velocity += local.jiggle * 9.F * std::min(1.F, std::sqrt(weight) * 1.6F);
    release(slot);
    draining_[index] = draining_.back();
    draining_.pop_back();
  }
}

float RainDropsSimulation::wipe_glass(float x, float y, float radius, const RainDropParameters& local) {
  const float now = float(seconds_);
  const float origin_x = float(domain_.x);
  const float origin_y = float(domain_.y);
  const int column_from = std::max(0, int(std::floor((x - radius - origin_x) / glass_cell_)));
  const int column_to = std::min(glass_columns_ - 1, int(std::floor((x + radius - origin_x) / glass_cell_)));
  const int row_from = std::max(0, int(std::floor((y - radius - origin_y) / glass_cell_)));
  const int row_to = std::min(glass_rows_ - 1, int(std::floor((y + radius - origin_y) / glass_cell_)));
  const float reach = radius * radius;
  float taken = 0.F;
  for (int row = row_from; row <= row_to; ++row) {
    for (int column = column_from; column <= column_to; ++column) {
      const float dx = origin_x + (float(column) + .5F) * glass_cell_ - x;
      const float dy = origin_y + (float(row) + .5F) * glass_cell_ - y;
      if (dx * dx + dy * dy > reach) continue;
      auto& cell = glass_[std::size_t(row) * std::size_t(glass_columns_) + std::size_t(column)];
      taken += saturate((now - cell.swept) / std::max(cell.regrow, .01F));
      cell.swept = now;
      cell.film = local.film;
      cell.regrow = local.regrow;
      cell.fade = local.film_fade;
    }
  }
  return taken * glass_cell_ * glass_cell_;
}

float RainDropsSimulation::wetness(float x, float y) const noexcept {
  const int column = int(std::floor((x - float(domain_.x)) / glass_cell_));
  const int row = int(std::floor((y - float(domain_.y)) / glass_cell_));
  if (column < 0 || row < 0 || column >= glass_columns_ || row >= glass_rows_) return 0.F;
  const auto& cell = glass_[std::size_t(row) * std::size_t(glass_columns_) + std::size_t(column)];
  const float age = float(seconds_) - cell.swept;
  if (age < 0.F || age > 1e6F) return 0.F;
  // Tracks stay attractive for as long as they stay wet.
  return 1.F - saturate(age / std::max(cell.fade, 1.F));
}

void RainDropsSimulation::lay_trail(std::int32_t slot, float distance) {
  auto& drop = drops_[std::size_t(slot)];
  const auto& local = parameters(slot);
  const float settled = local.trail_time > 0.F ? drop.radius * local.trail_width : 0.F;
  if (settled <= 0.F && local.stretch <= 0.F) return;
  // Close enough that the bodies add up to one smooth ridge at any Merge Neck.
  const float spacing = std::max(kSmallestTrailSpacing, std::max(settled, drop.radius * .25F) * .45F);
  const float forward_x = (drop.x - drop.previous_x) / distance;
  const float forward_y = (drop.y - drop.previous_y) / distance;
  // Long enough in time for a fast drop to draw out, and in px for a slow one to stay a
  // teardrop: a shoulder much shorter than the drop would read as a head on a thread.
  const float speed = distance / kStep;
  const float shoulder = std::max(local.stretch * kStretchSeconds + .01F,
      std::min(local.stretch * kStretchRadii * drop.radius / std::max(speed, 1.F), kLongestShoulder));
  const float water = settled > 0.F ? local.thinning * kTrailWater * drop.radius * drop.radius * spacing : 0.F;
  float spent = 0.F;
  float along = std::max(spacing - drop.trail_step, 0.F);
  for (; along <= distance; along += spacing) {
    std::int32_t index = -1;
    if (!free_trail_.empty()) {
      index = free_trail_.back();
      free_trail_.pop_back();
    } else if (std::int32_t(trail_.size()) < trail_capacity_) {
      index = std::int32_t(trail_.size());
      trail_.emplace_back();
    } else {
      continue;
    }
    const float x = drop.previous_x + forward_x * along;
    const float y = drop.previous_y + forward_y * along;
    const float width = value_noise(x / 41.F, y / 41.F, surface_seed_ ^ 0x2545f491U).value;
    const float coarse = value_noise(x / 17.F, y / 17.F, surface_seed_ ^ 0x4cf5ad43U).value;
    const float fine = value_noise(x / 6.F, y / 6.F, surface_seed_ ^ 0x71374491U).value;
    auto& point = trail_[std::size_t(index)];
    point = TrailPoint{};
    point.x = x;
    point.y = y;
    point.body = drop.radius;
    // Never an even thread: a trail swells and narrows as the contact line snags.
    point.settled = settled * (.55F + .9F * width);
    point.spacing = spacing;
    point.born = float(seconds_);
    point.shoulder = shoulder;
    point.life = std::max(local.trail_time, shoulder * 4.F);
    point.grain = coarse * .7F + fine * .3F;
    point.water = water;
    point.height = local.height;
    point.flatten = local.flatten;
    point.neck = local.neck;
    point.roundness = local.roundness;
    point.irregularity = local.irregularity;
    point.owner = slot;
    const int column = std::clamp(int(std::floor((x - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
    const int row = std::clamp(int(std::floor((y - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
    point.cell = row * columns_ + column;
    auto& head = trail_cells_[std::size_t(point.cell)];
    point.next = head;
    if (head >= 0) trail_[std::size_t(head)].previous = index;
    head = index;
    ++trail_alive_;
    spent += water;
  }
  drop.trail_step = std::clamp(distance - (along - spacing), 0.F, spacing);
  // The trail's water is water the drop no longer has.
  if (spent > 0.F) drop.radius = std::cbrt(std::max(cube(drop.radius) - spent, 0.F));
}

void RainDropsSimulation::release_trail_point(std::int32_t index) noexcept {
  auto& point = trail_[std::size_t(index)];
  if (point.previous >= 0) {
    trail_[std::size_t(point.previous)].next = point.next;
  } else {
    trail_cells_[std::size_t(point.cell)] = point.next;
  }
  if (point.next >= 0) trail_[std::size_t(point.next)].previous = point.previous;
  point.cell = -1;
  free_trail_.push_back(index);
  --trail_alive_;
}

void RainDropsSimulation::absorb_trails(std::int32_t slot) {
  if (trail_alive_ == 0) return;
  auto& drop = drops_[std::size_t(slot)];
  const auto& local = parameters(slot);
  const float reach = drop.radius * .9F;
  const int first_column = std::clamp(int(std::floor((drop.x - reach - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
  const int last_column = std::clamp(int(std::floor((drop.x + reach - float(domain_.x)) / cell_size_)), 0, columns_ - 1);
  const int first_row = std::clamp(int(std::floor((drop.y - reach - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
  const int last_row = std::clamp(int(std::floor((drop.y + reach - float(domain_.y)) / cell_size_)), 0, rows_ - 1);
  const float now = float(seconds_);
  float gained = 0.F;
  for (int row = first_row; row <= last_row; ++row) {
    for (int column = first_column; column <= last_column; ++column) {
      auto index = trail_cells_[std::size_t(row * columns_ + column)];
      while (index >= 0) {
        const auto& point = trail_[std::size_t(index)];
        const auto next = point.next;
        const float dx = point.x - drop.x;
        const float dy = point.y - drop.y;
        const bool own = point.owner == slot || (drop.sibling_time > 0.F && point.owner == drop.sibling);
        if (!own && dx * dx + dy * dy < reach * reach) {
          gained += point.water * (1.F - saturate((now - point.born) / point.life));
          release_trail_point(index);
        }
        index = next;
      }
    }
  }
  if (gained <= 0.F) return;
  drop.radius = std::min(std::cbrt(cube(drop.radius) + gained), std::max(local.max_size, drop.radius));
  max_radius_ = std::max(max_radius_, drop.radius);
}

void RainDropsSimulation::expire_trails() noexcept {
  // One sixteenth per step: a point past its life draws nothing until it is reclaimed.
  const std::size_t slice = trail_.size() / 16 + 1;
  const float now = float(seconds_);
  for (std::size_t visited = 0; visited < slice && !trail_.empty(); ++visited) {
    trail_cursor_ = (trail_cursor_ + 1) % trail_.size();
    const auto& point = trail_[trail_cursor_];
    if (point.cell >= 0 && now - point.born >= point.life) release_trail_point(std::int32_t(trail_cursor_));
  }
}

void RainDropsSimulation::maybe_split(std::int32_t slot, float speed) {
  auto& drop = drops_[std::size_t(slot)];
  const auto& local = parameters(slot);
  if (local.split <= 0.F || speed < 25.F) return;
  // A running drop too heavy for its contact line tears in two, more often the heavier it is.
  const float limit = std::max(critical_radius(local) * 1.3F, 6.F);
  if (drop.radius <= limit) return;
  const float chance = local.split * 6.F * (drop.radius / limit - 1.F) * kStep;
  if (random_.unit() >= chance) return;
  const float share = random_.range(.2F, .45F);
  const float side = random_.unit() < .5F ? -1.F : 1.F;
  const float parent = drop.radius * std::cbrt(1.F - share);
  const float child = drop.radius * std::cbrt(share);
  const float across_x = -drop.velocity_y / speed;
  const float across_y = drop.velocity_x / speed;
  const auto fresh = spawn(drop.x + across_x * parent * side * .8F - drop.velocity_x / speed * parent * .4F,
                           drop.y + across_y * parent * side * .8F - drop.velocity_y / speed * parent * .4F,
                           child, local, true);
  if (fresh < 0) return;
  auto& offspring = drops_[std::size_t(fresh)];
  // They part sideways and stay apart until their paths meet again.
  offspring.velocity_x = drop.velocity_x * .7F + across_x * side * 70.F;
  offspring.velocity_y = drop.velocity_y * .7F + across_y * side * 70.F;
  offspring.drift = side;
  offspring.sibling = slot;
  offspring.sibling_time = kSiblingSeconds * 1.5F;
  offspring.age = 1.F;
  offspring.shape = 0.F;
  drop.radius = parent;
  drop.drift = -side * .6F;
  drop.velocity_x -= across_x * side * 30.F;
  drop.velocity_y -= across_y * side * 30.F;
  drop.shape_velocity += local.jiggle * 5.F;
  ++splits_;
}

void RainDropsSimulation::deposit(std::int32_t slot, float distance) {
  auto& drop = drops_[std::size_t(slot)];
  const auto& local = parameters(slot);
  drop.travel += distance;
  lay_trail(slot, distance);
  const float speed = std::hypot(drop.velocity_x, drop.velocity_y);
  const float tail_x = speed > 1e-3F ? drop.x - drop.velocity_x / speed * drop.radius * .7F : drop.x;
  const float tail_y = speed > 1e-3F ? drop.y - drop.velocity_y / speed * drop.radius * .7F : drop.y;

  // The track the drop leaves: as wide as the drop, and the fog it wipes feeds it.
  const float moved_x = drop.x - drop.stamp_x;
  const float moved_y = drop.y - drop.stamp_y;
  if (moved_x * moved_x + moved_y * moved_y >= glass_cell_ * glass_cell_ * .25F) {
    const float taken = wipe_glass(drop.x, drop.y, std::max(drop.radius * local.film_width, glass_cell_), local);
    drop.stamp_x = drop.x;
    drop.stamp_y = drop.y;
    const float gained = taken * local.condensation * kCondensationWater;
    drop.radius = std::min(std::cbrt(cube(drop.radius) + gained), std::max(local.max_size, drop.radius));
    max_radius_ = std::max(max_radius_, drop.radius);
  }

  // Beads: the rear of a running drop breaks off into a line of tiny drops.
  if (local.trail_beads <= 0.F || drop.travel < local.bead_spacing * drop.next_bead) return;
  drop.travel = 0.F;
  drop.next_bead = random_.range(.55F, 1.5F);
  if (random_.unit() >= local.trail_beads) return;
  const float size = local.bead_size * drop.radius * random_.range(.45F, 1.15F);
  if (size < .35F || size >= drop.radius * .8F) return;
  const auto bead = spawn(tail_x, tail_y, size, local, false);
  if (bead < 0) return;
  auto& fresh = drops_[std::size_t(bead)];
  fresh.age = 1.F;
  fresh.sibling = slot;
  fresh.sibling_time = kSiblingSeconds;
  fresh.shape = 0.F;
  fresh.shape_velocity = 0.F;
  drops_[std::size_t(slot)].radius = std::cbrt(std::max(cube(drops_[std::size_t(slot)].radius) - cube(size), 0.F));
}

void RainDropsSimulation::update_shape(Drop& drop, const RainDropParameters& local) noexcept {
  // A small drop rings fast and a large one slowly; Jiggle sets how long it rings.
  const float frequency = std::clamp(70.F / std::pow(std::max(drop.radius, 1.F), .7F), 7.F, 34.F);
  const float damping = 2.F * mix(1.F, .13F, local.jiggle) * frequency;
  drop.shape_velocity += (-frequency * frequency * drop.shape - damping * drop.shape_velocity) * kStep;
  drop.shape = std::clamp(drop.shape + drop.shape_velocity * kStep, -.3F, .3F);
}

void RainDropsSimulation::update_mover(std::int32_t slot) {
  if (fields_ && !local_.empty() && (step_ + std::uint64_t(slot)) % 3 == 0) {
    auto& row = local_[std::size_t(slot)];
    row = base_;
    const auto& drop = drops_[std::size_t(slot)];
    fields_->sample(drop.x, drop.y, std::uint32_t(slot), row);
  }
  auto neighbors = interact(slot);
  auto& drop = drops_[std::size_t(slot)];
  if (drop.mode != DropMode::moving) return;
  const auto& local = parameters(slot);
  drop.previous_x = drop.x;
  drop.previous_y = drop.y;
  drop.age += kStep;
  if (drop.sibling_time > 0.F) drop.sibling_time -= kStep;

  const float channel_scale = std::max(local.wander_scale, 2.F);
  const auto channels = value_noise(drop.x / channel_scale, drop.y / channel_scale, surface_seed_);
  const float wiggle_scale = channel_scale / 3.7F;
  const auto wiggle = value_noise(drop.x / wiggle_scale, drop.y / wiggle_scale, surface_seed_ ^ 0x5bd1e995U);

  const auto drive = driving_force(local, drop.radius, drop.x, drop.y, seconds_, surface_seed_);
  const float magnitude = std::hypot(drive.x, drive.y);
  float force_x = drive.x;
  float force_y = drive.y;
  if (magnitude > 1e-3F && local.wander > 0.F) {
    // Steering: glass channels, finer surface wiggle and the drop's own slow drift
    // all act across the direction of travel, so no path stays straight.
    const float across_x = -drive.y / magnitude;
    const float across_y = drive.x / magnitude;
    const float channel = (channels.dx * across_x + channels.dy * across_y) * 1.1F;
    const float fine = (wiggle.dx * across_x + wiggle.dy * across_y) * .55F;
    drop.drift += (-drop.drift * 1.3F + random_.normal() * 2.1F) * kStep * 2.F;
    const float steer = local.wander * magnitude * (channel + fine + drop.drift * .55F);
    force_x += across_x * steer;
    force_y += across_y * steer;
  }
  float wet_here = 0.F;
  if (magnitude > 1e-3F && local.trail_merge > 0.F) {
    // Look ahead on both sides for wet glass and steer into it: water runs where
    // water has run, so a path that meets a track joins it instead of crossing.
    const float forward_x = drive.x / magnitude;
    const float forward_y = drive.y / magnitude;
    const float across_x = -forward_y;
    const float across_y = forward_x;
    const float ahead_x = drop.x + forward_x * drop.radius * 1.6F;
    const float ahead_y = drop.y + forward_y * drop.radius * 1.6F;
    // Scan outward in steps narrower than a track, so one can't slip between samples.
    // The nearest wet glass decides, and pulls harder the closer it is.
    float pull = 0.F;
    const float spacing = std::max(drop.radius * .55F, glass_cell_);
    for (int sample = 1; sample <= 5; ++sample) {
      const float reach = spacing * float(sample);
      const float left = wetness(ahead_x + across_x * reach, ahead_y + across_y * reach);
      const float right = wetness(ahead_x - across_x * reach, ahead_y - across_y * reach);
      if (left <= 0.F && right <= 0.F) continue;
      pull = (left - right) * (1.2F - float(sample) * .15F);
      break;
    }
    const float steer = local.trail_merge * magnitude * pull * .75F;
    force_x += across_x * steer;
    force_y += across_y * steer;
    wet_here = wetness(ahead_x, ahead_y) * local.trail_merge;
  }
  force_x += neighbors.pull_x;
  force_y += neighbors.pull_y;

  const float spot = wiggle.value * 2.F - 1.F;
  // Wet glass holds a drop less firmly, so followers catch up along a track.
  const float grip = std::max(0.F, 1.F + local.stutter * 1.7F * spot) * (1.F - wet_here * .55F);
  const float pin = pinning(local, drop.radius) * grip * neighbors.nearest_release;
  const float force = std::hypot(force_x, force_y);
  const float speed_before = std::hypot(drop.velocity_x, drop.velocity_y);

  if (speed_before < 1.F && force <= pin) {
    drop.velocity_x = 0.F;
    drop.velocity_y = 0.F;
    drop.still_time += kStep;
    update_shape(drop, local);
    if (drop.still_time >= kStillSeconds && drop.sibling_time <= 0.F) set_resting(slot);
    return;
  }
  drop.still_time = 0.F;

  // Moving contact lines still drag, and rough patches slow even large drops.
  const float friction = pin * .7F;
  float acceleration_x = force_x;
  float acceleration_y = force_y;
  if (speed_before > 1e-3F) {
    acceleration_x -= drop.velocity_x / speed_before * friction;
    acceleration_y -= drop.velocity_y / speed_before * friction;
  } else if (force > 1e-3F) {
    acceleration_x -= force_x / force * friction;
    acceleration_y -= force_y / force * friction;
  }
  const float speed_scale = std::max(local.slide_speed, .01F) * std::max(.25F, 1.F - local.stutter * .7F * spot);
  const float exponent = mix(.2F, 2.2F, local.heavy_speed);
  const float relative = std::pow(kDragReferenceRadius / std::max(drop.radius, .5F), exponent);
  const float drag = kDragAtReference * relative * (1.F - wet_here * .35F) / speed_scale;
  drop.velocity_x = (drop.velocity_x + acceleration_x * kStep) / (1.F + drag * kStep);
  drop.velocity_y = (drop.velocity_y + acceleration_y * kStep) / (1.F + drag * kStep);

  const float speed = std::hypot(drop.velocity_x, drop.velocity_y);
  // Friction may stop a drop within a step; it never reverses it.
  if (speed < .5F && force <= pin) {
    drop.velocity_x = 0.F;
    drop.velocity_y = 0.F;
  }
  const float moved = std::hypot(drop.velocity_x, drop.velocity_y) * kStep;
  drop.x += drop.velocity_x * kStep;
  drop.y += drop.velocity_y * kStep;
  update_shape(drop, local);

  const float margin = drop.radius * 2.F + 8.F;
  if (drop.x < float(domain_.x) - margin || drop.y < float(domain_.y) - margin ||
      drop.x > float(domain_.x + domain_.width) + margin || drop.y > float(domain_.y + domain_.height) + margin) {
    release(slot);
    return;
  }
  relink(slot);
  if (moved > 0.F) deposit(slot, moved);
  absorb_trails(slot);
  auto& after = drops_[std::size_t(slot)];
  if (after.radius < kMinimumRadius) {
    release(slot);
    return;
  }
  maybe_split(slot, speed);
}

void RainDropsSimulation::update_movers() {
  // Index order changes only through deterministic swaps, so a replay matches exactly.
  for (std::size_t index = 0; index < movers_.size();) {
    const auto slot = movers_[index];
    update_mover(slot);
    if (index < movers_.size() && movers_[index] == slot) ++index;
  }
}

void RainDropsSimulation::maintain_resting() {
  // One sixteenth of the slots per step: evaporation, shape settling and wake-ups stay cheap.
  constexpr int kSlices = 16;
  const auto count = std::max<std::int32_t>(high_water_, 1);
  const auto slice = count / kSlices + 1;
  // The time since a slot's last visit, which is shorter while there are few drops.
  const float elapsed = kStep * float(count) / float(slice);
  for (std::int32_t visited = 0; visited < slice; ++visited) {
    const auto slot = maintenance_cursor_;
    maintenance_cursor_ = (maintenance_cursor_ + 1) % count;
    if (slot == 0) {
      max_radius_ = std::max(observed_max_radius_, 1.F);
      observed_max_radius_ = 0.F;
    }
    auto& drop = drops_[std::size_t(slot)];
    if (drop.mode == DropMode::free) continue;
    observed_max_radius_ = std::max(observed_max_radius_, drop.radius);
    if (drop.mode == DropMode::draining) continue;
    if (drop.mode == DropMode::resting && fields_ && !local_.empty()) {
      auto& row = local_[std::size_t(slot)];
      row = base_;
      fields_->sample(drop.x, drop.y, std::uint32_t(slot), row);
    }
    const auto& local = parameters(slot);
    if (drop.mode == DropMode::resting) {
      drop.previous_x = drop.x;
      drop.previous_y = drop.y;
      drop.age += elapsed;
      if (drop.sibling_time > 0.F) drop.sibling_time -= elapsed;
    }
    if (local.evaporation > 0.F) {
      drop.radius -= local.evaporation * elapsed;
      if (drop.radius < kMinimumRadius) {
        release(slot);
        continue;
      }
    }
    if (drop.mode != DropMode::resting) continue;
    const auto drive = driving_force(local, drop.radius, drop.x, drop.y, seconds_, surface_seed_);
    if (std::hypot(drive.x, drive.y) > pinning(local, drop.radius) * .85F) set_moving(slot);
  }
  if (high_water_ > 0 && alive_ == 0) high_water_ = 0;
}

void RainDropsSimulation::step(const RainDropParameters& base, const RainDropsFieldSampler* fields) {
  base_ = base;
  fields_ = fields;
  if (fields_ && local_.empty()) local_.assign(drops_.size(), base_);
  if (!fields_) local_.clear();
  refresh_density();
  spawn_rain();
  spawn_mist();
  update_movers();
  update_draining();
  maintain_resting();
  expire_trails();
  ++step_;
  seconds_ = double(step_) / kStepsPerSecond;
  fields_ = nullptr;
}

RainDropsFrame RainDropsSimulation::frame(double blend, const RainDropParameters& look) const {
  RainDropsFrame result;
  result.domain = domain_;
  result.step = step_;
  result.drops.reserve(alive_);
  const float t = saturate(float(blend));
  for (std::int32_t slot = 0; slot < high_water_; ++slot) {
    const auto& drop = drops_[std::size_t(slot)];
    if (drop.mode == DropMode::free) continue;
    const auto& local = local_.empty() ? look : local_[std::size_t(slot)];
    RainDropInstance instance{};
    instance.x = mix(drop.previous_x, drop.x, t);
    instance.y = mix(drop.previous_y, drop.y, t);
    // Landing drops spread out over their first few steps instead of popping in.
    const float grown = std::min(1.F, .35F + drop.age * 11.F);
    instance.radius = drop.radius * grown;
    // Small drops stay domes; large ones spread flat under their own weight.
    const float flat_radius = mix(110.F, 7.F, local.flatten);
    instance.height = local.height * (1.F - std::exp(-drop.radius / flat_radius));
    instance.neck = local.neck;
    instance.roundness = local.roundness;
    instance.irregularity = local.irregularity;
    instance.wobble = drop.shape;
    instance.wobble_x = drop.wobble_x;
    instance.wobble_y = drop.wobble_y;
    instance.spacing = 0.F;
    result.drops.push_back(instance);
    result.look_varies = result.look_varies || instance.roundness != result.drops.front().roundness ||
        instance.neck != result.drops.front().neck;
  }

  // Trails: nearly as wide as the drop just behind it, which is what stretches a fast
  // drop, then settled to a thin line that pinches into islands at its thin spots.
  const float now = float(seconds_);
  const bool fielded = !local_.empty();
  result.trail.reserve(trail_alive_);
  for (const auto& point : trail_) {
    if (point.cell < 0) continue;
    const float age = now - point.born;
    const float share = age / point.life;
    if (share >= 1.F) continue;
    const float settled = point.settled * (1.F - .35F * share);
    // A long, even narrowing: an abrupt one would read as a head on a thread.
    const float eased = 1.F + age / point.shoulder;
    const float fresh = std::max(point.body * kShoulder - settled, 0.F) / (eased * eased);
    const float pinch = mix(-.15F, 1.15F, smooth(.4F, 1.F, share));
    const float radius = (settled + fresh) * smooth(pinch - .12F, pinch + .12F, point.grain);
    if (radius < .15F) continue;
    RainDropInstance instance{};
    instance.x = point.x;
    instance.y = point.y;
    instance.radius = radius;
    const float flat_radius = mix(110.F, 7.F, fielded ? point.flatten : look.flatten);
    instance.height = (fielded ? point.height : look.height) * (1.F - std::exp(-radius / flat_radius));
    instance.neck = fielded ? point.neck : look.neck;
    instance.roundness = fielded ? point.roundness : look.roundness;
    instance.irregularity = fielded ? point.irregularity : look.irregularity;
    instance.wobble_x = 1.F;
    instance.spacing = point.spacing;
    result.trail.push_back(instance);
    const auto& first = result.drops.empty() ? result.trail.front() : result.drops.front();
    result.look_varies = result.look_varies || instance.roundness != first.roundness || instance.neck != first.neck;
  }

  // The glass as a small texture: what rain has wiped, and the film it left.
  auto pixels = std::make_shared<std::vector<std::uint8_t>>(glass_.size() * 4);
  auto* texel = pixels->data();
  for (const auto& cell : glass_) {
    const float age = now - cell.swept;
    texel[0] = std::uint8_t(saturate(age / std::max(cell.regrow, .01F)) * 255.F + .5F);
    const bool never = age > 1e6F;
    texel[1] = never ? std::uint8_t{0} : std::uint8_t(saturate(cell.film) * 255.F + .5F);
    texel[2] = never ? std::uint8_t{255} : std::uint8_t(saturate(age / std::max(cell.fade, .01F)) * 255.F + .5F);
    texel[3] = 255;
    texel += 4;
  }
  result.glass.pixels = std::move(pixels);
  result.glass.columns = glass_columns_;
  result.glass.rows = glass_rows_;
  result.glass.cell = glass_cell_;
  return result;
}

RainDropsStatistics RainDropsSimulation::statistics() const noexcept {
  return {alive_, movers_.size(), merges_, splits_};
}

std::vector<std::pair<float, float>> RainDropsSimulation::moving_speeds() const {
  std::vector<std::pair<float, float>> result;
  result.reserve(movers_.size());
  for (const auto slot : movers_) {
    const auto& drop = drops_[std::size_t(slot)];
    result.emplace_back(drop.radius, std::hypot(drop.velocity_x, drop.velocity_y));
  }
  return result;
}
} // namespace vecto::geometry

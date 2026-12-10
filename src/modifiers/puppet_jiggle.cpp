#include "puppet_jiggle.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
constexpr std::int64_t kCheckpointSpacing = 8;
constexpr std::size_t kMaximumCheckpoints = 96;
constexpr int kSubsteps = 4;
}  // namespace

void PuppetJiggleHistory::step(State& state, const PuppetJiggleFrame& next, double fps) const {
  const auto n = std::min({state.position.size(), next.target.size(), state.target.target.size()});
  const double h = 1.0 / (std::max(fps, 1.0) * kSubsteps);
  for (int s = 0; s < kSubsteps; ++s) {
    const double t = double(s + 1) / kSubsteps;
    const double omega = 2 * std::numbers::pi * std::lerp(state.target.frequency, next.frequency, t);
    const double zeta = std::lerp(state.target.damping, next.damping, t);
    // Semi-implicit Euler stays stable while omega * h stays below 2.
    const double stiffness = std::min(omega * omega, 3.9 / (h * h));
    const double friction = 2 * zeta * std::sqrt(stiffness);
    for (std::size_t v = 0; v < n; ++v) {
      const Point goal{std::lerp(state.target.target[v].x, next.target[v].x, t),
                       std::lerp(state.target.target[v].y, next.target[v].y, t)};
      auto& x = state.position[v];
      auto& u = state.velocity[v];
      u.x += h * (stiffness * (goal.x - x.x) - friction * u.x);
      u.y += h * (stiffness * (goal.y - x.y) - friction * u.y);
      x.x += h * u.x;
      x.y += h * u.y;
    }
  }
  ++state.frame;
  state.target = next;
}

std::vector<Point> PuppetJiggleHistory::positions(std::uint64_t key, std::int64_t start, double frame, double fps,
                                                  const std::function<PuppetJiggleFrame(std::int64_t)>& sample) {
  if (key != key_) {
    key_ = key;
    checkpoints_.clear();
    cursor_.reset();
  }
  if (!(frame > double(start))) return sample(std::int64_t(std::floor(frame))).target;
  const auto whole = std::int64_t(std::floor(frame));
  const double fraction = frame - double(whole);
  // Resume from the latest state at or before the frame.
  std::optional<State> state;
  if (cursor_ && cursor_->frame <= whole) state = cursor_;
  for (auto it = checkpoints_.rbegin(); it != checkpoints_.rend(); ++it)
    if (it->frame <= whole && (!state || it->frame > state->frame)) {
      state = *it;
      break;
    }
  if (!state) {
    State rest;
    rest.frame = start;
    rest.target = sample(start);
    rest.position = rest.target.target;
    rest.velocity.assign(rest.position.size(), Point{});
    state = std::move(rest);
  }
  while (state->frame < whole) {
    step(*state, sample(state->frame + 1), fps);
    if ((state->frame - start) % kCheckpointSpacing == 0 &&
        (checkpoints_.empty() || checkpoints_.back().frame < state->frame)) {
      checkpoints_.push_back(*state);
      // Thin the oldest half when the budget fills.
      if (checkpoints_.size() > kMaximumCheckpoints) {
        std::vector<State> kept;
        for (std::size_t i = 0; i < checkpoints_.size(); ++i)
          if (i % 2 == 0 || i + kMaximumCheckpoints / 2 >= checkpoints_.size()) kept.push_back(std::move(checkpoints_[i]));
        checkpoints_ = std::move(kept);
      }
    }
  }
  cursor_ = state;
  if (fraction <= 0) return state->position;
  auto next = *state;
  step(next, sample(state->frame + 1), fps);
  auto result = state->position;
  for (std::size_t v = 0; v < result.size() && v < next.position.size(); ++v)
    result[v] = {std::lerp(result[v].x, next.position[v].x, fraction), std::lerp(result[v].y, next.position[v].y, fraction)};
  return result;
}
}  // namespace vecto::core

// GAME-031: the mixer's event firing (runtime/spec/format.md section 13). Mixer::advance_track
// calls these at the two places where play positions move: the step of every entry, and the
// start of a queued action with the time carried over from the action before it.

#include "vecto_runtime/mixer.hpp"

#include <algorithm>
#include <cmath>

namespace vecto_runtime {

namespace {

// Vecto's crossfade curve, as in mixer.cpp.
double smoothstep(double x) noexcept {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * (3.0 - 2.0 * x);
}

}  // namespace

void Mixer::set_event_threshold(double threshold) noexcept {
  event_threshold_ = std::isfinite(threshold) ? std::clamp(threshold, 0.0, 1.0) : 0.5;
}

void Mixer::fire_chain_events(const Track& track, const double* before) noexcept {
  if (driven_ || track.chain.empty() || !(track.weight > 0.0)) {
    return;
  }
  const auto track_index = static_cast<std::uint32_t>(&track - tracks_.data());
  // An entry's share of the layer is its crossfade weight times what every newer entry leaves
  // (section 12.2's fold): the oldest gets prod(1 - x_j), entry i gets x_i * prod_{j>i}(1 - x_j).
  double shares[kMaxFading] = {};
  double remaining = 1.0;
  for (std::size_t index = track.chain.size(); index-- > 0;) {
    const Entry& entry = track.chain[index];
    double x = 1.0;
    if (index > 0 && entry.mix > 0.0) {
      x = smoothstep(entry.elapsed / entry.mix);
    }
    shares[index] = remaining * x;
    remaining *= 1.0 - x;
  }
  // Oldest entry first: what fades out fires before what fades in.
  for (std::size_t index = 0; index < track.chain.size(); ++index) {
    const Entry& entry = track.chain[index];
    if (entry.action != kNone) {
      fire_events(*character_, entry.action, before[index], entry.position, entry.loop, track_index,
                  shares[index] * track.weight, event_threshold_, events_);
    }
  }
}

void Mixer::fire_started_entry(const Track& track) noexcept {
  if (driven_ || track.chain.empty() || !(track.weight > 0.0)) {
    return;
  }
  const Entry& entry = track.chain.back();
  if (entry.action == kNone) {
    return;
  }
  const double x = track.chain.size() > 1 && entry.mix > 0.0 ? smoothstep(entry.elapsed / entry.mix) : 1.0;
  fire_events(*character_, entry.action, 0.0, entry.position, entry.loop,
              static_cast<std::uint32_t>(&track - tracks_.data()), x * track.weight, event_threshold_, events_);
}

}  // namespace vecto_runtime

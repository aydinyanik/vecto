#include "optical_flow_chain.hpp"
#include "optical_flow_codec.hpp"
#include "optical_flow_grid_build.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace vecto::core {
namespace {
float luma_at(const OpticalFlowLuma& luma, float x, float y) noexcept {
  x = std::clamp(x, 0.F, float(luma.width - 1)); y = std::clamp(y, 0.F, float(luma.height - 1));
  const auto x0 = std::uint32_t(x), y0 = std::uint32_t(y);
  const auto x1 = std::min(x0 + 1, luma.width - 1), y1 = std::min(y0 + 1, luma.height - 1);
  const float fx = x - float(x0), fy = y - float(y0);
  const auto at = [&](std::uint32_t px, std::uint32_t py) { return float(luma.bytes[std::size_t(py) * luma.width + px]); };
  return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}
bool inside(const OpticalFlowLuma& luma, float x, float y) noexcept {
  return x >= 0 && y >= 0 && x <= float(luma.width - 1) && y <= float(luma.height - 1);
}
// Mean 3x3 photometric error between `fixed` around (x, y) and `moving` around (x, y) + d.
float residual(const OpticalFlowLuma& fixed, const OpticalFlowLuma& moving, std::uint32_t x, std::uint32_t y, float dx, float dy) noexcept {
  float sum{};
  for (int oy = -1; oy <= 1; ++oy)
    for (int ox = -1; ox <= 1; ++ox) {
      const float px = float(x) + float(ox), py = float(y) + float(oy);
      sum += std::abs(luma_at(fixed, px, py) - luma_at(moving, px + dx, py + dy));
    }
  return sum / 9;
}
// Separable 5x5 box blur of a two-channel field, so per-pixel choices do not speckle.
void blur(std::vector<float>& field, std::uint32_t width, std::uint32_t height) {
  std::vector<float> pass(field.size());
  for (int axis = 0; axis < 2; ++axis) {
    const auto& source = axis == 0 ? field : pass;
    auto& target = axis == 0 ? pass : field;
    parallel_work(height, field.size() * 10, [&, axis](std::size_t row) {
      const auto y = std::uint32_t(row);
      for (std::uint32_t x = 0; x < width; ++x)
        for (std::size_t c = 0; c < 2; ++c) {
          float sum{}; int count{};
          for (int o = -2; o <= 2; ++o) {
            const auto px = axis == 0 ? std::int64_t(x) + o : std::int64_t(x), py = axis == 0 ? std::int64_t(y) : std::int64_t(y) + o;
            if (px < 0 || py < 0 || px >= std::int64_t(width) || py >= std::int64_t(height)) continue;
            sum += source[(std::size_t(py) * width + std::size_t(px)) * 2 + c]; ++count;
          }
          target[(std::size_t(y) * width + x) * 2 + c] = sum / float(count);
        }
    });
  }
}
// `image` resampled at each pixel + `offset` (two floats per pixel): the image as seen
// through a displacement field, so the remaining movement is small.
OpticalFlowLuma warp(const OpticalFlowLuma& image, const std::vector<float>& offset, float sign) {
  OpticalFlowLuma result{image.width, image.height, std::vector<std::uint8_t>(image.bytes.size())};
  parallel_work(image.height, image.bytes.size() * 16, [&](std::size_t row) {
    const auto y = std::uint32_t(row);
    for (std::uint32_t x = 0; x < image.width; ++x) {
      const auto i = std::size_t(y) * image.width + x;
      result.bytes[i] = std::uint8_t(std::lround(std::clamp(
          luma_at(image, float(x) + sign * offset[i * 2], float(y) + sign * offset[i * 2 + 1]), 0.F, 255.F)));
    }
  });
  return result;
}
std::vector<float> decode(const std::string& data) {
  std::uint32_t width{}, height{};
  return decode_optical_flow_field(data, width, height);
}
} // namespace
void OpticalFlowChain::keep(std::size_t unique, std::shared_ptr<const OpticalFlowLuma> luma) {
  const bool anchor = interval_ && unique % interval_ == 0;
  if (luma && (anchor || unique == expected_ || unique == reference_)) lumas_[unique] = std::move(luma);
}
void OpticalFlowChain::add_pair(std::uint32_t width, std::uint32_t height, const std::vector<float>& forward,
    const std::vector<float>& backward, std::shared_ptr<const OpticalFlowLuma> to) {
  const auto pair = ++pairs_;
  keep(pair, std::move(to));
  if (forward_walk_ && forward_walk_->at + 1 == pair) { step(*forward_walk_, pair, forward, backward); return; }
  encoded_[pair] = {encode_optical_flow_field(width, height, forward), encode_optical_flow_field(width, height, backward)};
}
void OpticalFlowChain::set_reference(std::size_t unique) {
  // Called once at least one pair (and the pair reaching the reference) arrived.
  if (reference_ || encoded_.empty()) return;
  reference_ = std::min(unique, pairs_);
  std::uint32_t width{}, height{};
  (void)decode_optical_flow_field(encoded_.begin()->second.first, width, height);
  // Backward: from the reference to the first frame, each pair walked in reverse.
  Walk backward{start_optical_flow_accumulation(width, height), *reference_, *reference_, {}};
  store(*reference_, backward.state);
  for (auto pair = *reference_; pair >= 1; --pair) {
    const auto& [next, back] = encoded_.at(pair);
    step(backward, pair - 1, decode(back), decode(next));
  }
  flush(backward);
  // Forward: every pair already received after the reference, then live pairs.
  forward_walk_ = Walk{start_optical_flow_accumulation(width, height), *reference_, *reference_, {}};
  for (auto pair = *reference_ + 1; pair <= pairs_; ++pair) {
    const auto& [next, back] = encoded_.at(pair);
    step(*forward_walk_, pair, decode(next), decode(back));
  }
  encoded_.clear();
  // Only the reference and later anchors are still needed.
  std::erase_if(lumas_, [&](const auto& entry) { return entry.first < *reference_; });
}
void OpticalFlowChain::finish() {
  if (forward_walk_) flush(*forward_walk_);
}
const OpticalFlowAccumulatedFrame* OpticalFlowChain::frame(std::size_t unique) const noexcept {
  const auto found = frames_.find(unique);
  return found == frames_.end() ? nullptr : &found->second;
}
void OpticalFlowChain::step(Walk& walk, std::size_t unique, const std::vector<float>& next, const std::vector<float>& back) {
  advance_optical_flow_accumulation(walk.state, next, back);
  walk.at = unique;
  const bool anchor = interval_ && unique % interval_ == 0 && lumas_.contains(unique) && lumas_.contains(*reference_);
  if (!anchor) {
    if (interval_) walk.held.emplace_back(unique, walk.state);
    else store(unique, walk.state);
    return;
  }
  correct(walk, unique);
  if (unique != *reference_ && unique > *reference_) lumas_.erase(unique);
}
void OpticalFlowChain::flush(Walk& walk) {
  for (const auto& [unique, state] : walk.held) store(unique, state);
  walk.held.clear();
}
void OpticalFlowChain::correct(Walk& walk, std::size_t unique) {
  const auto& reference = *lumas_.at(*reference_);
  const auto& current = *lumas_.at(unique);
  auto& state = walk.state;
  const auto width = state.width, height = state.height;
  if (reference.width != width || current.width != width || reference.height != height || current.height != height)
    throw std::runtime_error("Optical flow drift correction frames differ in size");
  for (auto& estimator : estimators_)
    if (!estimator) {
      estimator = make_optical_flow_estimator();
      if (!estimator) throw std::runtime_error("Optical flow analysis is unavailable in this build");
    }
  // Forward map: the current frame seen through the chained map should match the
  // reference. Inverse map: the reference seen through the chained map should match
  // the current frame. The remaining (small) movements correct the maps.
  std::vector<float> rest, remaining;
  {
    const auto current_warped = warp(current, state.forward, 1), reference_warped = warp(reference, state.inverse, -1);
    WorkGroup group;
    group.run([&] { estimators_[0]->estimate(reference, current_warped, estimate_, rest); });
    group.run([&] { estimators_[1]->estimate(current, reference_warped, estimate_, remaining); });
    group.wait();
  }
  std::vector<float> direct = state.forward;
  for (std::size_t i = 0; i < direct.size(); ++i) direct[i] += rest[i];
  std::vector<float> forward_fix(direct.size());
  parallel_work(height, std::size_t(width) * height * 40, [&](std::size_t row) {
    const auto y = std::uint32_t(row);
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      if (state.forward_confidence[i] <= 0) continue;
      const float cx = state.forward[i * 2], cy = state.forward[i * 2 + 1], dx = direct[i * 2], dy = direct[i * 2 + 1];
      if (!inside(current, float(x) + dx, float(y) + dy)) continue;
      if (residual(reference, current, x, y, dx, dy) < residual(reference, current, x, y, cx, cy)) {
        forward_fix[i * 2] = dx - cx; forward_fix[i * 2 + 1] = dy - cy;
      }
    }
  });
  std::vector<float> back(state.inverse.size());
  for (std::size_t i = 0; i < back.size(); ++i) back[i] = remaining[i] - state.inverse[i];
  std::vector<float> inverse_fix(back.size());
  parallel_work(height, std::size_t(width) * height * 40, [&](std::size_t row) {
    const auto y = std::uint32_t(row);
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      if (state.inverse_confidence[i] <= 0) continue;
      const float cx = -state.inverse[i * 2], cy = -state.inverse[i * 2 + 1], dx = back[i * 2], dy = back[i * 2 + 1];
      if (!inside(reference, float(x) + dx, float(y) + dy)) continue;
      if (residual(current, reference, x, y, dx, dy) < residual(current, reference, x, y, cx, cy)) {
        inverse_fix[i * 2] = cx - dx; inverse_fix[i * 2 + 1] = cy - dy;
      }
    }
  });
  blur(forward_fix, width, height); blur(inverse_fix, width, height);
  // Spread the correction over the frames since the previous anchor.
  const double span = double(unique > walk.anchor ? unique - walk.anchor : walk.anchor - unique);
  for (auto& [held, held_state] : walk.held) {
    const double distance = double(held > walk.anchor ? held - walk.anchor : walk.anchor - held);
    const float weight = float(span > 0 ? distance / span : 1);
    for (std::size_t i = 0; i < forward_fix.size(); ++i) {
      if (held_state.forward_confidence[i / 2] > 0) held_state.forward[i] += weight * forward_fix[i];
      if (held_state.inverse_confidence[i / 2] > 0) held_state.inverse[i] += weight * inverse_fix[i];
    }
    store(held, held_state);
  }
  walk.held.clear();
  for (std::size_t i = 0; i < forward_fix.size(); ++i) {
    if (state.forward_confidence[i / 2] > 0) state.forward[i] += forward_fix[i];
    if (state.inverse_confidence[i / 2] > 0) state.inverse[i] += inverse_fix[i];
  }
  store(unique, state);
  walk.anchor = unique;
}
void OpticalFlowChain::store(std::size_t unique, const OpticalFlowAccumulation& state) {
  OpticalFlowAccumulatedFrame frame;
  frame.forward = state.forward; frame.inverse = state.inverse;
  quantize_optical_flow_field(frame.forward); quantize_optical_flow_field(frame.inverse);
  const auto bytes = [](const std::vector<float>& values) {
    std::vector<std::uint8_t> result(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) result[i] = std::uint8_t(std::lround(255 * std::clamp(values[i], 0.F, 1.F)));
    return result;
  };
  frame.forward_confidence = bytes(state.forward_confidence);
  frame.inverse_confidence = bytes(state.inverse_confidence);
  fit_optical_flow_camera(state.width, state.height, frame.forward, frame.forward_confidence, frame.translation, frame.similarity);
  frames_[unique] = std::move(frame);
}
} // namespace vecto::core

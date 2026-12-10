#include "depth_ai_stitcher.hpp"
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace vecto::application {
namespace {
DepthAiFrame aligned(const DepthAiFrame& frame, const DepthAiAlignment& alignment) {
  DepthAiFrame result(frame.size());
  const auto scale = float(alignment.scale), shift = float(alignment.shift);
  for (std::size_t i = 0; i < frame.size(); ++i) {
    result[i] = std::max(frame[i] * scale + shift, 0.F);
  }
  return result;
}

DepthAiFrame blended(const DepthAiFrame& before, const DepthAiFrame& after, float weight) {
  DepthAiFrame result(before.size());
  for (std::size_t i = 0; i < before.size(); ++i) {
    result[i] = before[i] * (1.F - weight) + after[i] * weight;
  }
  return result;
}
} // namespace

DepthAiAlignment depth_ai_alignment(const std::vector<const DepthAiFrame*>& prediction,
                                    const std::vector<const DepthAiFrame*>& target) {
  if (prediction.size() != target.size()) throw std::invalid_argument("Depth alignment frame counts differ");
  double a00{}, a01{}, a11{}, b0{}, b1{};
  for (std::size_t frame = 0; frame < prediction.size(); ++frame) {
    const auto& p = *prediction[frame];
    const auto& t = *target[frame];
    if (p.size() != t.size()) throw std::invalid_argument("Depth alignment frame sizes differ");
    for (std::size_t i = 0; i < p.size(); ++i) {
      const double value = p[i], wanted = t[i];
      a00 += value * value;
      a01 += value;
      a11 += 1;
      b0 += value * wanted;
      b1 += wanted;
    }
  }
  const double determinant = a00 * a11 - a01 * a01;
  if (!(determinant > 0)) return {};
  return {(a11 * b0 - a01 * b1) / determinant, (-a01 * b0 + a00 * b1) / determinant};
}

std::vector<DepthAiFrame> DepthAiStitcher::add_window(std::vector<DepthAiFrame> window) {
  if (window.size() != kDepthAiWindowFrames) throw std::invalid_argument("Depth window has the wrong frame count");
  std::vector<DepthAiFrame> finished;
  const auto emit_and_keep_open = [&](std::vector<DepthAiFrame> frames) {
    const auto keep = frames.size() - kDepthAiBlendFrames;
    finished.insert(finished.end(), std::make_move_iterator(frames.begin()),
                    std::make_move_iterator(frames.begin() + std::ptrdiff_t(keep)));
    open_.assign(std::make_move_iterator(frames.begin() + std::ptrdiff_t(keep)), std::make_move_iterator(frames.end()));
  };

  if (open_.empty()) {
    for (std::size_t i = 0; i < kDepthAiAlignFrames; ++i) reference_.push_back(window[kDepthAiKeyFrames[i]]);
    emit_and_keep_open(std::move(window));
    return finished;
  }

  std::vector<const DepthAiFrame*> shared, target;
  for (std::size_t i = 0; i < kDepthAiAlignFrames; ++i) {
    shared.push_back(&window[i]);
    target.push_back(&reference_[i]);
  }
  const auto alignment = depth_ai_alignment(shared, target);

  // The open frames were seen by both windows: fade from the old result to the new one.
  for (std::size_t i = 0; i < kDepthAiBlendFrames; ++i) {
    const auto after = aligned(window[kDepthAiAlignFrames + i], alignment);
    const float weight = float(i) / float(kDepthAiBlendFrames - 1);
    finished.push_back(blended(open_[i], after, weight));
  }

  std::vector<DepthAiFrame> fresh;
  fresh.reserve(kDepthAiStepFrames);
  for (std::size_t i = kDepthAiOverlapFrames; i < kDepthAiWindowFrames; ++i) fresh.push_back(aligned(window[i], alignment));

  // The first reference never changes, so scale cannot drift over a long clip.
  for (std::size_t i = 1; i < kDepthAiAlignFrames; ++i) reference_[i] = aligned(window[kDepthAiKeyFrames[i]], alignment);
  emit_and_keep_open(std::move(fresh));
  return finished;
}

std::vector<DepthAiFrame> DepthAiStitcher::finish() {
  return std::exchange(open_, {});
}
} // namespace vecto::application

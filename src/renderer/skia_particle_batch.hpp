#pragma once
#include "vecto/core/evaluator.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

class SkCanvas;

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Draws one template member into a stamp canvas already mapped to its frame.
using ParticleMemberDraw = std::function<void(SkCanvas&, const core::DrawItem&)>;

// Bounded renderer-owned atlases of particle birth templates: one per template
// set, paint mode and power-of-two resolution. Disposable; never document state.
class ParticleStampCache final {
 public:
  explicit ParticleStampCache(std::size_t byte_budget = 64U * 1024U * 1024U) : budget_(byte_budget) {}
  void clear() noexcept { entries_.clear(); bytes_ = 0; }
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
  // Draws the batch as one instanced mesh per 16384 members. Returns false when
  // the batch needs exact per-member drawing (perspective, non-similar poses,
  // per-member recolor of multi-color artwork or an oversized stamp).
  [[nodiscard]] bool draw(SkCanvas&, const core::DrawItem& batch, core::AffineTransform board_inverse,
                          const ParticleMemberDraw&, SceneDrawMetrics&);

 private:
  struct Entry final {
    std::vector<std::weak_ptr<const std::vector<core::DrawItem>>> artwork;
    sk_sp<SkImage> image;
    std::size_t bytes{};
    std::uint64_t used{};
  };
  using Key = std::tuple<std::vector<const void*>, bool, int>;
  std::map<Key, Entry> entries_;
  std::size_t budget_{}, bytes_{};
  std::uint64_t sequence_{};
};
}  // namespace detail
}  // namespace vecto::renderer

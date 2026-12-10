#pragma once
// Image branches of an object's graph kept between draws (docs/features/procedural-materials.md,
// section 4.3). A step's result is reused while its settings, the results it reads and the
// raster frame are unchanged, so a change re-runs only the steps downstream of it. Results are
// kept only where a branch meets another (inputs of steps reading two or more images), within
// a byte budget, least recently used first.

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/evaluator.hpp"

#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <list>
#include <memory>
#include <utility>
#include <vector>

class SkImage;

namespace vecto::core {
struct EvaluatedEffect;
struct EvaluatedFxGraph;
}  // namespace vecto::core

namespace vecto::renderer::detail {

// The raster a graph draws into. A kept result is reused at the same scale and quality, placed
// at its own frame's whole-pixel offset (frames sit on the object's texel grid).
struct FxBranchFrame final {
  core::Uuid owner;
  core::Rect bounds;
  double scale{};
  int width{};
  int height{};
  core::EvaluationQuality quality{};
};

struct FxBranchEntry;

// One draw of one graph against the cache bound on this thread (RenderCaches).
class FxBranchReuse final {
 public:
  FxBranchReuse(const FxBranchFrame& frame, const core::EvaluatedFxGraph& graph,
                const std::vector<core::EvaluatedEffect>& effects);
  ~FxBranchReuse();
  FxBranchReuse(const FxBranchReuse&) = delete;
  FxBranchReuse& operator=(const FxBranchReuse&) = delete;

  // The kept result of step `at` when nothing it depends on changed; null when it must run.
  [[nodiscard]] sk_sp<SkImage> reused(std::uint32_t at) const;
  // Where that result's top-left pixel lies in this draw's raster.
  [[nodiscard]] std::pair<int, int> offset(std::uint32_t at) const;
  // Whether step `at`'s result is kept once it ran.
  [[nodiscard]] bool keeps(std::uint32_t at) const noexcept;
  void keep(std::uint32_t at, sk_sp<SkImage> result);

 private:
  std::vector<std::list<FxBranchEntry>::iterator> entries_;
  std::vector<bool> has_entry_;
  std::vector<bool> keeps_;
  FxBranchFrame frame_;
};

// The kept result of graph member `member` of object `owner` (the most recently used one), for
// inspection such as storage checks; null when none is kept.
[[nodiscard]] sk_sp<SkImage> kept_fx_branch_result(const core::Uuid& owner, const core::Uuid& member);

}  // namespace vecto::renderer::detail

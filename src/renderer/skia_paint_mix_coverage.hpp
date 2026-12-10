#pragma once
#include "vecto/core/paint_mix_gpu.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkShader.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>

class GrDirectContext;

namespace vecto::renderer::paint_mix {

// GPU copies of what dab coverage samples: tip distance fields and images and
// texture mip levels. They are immutable and shared by strokes, so the cache
// keys them by their CPU objects and drops copies whose objects are gone.
class CoverageImages final {
 public:
  [[nodiscard]] sk_sp<SkImage> distance(GrDirectContext* context, const std::shared_ptr<const core::PaintTipShape>& tip);
  [[nodiscard]] sk_sp<SkImage> tip_image(GrDirectContext* context, const std::shared_ptr<const core::PaintTipShape>& tip, int level);
  [[nodiscard]] sk_sp<SkImage> texture(GrDirectContext* context, const std::shared_ptr<const core::PaintTextureSource>& source, int level);
  // Stand-ins bound for unused samplers, so every dab draws with one pipeline.
  [[nodiscard]] const sk_sp<SkImage>& blank(GrDirectContext* context, SkColorType type);
  void clear() { entries_.clear(); blanks_.clear(); }

 private:
  struct Key {
    const void* owner;
    int level;
    auto operator<=>(const Key&) const = default;
  };
  struct Entry { std::weak_ptr<const void> owner; sk_sp<SkImage> image; std::uint64_t used{}; };
  template <class Make>
  sk_sp<SkImage> find(const std::shared_ptr<const void>& owner, int level, Make make);
  std::map<Key, Entry> entries_;
  std::map<SkColorType, sk_sp<SkImage>> blanks_;
  std::uint64_t clock_{};
};

// A selection's coverage as an alpha texture over its bounds; null when it does
// not fit one texture.
[[nodiscard]] sk_sp<SkImage> selection_image(GrDirectContext* context, const core::PixelMask& selection);

// The dab's coverage (core render_once) over the window `rect`, as the pass
// draws it: the mask, then the mask inside the selection. Null when an input
// cannot be put on the GPU.
[[nodiscard]] sk_sp<SkShader> coverage_shader(GrDirectContext* context, CoverageImages& images,
                                              const core::PaintMixGpuShape& shape, const std::array<std::int64_t, 4>& rect,
                                              const sk_sp<SkImage>& selection, const core::PixelRect& selection_bounds);
[[nodiscard]] bool coverage_programs_valid();

}  // namespace vecto::renderer::paint_mix

#pragma once
#include "vecto/application/histogram.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkShader.h"
class SkCanvas;
class SkSurface;
namespace vecto::renderer {
struct SceneDrawMetrics;
class HistogramRenderScope final {
 public:
  explicit HistogramRenderScope(const core::EvaluatedScene&);
  ~HistogramRenderScope();
  static bool inspecting();
  static std::uint64_t session();
  static void seen(std::uint64_t);
 private:
  std::uint64_t session_{};
  bool root_{};
  std::vector<std::uint64_t> seen_;
};
// Prefix keys own no raster images. The stage's own correction is excluded.
class HistogramProbe final {
 public:
  HistogramProbe(const core::DrawItem&, core::EvaluationQuality, core::Rect,
                 double scale, core::AffineTransform mapping,
                 const std::shared_ptr<const std::uint8_t>& input, std::size_t input_index);
  ~HistogramProbe();
  bool needed() const { return !jobs_.empty(); }
  void sample(SkCanvas&, const core::Uuid& stage, const sk_sp<SkImage>&, SceneDrawMetrics&,
              const sk_sp<SkShader>& weight = {}, const sk_sp<SkImage>& range = {}, bool gain_analysis = false);
 private:
  std::vector<application::HistogramWork> jobs_;
  core::Rect bounds_;
  double scale_{};
  core::AffineTransform world_;
};
void reduce_histogram(SkCanvas&, const sk_sp<SkImage>&,
    const application::HistogramWork&, SceneDrawMetrics&, const sk_sp<SkShader>& weight = {},
    const sk_sp<SkImage>& range = {});
// Shared GPU-only distribution used by analysis FX and the asynchronous inspector.
[[nodiscard]] sk_sp<SkSurface> histogram_surface(SkCanvas&, const sk_sp<SkImage>&,
    const application::HistogramRequest&, SceneDrawMetrics&, const sk_sp<SkShader>& weight = {});
} // namespace vecto::renderer

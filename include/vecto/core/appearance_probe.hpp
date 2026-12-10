#pragma once

#include "vecto/core/document_primitives.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <concepts>
#include <type_traits>
#include <utility>

namespace vecto::core {
struct EvaluatedScene;
struct AppearanceProbeCache;
struct DrawItem;
struct EvaluatedEffect;
struct ImagePixels;
enum class EvaluationQuality : std::uint8_t;

struct RenderedImageRequest final {
  Uuid document;
  std::uint64_t revision{};
  double frame{};
  EvaluationQuality quality{};
  std::shared_ptr<const DrawItem> source;
  // Pixels per source-local unit; 0 reads at the source image's own density (1 without one).
  double scale{};
  // Runs on the preparing job after the readback, never on the evaluation thread; its result
  // is RenderedImageResult::processed. Requests that differ only in `process_key` (nonzero)
  // share one render and readback. A processed request waits only where nothing is notified.
  std::function<std::shared_ptr<const void>(const ImagePixels&, const Rect& bounds)> process{};
  std::uint64_t process_key{};
};
struct RenderedImageResult final {
  std::shared_ptr<const ImagePixels> pixels;
  Rect bounds{}; // Source-object local space, including upstream effect expansion.
  bool pending{};
  std::optional<std::string> warning;
  std::shared_ptr<const void> processed{};  // RenderedImageRequest::process's result
};

// Refine Matte Scribbles: the owner's input (only the FX before Refine Matte) and
// its Keep/Remove hints are rendered small and segmented off the evaluation
// thread. The mask covers `bounds`, the effect's owner-local bounds.
struct RefineMatteSegmentationRequest final {
  Uuid document;
  std::uint64_t revision{};
  double frame{};
  EvaluationQuality quality{};
  Uuid effect;
  std::shared_ptr<const DrawItem> source;
  std::shared_ptr<const EvaluatedEffect> hints;  // Bound Keep/Remove scenes and Field maps.
  Rect bounds{};
};
struct RefineMatteSegmentationResult final {
  std::shared_ptr<const std::vector<float>> mask;  // While pending, the effect's previous mask.
  unsigned width{}, height{};
  Rect bounds{};
  bool pending{};
  std::optional<std::string> warning;
};

struct AppearanceProbeResult final {
  std::vector<Color> colors;
  std::optional<std::string> warning;
};

// Positions and the fixed sampling grid are in document space, never viewport
// pixels. Adapters return unpremultiplied document colors on transparent black.
struct AppearanceProbeRenderer final {
  using Samples = std::function<AppearanceProbeResult(const EvaluatedScene&, std::span<const Point>)>;
  Samples samples;
  std::function<RenderedImageResult(const RenderedImageRequest&)> image;
  std::function<RefineMatteSegmentationResult(const RefineMatteSegmentationRequest&)> refine_matte_segmentation;
  AppearanceProbeRenderer() = default;
  template<class F> requires (!std::same_as<std::remove_cvref_t<F>, AppearanceProbeRenderer> &&
      std::invocable<F, const EvaluatedScene&, std::span<const Point>>)
  AppearanceProbeRenderer(F&& callback) : samples(std::forward<F>(callback)) {}
  explicit operator bool() const noexcept { return bool(samples); }
  AppearanceProbeResult operator()(const EvaluatedScene& scene, std::span<const Point> points) const {
    return samples(scene, points);
  }
};
using AppearanceProbeResolver = std::function<AppearanceProbeResult(
    const Uuid& sampler, std::span<const Point>)>;
} // namespace vecto::core

#pragma once
// Path-traced 3D in Final raster output (docs/features/solids-3d.md, "Output"): the
// published layer participants traced through the artboard's output camera, with
// the completed body substituted at its published paint position. Runs on the
// output job's worker thread with that job's OutputRenderer (which also rasterizes the
// artwork planes); never on the UI thread.
#include "skia_output.hpp"
#include "skia_layer_3d_draw.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace vecto::core { class Document; }
namespace vecto::renderer {
struct TracedOutput final {
  core::EvaluatedScene scene;
  std::vector<PreparedLayer3DBody> bodies;
  [[nodiscard]] Layer3DDrawProvider provider() const noexcept {return {bodies,1};}
  std::string summary;        // Backend, samples, Denoise and any fallback.
};
struct OutputTraceOptions final {
  std::optional<unsigned> sample_limit; // Draft previews; nullopt: the layer's Samples.
  // Per-region film progress; each region starts again with its layer's target.
  std::function<void(unsigned samples, unsigned target)> progress;
};
// One per output job: backends, meshes and environments are retained across its frames.
class OutputPathTracer final {
 public:
  OutputPathTracer();
  ~OutputPathTracer();
  OutputPathTracer(const OutputPathTracer&) = delete;
  OutputPathTracer& operator=(const OutputPathTracer&) = delete;
  // This build has the path tracer.
  [[nodiscard]] static bool available() noexcept;
  // The document has a 3D Layer (false without the path tracer).
  [[nodiscard]] static bool traces(const core::Document&) noexcept;
  // `scene`: the Final evaluation of `artboard` (application::evaluate_output) at
  // `scale` output pixels per artboard pixel with `origin` at output pixel (0, 0);
  // `sampled`: the document as sampled for that frame. Nullopt when the board traces
  // nothing or the build has no path tracer: 3D objects then keep their 2.5D cards.
  // Throws on failures and cancellation.
  [[nodiscard]] std::optional<TracedOutput> trace(OutputRenderer&, const core::EvaluatedScene& scene,
      const core::Document& sampled, const core::Uuid& artboard, std::uint32_t width, std::uint32_t height,
      double scale, core::Point origin, const OutputTraceOptions& = {}, std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::renderer

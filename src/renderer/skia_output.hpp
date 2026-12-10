#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/resource_budget.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <functional>
#include <span>
#include "include/core/SkRefCnt.h"

class SkSurface;

namespace vecto::renderer {
struct Layer3DDrawProvider;
struct OutputPixels final {
  core::ResourceBudget::Lease memory;
  std::uint32_t width{}, height{};
  std::vector<std::array<float,4>> rgba; // premultiplied linear-sRGB
  double render_ms{}, readback_ms{};
  std::uint64_t image_uploads{}, image_cache_hits{};
  std::size_t gpu_cache_bytes{}; // Ganesh cache usage, not total process VRAM
};
// One session per dedicated output thread; construct, render and destroy there.
// Lazy isolated hardware Ganesh context/queue, retained across jobs. Destruction
// retires GPU resources before native thread exit, never from TLS teardown.
// No Qt/canvas context, overlapping sessions on one thread or software fallback.
class OutputRenderer final {
 public:
  explicit OutputRenderer(const core::ResourceBudget* budget = nullptr);
  ~OutputRenderer();
  OutputRenderer(const OutputRenderer&) = delete;
  OutputRenderer& operator=(const OutputRenderer&) = delete;
  [[nodiscard]] sk_sp<SkSurface> layer_surface(std::uint32_t width,std::uint32_t height);
  // Bounded convenience for Draft/tests; full F32 return retains its 16 Mi-pixel cap.
  [[nodiscard]] OutputPixels render(const core::EvaluatedScene&,
      std::uint32_t width, std::uint32_t height, double scale, std::stop_token = {},
      core::Point world_origin = {}, const Layer3DDrawProvider* layers = nullptr);
  // Artwork plane of the 3D path tracer's host renderers (docs/features/solids-3d.md):
  // `scene` at its own quality, workspace point `origin` at texel (0, 0) and `scale`
  // texels per unit on both axes (solid::artwork_raster), artboard backgrounds cleared
  // when `transparent_boards`. F32 rows stream synchronously to `consume` on this
  // output thread (returned rgba is empty); Final output surface limits apply.
  [[nodiscard]] OutputPixels render_artwork(const core::EvaluatedScene&, std::uint32_t width,
      std::uint32_t height, core::Point origin, double scale, bool transparent_boards,
      const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,
      std::stop_token = {}, core::AffineTransform artwork_from_world = {});
  // Final fill paint in object-local space, retaining its original geometry for
  // SDF/material mapping but omitting shape coverage, clips, opacity and blending.
  [[nodiscard]] OutputPixels render_fill(const core::DrawItem&,
      const core::EvaluatedAppearanceEntry&, core::Rect local_region,
      double local_scale, std::stop_token = {});
  // Final: one <=512 MiB F16 frame, <=4 MiB borrowed F32 readback strips.
  // Callback is synchronous on this worker; returned rgba is empty (metrics only).
  [[nodiscard]] OutputPixels render_rows(const core::EvaluatedScene&,
      std::uint32_t width, std::uint32_t height, double scale,
      const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,
      std::stop_token = {}, core::Point world_origin = {}, const Layer3DDrawProvider* layers = nullptr);
  // Video delivery: composite the opaque matte in linear working space, then
  // read bounded F16 strips and map each sample through an exact cached OCIO
  // transfer to sRGB RGBA16 UNORM. No F32 frame or repeated CPU power functions.
  // Retains one Final F16 frame plus a <=4 MiB conversion/readback strip.
  [[nodiscard]] OutputPixels render_video_rows(const core::EvaluatedScene&,
      std::uint32_t width, std::uint32_t height, double scale, core::Color matte,
      const std::function<void(std::uint32_t,std::span<const std::array<std::uint16_t,4>>)>& consume,
      std::stop_token = {}, core::Point world_origin = {}, const Layer3DDrawProvider* layers = nullptr);
  // The F16 working frame itself (Final, or Interactive for an HQ-off cache), for the
  // output-resolution playback cache.
  // Streaming it back through render_rows/render_video_rows below delivers exactly
  // the pixels the scene overloads deliver: they read this same surface format.
  [[nodiscard]] core::PlaybackPixels render_working(const core::EvaluatedScene&,
      std::uint32_t width, std::uint32_t height, double scale, std::stop_token = {},
      core::Point world_origin = {}, const Layer3DDrawProvider* layers = nullptr);
  [[nodiscard]] OutputPixels render_rows(const core::PlaybackPixels&,
      const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,
      std::stop_token = {});
  [[nodiscard]] OutputPixels render_video_rows(const core::PlaybackPixels&, core::Color matte,
      const std::function<void(std::uint32_t,std::span<const std::array<std::uint16_t,4>>)>& consume,
      std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::renderer

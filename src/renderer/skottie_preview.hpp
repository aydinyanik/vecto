#pragma once
#include "skia_scene_draw.hpp"
#include <functional>
#include <span>
#include <string_view>

namespace vecto::renderer {
inline constexpr std::string_view skottie_preview_profile = "Skottie / Skia b6d106297ff9 · vector / outlined Text / PNG assets";
class SkottieAnimation final : public std::enable_shared_from_this<SkottieAnimation> {
 public:
  ~SkottieAnimation();
  // Returns a sidecar asset's bytes by its JSON-relative path (u + p), or empty.
  using Sidecars=std::function<std::span<const std::uint8_t>(std::string_view path)>;
  // Worker-only load of converter-produced JSON; no filesystem or network provider.
  // PNG image assets come from embedded data URIs or the caller's sidecar bytes.
  static std::shared_ptr<SkottieAnimation> load(std::string_view json, const Sidecars& sidecars = {});
  // UI/render-thread only after ownership handoff. No document or evaluator access.
  std::shared_ptr<const CanvasPreview> frame(double frame, bool fit, TransparencyBackground);
  // Measured on the presenting thread: Skottie seek and command recording into the
  // presenter canvas (GPU completion is asynchronous and not included).
  struct Timing final { double last_seek_ms{}, max_seek_ms{}, last_render_ms{}, max_render_ms{}; std::size_t frames{}; };
  [[nodiscard]] Timing timing() const;
 private:
  SkottieAnimation();
  struct Impl;
  struct Frame;
  std::unique_ptr<Impl> impl_;
};
}

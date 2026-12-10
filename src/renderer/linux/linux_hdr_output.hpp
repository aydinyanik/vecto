#pragma once
#include "../hdr_display_mapping.hpp"
#include "linux_native_canvas.hpp"
#include "include/core/SkColorSpace.h"
#include "include/core/SkRefCnt.h"
#include <memory>
#include <optional>

class SkShader;
namespace vecto::renderer {
class SkiaHdrDisplayTransform;
}
namespace vecto::renderer::linux_platform {
class WaylandColorSurface;

// HDR-001 Linux: chooses SDR or scRGB presentation for one native canvas from
// the window preference and the compositor's preferred description, tags the
// Wayland surface and owns the GPU mapping. X11 canvases always present SDR.
// Windows reads the HWND monitor's advanced color state; its swapchain color
// space (extended linear sRGB) tags the pixels, so it never tags a surface.
class LinuxHdrOutput final {
 public:
  LinuxHdrOutput();
  ~LinuxHdrOutput();
  LinuxHdrOutput(const LinuxHdrOutput&) = delete;
  LinuxHdrOutput& operator=(const LinuxHdrOutput&) = delete;

  // Throws only if the shader cannot be built; an unsupported display is SDR.
  void attach(const LinuxNativeCanvas& canvas);
  void detach() noexcept;
  void set_preference(HdrPreference preference) noexcept;
  // The user's peak for the current monitor in cd/m², or none for the display's
  // report. It sets the highlight mapping only; it never enables HDR on an output
  // without HDR transport. False (unchanged) for nonfinite or nonpositive values.
  [[nodiscard]] bool set_peak_override(std::optional<float> nits) noexcept;
  // Dispatches display events. True when the wanted mode or mapping changed.
  [[nodiscard]] bool poll();
  [[nodiscard]] bool wanted() const noexcept;
  // The swapchain now presents `hdr`; `failure` explains a refused HDR swapchain.
  [[nodiscard]] bool negotiated(bool hdr, bool tag_surface, const char* failure = nullptr);
  [[nodiscard]] bool active() const noexcept { return active_; }
  // The swapchain must be rebuilt: HDR was toggled, or the reference white that the
  // HDR surface's color space encodes changed (Windows SDR content brightness).
  [[nodiscard]] bool needs_swapchain() const noexcept;
  // Wayland can tag an untagged FP16 swapchain as scRGB; Windows cannot.
  [[nodiscard]] bool can_tag_surface() const noexcept { return !win32_; }
  [[nodiscard]] sk_sp<SkShader> shader(sk_sp<SkShader> input, float exposure) const;
  // Encoded linear output: sRGB colors drawn on it land at the reference white.
  [[nodiscard]] sk_sp<SkColorSpace> surface_color_space() const;
  [[nodiscard]] HdrOutputStatus status() const;

 private:
  [[nodiscard]] bool transport() const noexcept;
  [[nodiscard]] float detected_peak() const noexcept;
  [[nodiscard]] float peak() const noexcept;
  [[nodiscard]] float headroom() const noexcept;
  [[nodiscard]] float encoded_reference() const noexcept;
  std::unique_ptr<WaylandColorSurface> color_surface_;
  std::unique_ptr<SkiaHdrDisplayTransform> transform_;
  HdrPreference preference_{HdrPreference::automatic};
  std::optional<float> peak_override_;
  float negotiated_reference_{};
  bool active_{}, x11_{}, win32_{};
  std::string unavailable_, failure_;
};

}  // namespace vecto::renderer::linux_platform

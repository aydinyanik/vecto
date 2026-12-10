#pragma once
#include "linux_native_canvas.hpp"
#include <cstdint>
#include <memory>
#include <string>

namespace vecto::renderer::linux_platform {

// What the compositor prefers for one surface (normally its output's image
// description). Luminances are in cd/m²; zero means not reported.
struct WaylandPreferredDescription {
  bool known{};
  std::uint32_t transfer{};  // wp_color_manager_v1.transfer_function, 0 = parametric power/ICC
  float min_nits{}, max_nits{}, reference_nits{};
  float target_max_nits{};
  // Encoded scRGB value of reference white; 0 = WaylandColorSurface::scrgb_reference.
  // Windows reports its SDR content brightness here, so canvas white matches the UI.
  float encoded_reference{};
};

// True for transfer functions that carry more than SDR white (PQ, HLG, extended linear).
// Windows reports 1 while the monitor's advanced color (HDR) is on.
[[nodiscard]] bool hdr_transfer(std::uint32_t transfer) noexcept;

// HDR-001 Wayland: one canvas wl_surface's color-management state on a private
// event queue, so Qt's queue never dispatches these objects. Pixels are tagged
// either untagged (compositor default sRGB) or as scRGB: linear BT.709, 1.0 = 80
// cd/m², reference white 203 cd/m² (2.5375). The tag applies with the surface's
// next commit, i.e. the next Vulkan present. UI thread only.
//
// Windows (win32_color_surface.cpp) implements the same interface for the canvas
// HWND's monitor through DXGI: the swapchain's color space tags the pixels, so the
// surface is never tagged and only the preferred description is reported.
class WaylandColorSurface final {
 public:
  // Encoded scRGB value of the 203 cd/m² reference white (ITU-R BT.2408).
  static constexpr float scrgb_reference = 203.0F / 80.0F;

  // Null, with a reason, when the compositor lacks wp_color_manager_v1 or a way
  // to describe scRGB (windows_scrgb, or parametric ext_linear + luminances).
  // Wayland reads the canvas's display and surface, Windows its HWND.
  [[nodiscard]] static std::unique_ptr<WaylandColorSurface> create(
      const LinuxNativeCanvas& canvas, std::string& reason);
  ~WaylandColorSurface();
  WaylandColorSurface(const WaylandColorSurface&) = delete;
  WaylandColorSurface& operator=(const WaylandColorSurface&) = delete;

  // Dispatches queued events without blocking. True when the preferred
  // description changed (window moved to another output, HDR toggled).
  [[nodiscard]] bool poll();
  [[nodiscard]] const WaylandPreferredDescription& preferred() const noexcept;
  // Tags (true) or untags (false) the surface; takes effect with the next commit.
  [[nodiscard]] bool set_scrgb(bool scrgb);
  [[nodiscard]] bool scrgb() const noexcept;

  struct State;

 private:
  explicit WaylandColorSurface(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};

}  // namespace vecto::renderer::linux_platform

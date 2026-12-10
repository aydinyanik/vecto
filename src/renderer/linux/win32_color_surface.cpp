// HDR-001 Windows: the color state of the monitor that shows one canvas HWND,
// read through DXGI. Windows composes extended linear sRGB (scRGB, 1.0 = 80
// cd/m²) swapchains itself, so the surface is never tagged here; the presenter
// selects VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT when this reports HDR.
// Reference white follows Windows' SDR content brightness, so canvas white
// matches the Qt interface around it. UI thread only.
#include "wayland_color_surface.hpp"

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cmath>
#include <cwchar>
#include <vector>

namespace vecto::renderer::linux_platform {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t transfer_sdr = 0;
constexpr std::uint32_t transfer_hdr = 1;
// scRGB encodes 1.0 as 80 cd/m²; Windows' SDR white level uses the same unit.
constexpr float scrgb_unit_nits = 80.0F;

// The SDR content brightness of `monitor` in cd/m², or 0 when Windows does not report it.
float sdr_white_nits(HMONITOR monitor) {
  MONITORINFOEXW info{};
  info.cbSize = sizeof(info);
  if (!GetMonitorInfoW(monitor, &info)) return 0;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths;
  std::vector<DISPLAYCONFIG_MODE_INFO> modes;
  LONG result = ERROR_INSUFFICIENT_BUFFER;
  while (result == ERROR_INSUFFICIENT_BUFFER) {
    UINT32 path_count{};
    UINT32 mode_count{};
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) return 0;
    paths.resize(path_count);
    modes.resize(mode_count);
    result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr);
    paths.resize(path_count);
  }
  if (result != ERROR_SUCCESS) return 0;
  for (const auto& path : paths) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof(source);
    source.header.adapterId = path.sourceInfo.adapterId;
    source.header.id = path.sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
    if (std::wcscmp(source.viewGdiDeviceName, info.szDevice) != 0) continue;
    DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
    white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
    white.header.size = sizeof(white);
    white.header.adapterId = path.targetInfo.adapterId;
    white.header.id = path.targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&white.header) != ERROR_SUCCESS) return 0;
    // SDRWhiteLevel is in thousandths of 80 cd/m².
    return static_cast<float>(white.SDRWhiteLevel) / 1000.0F * scrgb_unit_nits;
  }
  return 0;
}

bool same(const WaylandPreferredDescription& a, const WaylandPreferredDescription& b) noexcept {
  return a.known == b.known && a.transfer == b.transfer && a.min_nits == b.min_nits &&
         a.max_nits == b.max_nits && a.reference_nits == b.reference_nits &&
         a.target_max_nits == b.target_max_nits && a.encoded_reference == b.encoded_reference;
}

}  // namespace

struct WaylandColorSurface::State {
  HWND window{};
  ComPtr<IDXGIFactory1> factory;
  WaylandPreferredDescription preferred;

  // Describes the output showing the window; unknown when DXGI cannot find it.
  [[nodiscard]] WaylandPreferredDescription describe() {
    // A display, adapter or advanced-color change makes the factory stale.
    if (!factory || !factory->IsCurrent()) {
      factory.Reset();
      if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
    }
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
      ComPtr<IDXGIOutput> output;
      for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o) {
        DXGI_OUTPUT_DESC desc{};
        if (FAILED(output->GetDesc(&desc)) || desc.Monitor != monitor) continue;
        ComPtr<IDXGIOutput6> output6;
        DXGI_OUTPUT_DESC1 desc1{};
        if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&desc1))) return {};
        WaylandPreferredDescription description;
        description.known = true;
        if (desc1.ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
          // Advanced color is off: SDR at the sRGB reference, no headroom to report.
          description.transfer = transfer_sdr;
          description.reference_nits = scrgb_unit_nits;
          return description;
        }
        const float white = sdr_white_nits(monitor);
        description.transfer = transfer_hdr;
        description.min_nits = std::isfinite(desc1.MinLuminance) ? desc1.MinLuminance : 0.0F;
        description.max_nits = std::isfinite(desc1.MaxLuminance) ? desc1.MaxLuminance : 0.0F;
        description.reference_nits = white > 0 ? white : scrgb_unit_nits;
        description.encoded_reference = description.reference_nits / scrgb_unit_nits;
        return description;
      }
    }
    return {};
  }
};

std::unique_ptr<WaylandColorSurface> WaylandColorSurface::create(
    const LinuxNativeCanvas& canvas, std::string& reason) {
  if (!canvas.win32()) {
    reason = "the canvas has no native window";
    return {};
  }
  auto state = std::make_unique<State>();
  state->window = static_cast<HWND>(canvas.win32_window);
  state->preferred = state->describe();
  if (!state->factory) {
    reason = "DXGI display information is unavailable";
    return {};
  }
  return std::unique_ptr<WaylandColorSurface>(new WaylandColorSurface(std::move(state)));
}

WaylandColorSurface::WaylandColorSurface(std::unique_ptr<State> state) : state_(std::move(state)) {}
WaylandColorSurface::~WaylandColorSurface() = default;

bool WaylandColorSurface::poll() {
  const auto described = state_->describe();
  if (same(described, state_->preferred)) return false;
  state_->preferred = described;
  return true;
}

const WaylandPreferredDescription& WaylandColorSurface::preferred() const noexcept {
  return state_->preferred;
}

// The swapchain color space tags Windows pixels; an untagged surface cannot be retagged.
bool WaylandColorSurface::set_scrgb(bool scrgb) { return !scrgb; }

bool WaylandColorSurface::scrgb() const noexcept { return false; }

bool hdr_transfer(std::uint32_t transfer) noexcept { return transfer == transfer_hdr; }

}  // namespace vecto::renderer::linux_platform

#include "linux_hdr_output.hpp"
#include "../skia_hdr_display_transform.hpp"
#include "wayland_color_surface.hpp"
#include "include/core/SkShader.h"
#include "modules/skcms/skcms.h"
#include <cmath>
#include <cstdio>

namespace vecto::renderer::linux_platform {
namespace {
// Less headroom than this is no visible HDR gain; present the SDR encoding.
constexpr float minimum_headroom = 1.05F;
std::string nits(float value) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.0f cd/m²", double(value));
  return text;
}
}

LinuxHdrOutput::LinuxHdrOutput() = default;
LinuxHdrOutput::~LinuxHdrOutput() = default;

void LinuxHdrOutput::attach(const LinuxNativeCanvas& canvas) {
  detach();
  x11_ = !canvas.wayland() && !canvas.win32();
  if (x11_) return;
  win32_ = canvas.win32();
  if (!transform_) transform_ = std::make_unique<SkiaHdrDisplayTransform>();
  color_surface_ = WaylandColorSurface::create(canvas, unavailable_);
}

void LinuxHdrOutput::detach() noexcept {
  color_surface_.reset();
  active_ = false; x11_ = false; win32_ = false;
  unavailable_.clear(); failure_.clear();
}

void LinuxHdrOutput::set_preference(HdrPreference preference) noexcept { preference_ = preference; }

bool LinuxHdrOutput::poll() {
  return color_surface_ && color_surface_->poll();
}

bool LinuxHdrOutput::set_peak_override(std::optional<float> nits) noexcept {
  if (nits && !(std::isfinite(*nits) && *nits > 0)) return false;
  peak_override_ = nits;
  return true;
}

float LinuxHdrOutput::detected_peak() const noexcept {
  if (!color_surface_ || !color_surface_->preferred().known) return 0;
  const auto& preferred = color_surface_->preferred();
  const float peak = preferred.target_max_nits > 0 ? preferred.target_max_nits : preferred.max_nits;
  return std::isfinite(peak) && peak > 0 ? peak : 0;
}

// The output carries HDR: it reports headroom, or uses an HDR transfer function
// whose peak is missing (an override then supplies it).
bool LinuxHdrOutput::transport() const noexcept {
  if (!color_surface_) return false;
  const auto& preferred = color_surface_->preferred();
  if (!preferred.known || !(preferred.reference_nits > 0)) return false;
  return detected_peak() / preferred.reference_nits >= minimum_headroom || hdr_transfer(preferred.transfer);
}

float LinuxHdrOutput::peak() const noexcept {
  return peak_override_ && transport() ? *peak_override_ : detected_peak();
}

float LinuxHdrOutput::headroom() const noexcept {
  if (!transport()) return 0;
  return peak() / color_surface_->preferred().reference_nits;
}

bool LinuxHdrOutput::wanted() const noexcept {
  return preference_ == HdrPreference::automatic && failure_.empty() && headroom() >= minimum_headroom;
}

bool LinuxHdrOutput::negotiated(bool hdr, bool tag_surface, const char* failure) {
  if (failure) failure_ = failure;
  active_ = hdr;
  negotiated_reference_ = encoded_reference();
  return !color_surface_ || color_surface_->set_scrgb(hdr && tag_surface);
}

// The encoded scRGB value of reference white: Windows follows its SDR content
// brightness, Wayland tags 203 cd/m².
float LinuxHdrOutput::encoded_reference() const noexcept {
  const float reported = color_surface_ ? color_surface_->preferred().encoded_reference : 0;
  return std::isfinite(reported) && reported > 0 ? reported : WaylandColorSurface::scrgb_reference;
}

bool LinuxHdrOutput::needs_swapchain() const noexcept {
  return wanted() != active_ || (active_ && encoded_reference() != negotiated_reference_);
}

sk_sp<SkShader> LinuxHdrOutput::shader(sk_sp<SkShader> input, float exposure) const {
  return transform_->shader(std::move(input), exposure,
      hdr_display_mapping(encoded_reference(), headroom()));
}

sk_sp<SkColorSpace> LinuxHdrOutput::surface_color_space() const {
  // Stored value = linear sRGB x reference; the transfer function decodes it.
  const skcms_TransferFunction decode{1, 1.0F / encoded_reference(), 0, 0, 0, 0, 0};
  return SkColorSpace::MakeRGB(decode, SkNamedGamut::kSRGB);
}

HdrOutputStatus LinuxHdrOutput::status() const {
  HdrOutputStatus status;
  status.hdr = active_;
  status.hdr_transport = transport();
  status.detected_peak_nits = detected_peak();
  status.peak_override = peak_override_ && status.hdr_transport;
  if (color_surface_ && color_surface_->preferred().known) {
    status.reference_nits = color_surface_->preferred().reference_nits;
    status.peak_nits = peak();
  }
  const std::string source = status.peak_override ? " (override)" : "";
  if (active_) status.detail = "HDR scRGB, peak " + nits(status.peak_nits) + source + ", white " + nits(status.reference_nits);
  else if (x11_) status.detail = "SDR: HDR needs a native Wayland session";
  else if (!color_surface_) status.detail = "SDR: " + unavailable_;
  else if (preference_ == HdrPreference::sdr) status.detail = "SDR preview selected";
  else if (!failure_.empty()) status.detail = "SDR: " + failure_;
  else if (!color_surface_->preferred().known) status.detail = "SDR: display luminance unknown";
  else if (!status.hdr_transport) status.detail = "SDR: HDR is off for this display";
  else if (!(status.peak_nits > 0)) status.detail = "SDR: display peak unknown; set a peak override";
  else status.detail = "SDR: peak " + nits(status.peak_nits) + source + " leaves no room above white " +
                       nits(status.reference_nits);
  return status;
}

}  // namespace vecto::renderer::linux_platform

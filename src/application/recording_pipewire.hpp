#pragma once
#include "vecto/application/recording.hpp"
#include "recording_portal_input.hpp"
#include <optional>
#include <string>

namespace vecto::application {
struct PortalCaptureOptions final {
  unsigned fps{30};
  bool metadata_cursor{true};
  unsigned source_type{};
  // Portal compositor coordinates, never presumed to be stream pixels.
  CaptureArea logical_source;
  std::optional<CaptureArea> logical_region;
  std::shared_ptr<PortalRecordingInput> input;
};
// Takes ownership of the portal's duplicated remote descriptor, including on failure.
std::unique_ptr<NativeCapture> open_pipewire_capture(int remote_fd, std::uint32_t node,
    const std::string& serial, std::stop_token stop, PortalCaptureOptions options = {});
CaptureArea portal_pixel_region(const PortalCaptureOptions&, unsigned width, unsigned height);
}

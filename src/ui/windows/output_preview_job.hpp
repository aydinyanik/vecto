#pragma once

#include "vecto/application/output.hpp"
#include "vecto/core/artboard_render_settings.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::renderer { class OutputRenderer; class PixelPreviewImage; }
namespace vecto::application { struct SeparationPreview; }

namespace vecto::ui::windows {

// Background output previews (OUTPUT-005: Pixel Preview, Size Preview). Each request
// is a set of captured render settings rendered by the export pipeline on one output
// GPU thread. A newer request replaces one not yet started; the running one finishes,
// so the newest edit is rendered next and steady edits still show progress.
class OutputPreviewJob final {
 public:
  struct Frame final {
    core::Uuid render_setting;
    std::string name;
    // Null when the frame failed; `error` then says why.
    std::shared_ptr<const renderer::PixelPreviewImage> image;
    std::uint32_t width{}, height{};  // Rendered grid, before Upscale.
    std::uint32_t upscale{1};
    std::string error;
    // Premultiplied 8-bit sRGB rows for widgets, when the request asked for them.
    std::shared_ptr<const std::vector<std::uint8_t>> rgba8;
    // Separations Preview plates, for requests that render them.
    std::shared_ptr<const application::SeparationPreview> separations;
  };
  struct Request final {
    application::OutputSnapshot snapshot;  // Captured with Upscale 1.
    std::uint32_t upscale{1};              // The setting's Upscale, reported with the frame.
    bool display_rgba{};                   // Also convert the frame for widget display.
    // Replaces the raster frame render (worker thread); throws to report an error.
    std::function<void(renderer::OutputRenderer&, Request&, Frame&, std::stop_token)> render;
  };

  OutputPreviewJob();
  ~OutputPreviewJob();
  OutputPreviewJob(const OutputPreviewJob&) = delete;
  OutputPreviewJob& operator=(const OutputPreviewJob&) = delete;

  // UI thread.
  void request(std::vector<Request> requests);
  void clear();
  // UI thread: the newest finished set (null before the first) and whether work remains.
  [[nodiscard]] std::shared_ptr<const std::vector<Frame>> frames() const;
  [[nodiscard]] bool busy() const;

 private:
  struct Shared;
  std::shared_ptr<Shared> shared_;
};

// Captures `setting` of `artboard` for an OutputPreviewJob request (UI thread). Throws
// the capture's diagnostic when the setting cannot render as a raster preview.
[[nodiscard]] OutputPreviewJob::Request capture_output_preview_request(
    const core::EditorServices&, const core::ArtboardIntent& artboard, const core::RenderSetting& setting);

}  // namespace vecto::ui::windows

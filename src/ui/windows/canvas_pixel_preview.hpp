#pragma once

#include "output_preview_job.hpp"

#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <functional>
#include <memory>
#include <optional>

namespace vecto::ui::windows {

// View > Pixel Preview (OUTPUT-005): the active artboard as its active render setting
// rasterizes it, Pixel Snap and Anti-aliasing included, drawn on the canvas with hard
// pixels. Canvas-session view state: not authored, not saved, no undo.
class CanvasPixelPreview final : public QObject {
 public:
  CanvasPixelPreview(core::EditorServices& editor, std::function<void()> repaint);

  [[nodiscard]] bool enabled() const noexcept { return enabled_; }
  void set_enabled(bool enabled);
  // UI thread, while building a canvas overlay: requests a frame when the document,
  // playhead, artboard or render setting changed, and returns the newest finished
  // frame of the active artboard (null: draw the live artwork).
  [[nodiscard]] std::shared_ptr<const renderer::PixelPreviewImage> overlay_image();
  // The reason the last frame could not render; empty when it did.
  [[nodiscard]] const std::string& error() const noexcept { return error_; }

 private:
  struct Key final {
    std::uint64_t session{}, revision{}, authored_revision{}, scene{};
    std::int64_t frame{};
    core::Uuid artboard;
    // Render-setting edits that leave the artwork alone bump no document revision.
    core::ArtboardRenderValues values;
    friend bool operator==(const Key&, const Key&) = default;
  };
  [[nodiscard]] std::optional<Key> current_key() const;
  void poll();

  core::EditorServices& editor_;
  std::function<void()> repaint_;
  bool enabled_{};
  OutputPreviewJob job_;
  std::optional<Key> requested_;
  std::shared_ptr<const std::vector<OutputPreviewJob::Frame>> shown_;
  std::shared_ptr<const renderer::PixelPreviewImage> image_;
  std::string error_;
  QTimer timer_;
};

}  // namespace vecto::ui::windows

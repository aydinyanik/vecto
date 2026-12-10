#pragma once

#include "output_preview_job.hpp"

#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::ui::windows {

// Separations Preview (docs/features/pdf-export.md section 5): the active artboard's
// printing plates, compiled as PDF export compiles the page with its active render
// setting's PDF options, drawn on the canvas as the visible plates print on white paper.
// Canvas-session view state: not authored, not saved, no undo.
class CanvasSeparationPreview final : public QObject {
 public:
  // `view_scale` returns the canvas's device pixels per world unit.
  CanvasSeparationPreview(core::EditorServices& editor, std::function<void()> repaint,
                          std::function<double()> view_scale);

  [[nodiscard]] bool enabled() const noexcept { return enabled_; }
  void set_enabled(bool enabled);
  // UI thread, while building a canvas overlay: requests plates when the document,
  // playhead, artboard, render setting or zoom changed, and returns the composite of
  // the visible plates for the active artboard (null: draw the live artwork).
  [[nodiscard]] std::shared_ptr<const renderer::PixelPreviewImage> overlay_image();

  // The newest finished plates (null before the first).
  [[nodiscard]] const std::shared_ptr<const application::SeparationPreview>& result() const noexcept {
    return result_;
  }
  [[nodiscard]] bool busy() const;
  // The reason the last plates could not render; empty when they did.
  [[nodiscard]] const std::string& error() const noexcept { return error_; }

  [[nodiscard]] bool plate_visible(const std::string& name) const;
  void set_plate_visible(const std::string& name, bool visible);

  // Canvas cursor in world coordinates; nullopt when it left the canvas.
  void set_cursor(std::optional<core::Point> world);
  // Ink amounts (0-1) of every plate under the cursor; empty off the page.
  [[nodiscard]] std::vector<float> cursor_inks() const;

  // Plates, busy state, visibility or cursor readout changed (panels).
  std::function<void()> changed;

 private:
  struct Key final {
    std::uint64_t session{}, revision{}, authored_revision{}, scene{};
    std::int64_t frame{};
    core::Uuid artboard;
    core::ArtboardRenderValues values;
    double scale{};
    friend bool operator==(const Key&, const Key&) = default;
  };
  [[nodiscard]] std::optional<Key> current_key() const;
  void poll();
  void compose();
  void notify();

  core::EditorServices& editor_;
  std::function<void()> repaint_;
  std::function<double()> view_scale_;
  bool enabled_{};
  bool busy_{};
  OutputPreviewJob job_;
  std::optional<Key> requested_;
  std::shared_ptr<const std::vector<OutputPreviewJob::Frame>> shown_;
  std::shared_ptr<const application::SeparationPreview> result_;
  std::shared_ptr<const renderer::PixelPreviewImage> image_;
  std::map<std::string, bool> hidden_;
  std::optional<core::Point> cursor_;
  std::string error_;
  QTimer timer_;
};

}  // namespace vecto::ui::windows

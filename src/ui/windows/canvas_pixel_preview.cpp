#include "canvas_pixel_preview.hpp"

#include "../../renderer/skia_pixel_preview.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <utility>

namespace vecto::ui::windows {

CanvasPixelPreview::CanvasPixelPreview(core::EditorServices& editor, std::function<void()> repaint)
    : editor_(editor), repaint_(std::move(repaint)) {
  timer_.setInterval(33);
  connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
}

void CanvasPixelPreview::set_enabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  requested_.reset();
  shown_.reset();
  image_.reset();
  error_.clear();
  job_.clear();
  // While on, the timer collects finished frames and notices edits that repaint
  // nothing else, such as a render setting changed in the Output window.
  if (enabled_) timer_.start();
  else timer_.stop();
  repaint_();
}

std::optional<CanvasPixelPreview::Key> CanvasPixelPreview::current_key() const {
  if (!enabled_ || !editor_.session.document_open()) return std::nullopt;
  const auto& document = editor_.session.displayed_document();
  // Render settings change without re-evaluating, so the displayed document can hold
  // stale ones: they come from the authored document, the artwork from the displayed one.
  const auto& authored = editor_.session.document();
  const auto* board = authored.find_artboard(editor_.session.active_artboard_id());
  if (!board || !document.find_artboard(board->id)) return std::nullopt;
  return Key{editor_.session.document_session_generation(), document.mutation_revision(),
             authored.mutation_revision(), editor_.frame.scene().generation, editor_.timeline.current_frame(),
             board->id, core::artboard_render_values(*board)};
}

std::shared_ptr<const renderer::PixelPreviewImage> CanvasPixelPreview::overlay_image() {
  const auto key = current_key();
  if (!key) return nullptr;
  const auto* board = editor_.session.document().find_artboard(key->artboard);
  if (requested_ != key) {
    requested_ = key;
    const auto* setting = core::active_render_setting(*board);
    try {
      if (!setting) throw std::runtime_error("The artboard has no render setting");
      std::vector<OutputPreviewJob::Request> requests;
      requests.push_back(capture_output_preview_request(editor_, *board, *setting));
      job_.request(std::move(requests));
    } catch (const std::exception& failure) {
      // Vector settings and captures that cannot render show the live artwork.
      error_ = failure.what();
      image_.reset();
      job_.clear();
    }
  }
  // Another artboard became active: its own frame follows.
  if (image_ && image_->artboard() != board->id) return nullptr;
  return image_;
}

void CanvasPixelPreview::poll() {
  const auto frames = job_.frames();
  if (frames && frames != shown_) {
    shown_ = frames;
    const auto* frame = frames->empty() ? nullptr : &frames->front();
    error_ = frame ? frame->error : std::string{};
    // A failed frame keeps the previous image rather than flashing the live artwork.
    if (frame && frame->image && frame->image->valid()) image_ = frame->image;
    repaint_();
    return;
  }
  if (requested_ && current_key() != requested_) repaint_();
}

}  // namespace vecto::ui::windows

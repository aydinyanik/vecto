#include "canvas_separation_preview.hpp"

#include "../../application/pdf_separation_job.hpp"
#include "../../renderer/skia_pixel_preview.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace vecto::ui::windows {

CanvasSeparationPreview::CanvasSeparationPreview(core::EditorServices& editor, std::function<void()> repaint,
                                                 std::function<double()> view_scale)
    : editor_(editor), repaint_(std::move(repaint)), view_scale_(std::move(view_scale)) {
  timer_.setInterval(33);
  connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
}

void CanvasSeparationPreview::set_enabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  requested_.reset();
  shown_.reset();
  result_.reset();
  image_.reset();
  error_.clear();
  job_.clear();
  busy_ = false;
  // While on, the timer collects finished plates and notices edits that repaint
  // nothing else, such as a render setting changed in the Output window.
  if (enabled_) timer_.start();
  else timer_.stop();
  repaint_();
  notify();
}

std::optional<CanvasSeparationPreview::Key> CanvasSeparationPreview::current_key() const {
  if (!enabled_ || !editor_.session.document_open()) return std::nullopt;
  const auto& document = editor_.session.displayed_document();
  // Render settings change without re-evaluating: they come from the authored document.
  const auto& authored = editor_.session.document();
  const auto* board = authored.find_artboard(editor_.session.active_artboard_id());
  if (!board || !document.find_artboard(board->id)) return std::nullopt;
  // Zoom steps in powers of two, so small zoom changes reuse the plates.
  const double view = view_scale_ ? view_scale_() : 1.0;
  const double scale = std::exp2(std::ceil(std::log2(std::clamp(std::isfinite(view) ? view : 1.0, 0.125, 64.0))));
  return Key{editor_.session.document_session_generation(), document.mutation_revision(),
             authored.mutation_revision(), editor_.frame.scene().generation, editor_.timeline.current_frame(),
             board->id, core::artboard_render_values(*board), scale};
}

std::shared_ptr<const renderer::PixelPreviewImage> CanvasSeparationPreview::overlay_image() {
  const auto key = current_key();
  if (!key) return nullptr;
  if (requested_ != key) {
    requested_ = key;
    try {
      const auto* board = editor_.session.document().find_artboard(key->artboard);
      const auto* setting = board ? core::active_render_setting(*board) : nullptr;
      if (!setting) throw std::runtime_error("The artboard has no render setting");
      auto values = core::render_setting_values(*board, *setting);
      values.output_preset.upscale = 1;
      OutputPreviewJob::Request request;
      request.snapshot = application::capture_output_preview(editor_, board->id, setting->id, values);
      request.render = [scale = key->scale](renderer::OutputRenderer& output, OutputPreviewJob::Request& r,
                                            OutputPreviewJob::Frame& frame, std::stop_token stop) {
        frame.separations = std::make_shared<const application::SeparationPreview>(
            application::render_separation_preview(output, std::move(r.snapshot), scale, stop));
      };
      std::vector<OutputPreviewJob::Request> requests;
      requests.push_back(std::move(request));
      job_.request(std::move(requests));
    } catch (const std::exception& failure) {
      error_ = failure.what();
      job_.clear();
      notify();
    }
  }
  // Another artboard became active: its own plates follow.
  if (!image_ || image_->artboard() != key->artboard) return nullptr;
  return image_;
}

bool CanvasSeparationPreview::busy() const {
  return enabled_ && job_.busy();
}

bool CanvasSeparationPreview::plate_visible(const std::string& name) const {
  const auto found = hidden_.find(name);
  return found == hidden_.end() || !found->second;
}

void CanvasSeparationPreview::set_plate_visible(const std::string& name, bool visible) {
  if (plate_visible(name) == visible) return;
  hidden_[name] = !visible;
  compose();
  repaint_();
  notify();
}

void CanvasSeparationPreview::set_cursor(std::optional<core::Point> world) {
  if (cursor_ == world) return;
  cursor_ = world;
  if (enabled_ && result_) notify();
}

std::vector<float> CanvasSeparationPreview::cursor_inks() const {
  if (!enabled_ || !result_ || !cursor_ || !editor_.session.document_open()) return {};
  const auto* board = editor_.session.displayed_document().find_artboard(result_->artboard);
  if (!board) return {};
  const auto to_board = core::inverse(core::affine_from(board->transform));
  if (!to_board) return {};
  return result_->inks_at(core::transform_point(*to_board, *cursor_));
}

void CanvasSeparationPreview::compose() {
  image_.reset();
  if (!result_) return;
  const auto& plates = result_->plates;
  // std::span<const bool> needs contiguous bools, which std::vector<bool> is not.
  const auto count = plates.plates.size();
  const auto visible = std::make_unique<bool[]>(count);
  for (std::size_t i = 0; i < count; ++i) visible[i] = plate_visible(plates.plates[i].name);
  try {
    const auto pixels = application::separation_display(plates, {visible.get(), count}, result_->color);
    image_ = renderer::PixelPreviewImage::from_linear(result_->artboard, result_->board_rect, plates.width,
                                                      plates.height, pixels);
    if (!image_->valid()) image_.reset();
  } catch (const std::exception& failure) {
    error_ = failure.what();
  }
}

void CanvasSeparationPreview::poll() {
  const auto frames = job_.frames();
  const bool busy = job_.busy();
  if (frames && frames != shown_) {
    shown_ = frames;
    const auto* frame = frames->empty() ? nullptr : &frames->front();
    error_ = frame ? frame->error : std::string{};
    // A failed render keeps the previous plates rather than flashing the live artwork.
    if (frame && frame->separations) {
      result_ = frame->separations;
      compose();
    }
    busy_ = busy;
    repaint_();
    notify();
    return;
  }
  if (busy != busy_) {
    busy_ = busy;
    notify();
  }
  if (requested_ && current_key() != requested_) repaint_();
}

void CanvasSeparationPreview::notify() {
  if (changed) changed();
}

}  // namespace vecto::ui::windows

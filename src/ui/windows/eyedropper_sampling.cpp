#include "eyedropper_sampling.hpp"
#ifndef _WIN32
#include "../linux/portal_color_picker.hpp"
#include <QtCore/QPointer>
#endif

namespace vecto::ui::windows {

ScreenEyedropper::ScreenEyedropper(QWidget& owner, Sampled sampled, bool ignore_owner_window)
  : owner_(owner), sampled_(std::move(sampled)), ignore_owner_window_(ignore_owner_window) {
  timer_.setInterval(16);
  timer_.setTimerType(Qt::PreciseTimer);
  QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] { sample(); });
}

ScreenEyedropper::~ScreenEyedropper() { release(); }

bool ScreenEyedropper::begin(const std::function<bool()>& accept) {
  capture_ = acquire_screen_capture();
  if (!capture_) return false;
  if (stable_source_) {
    // Pin before the first edit: another canvas may show the same document.
    const auto effects = effect_input_ ? effect_input_() : std::vector<core::EffectSelection>{};
    for (const auto& source : canvas_color_sources()) {
      if (!source.end_snapshot) continue;
      const bool retained = !effects.empty() && source.begin_effect_snapshot ? source.begin_effect_snapshot(effects)
          : source.begin_snapshot && source.begin_snapshot();
      if (retained)
        snapshot_sources_.push_back({source.identity, source.revision ? source.revision() : 0});
    }
  }
  if (accept && !accept()) { release(); return false; }
  timer_.start();
  return true;
}

void ScreenEyedropper::set_paused(bool paused) {
  if (paused == paused_) return;
  paused_ = paused;
  if (paused) reads_.cancel();  // Drop pixel results requested before the pause.
}

void ScreenEyedropper::sample() {
  if (!capture_ || paused_ || finishing_) return;
  ScreenPoint point{};
  if (!screen_cursor_position(&point)) return;
  const auto ignored = ignore_owner_window_ ? screen_window_handle(owner_.winId())
                                            : ScreenWindowHandle{};
  auto source = sample_screen_color(capture_, point, ignored);
  external_target_ = !source.claimed && !source.color;
  if (stable_source_ && source.claimed) {
    const auto snapshot = std::ranges::find(snapshot_sources_, source.source, &SnapshotSource::identity);
    if (snapshot == snapshot_sources_.end() || snapshot->revision != source.revision)
      source = {};  // An unavailable snapshot must not feed back the edited image.
  }
  reads_.request(source, sampled_);  // Preview only after this pixel read completes.
}

void ScreenEyedropper::finish(std::function<void(bool)> completed) {
  if (finishing_) return;
  if (external_target_ && pick_desktop(completed)) return;
  finishing_ = true; timer_.stop();
  reads_.finish(std::move(completed));
}

bool ScreenEyedropper::pick_desktop(std::function<void(bool)> completed) {
#ifndef _WIN32
  if (!PortalColorPicker::required()) return false;
  if (finishing_) return true;
  finishing_ = true;
  timer_.stop(); reads_.cancel();
  if (QWidget::mouseGrabber() == &owner_) owner_.releaseMouse();
  if (QWidget::keyboardGrabber() == &owner_) owner_.releaseKeyboard();
  portal_ = std::make_unique<PortalColorPicker>(
      [this, preview = sampled_, completed = std::move(completed)](auto color) {
    const QPointer<PortalColorPicker> request(portal_.get());
    if (color && preview) preview(*color);
    if (request && completed) completed(color.has_value());
  });
  return true;
#else
  (void)completed;
  return false;
#endif
}

void ScreenEyedropper::release() {
  reads_.cancel(); finishing_ = false; paused_ = false; external_target_ = false;
#ifndef _WIN32
  portal_.reset();
#endif
  timer_.stop();
  for (const auto& snapshot : snapshot_sources_) {
    const auto source = std::ranges::find(canvas_color_sources(), snapshot.identity, &CanvasColorSource::identity);
    if (source != canvas_color_sources().end() && source->end_snapshot &&
        (!source->revision || source->revision() == snapshot.revision)) source->end_snapshot();
  }
  snapshot_sources_.clear();
  if (capture_) { release_screen_capture(capture_); capture_ = nullptr; }
  if (QWidget::mouseGrabber() == &owner_) owner_.releaseMouse();
  if (QWidget::keyboardGrabber() == &owner_) owner_.releaseKeyboard();
}

bool ScreenEyedropper::finishing() const noexcept { return finishing_; }

}  // namespace vecto::ui::windows

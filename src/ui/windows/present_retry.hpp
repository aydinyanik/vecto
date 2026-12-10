#pragma once

#include "../../renderer/native_composition_presenter.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>

#include <functional>

namespace vecto::ui::windows {

// Completes presents the Linux presenter deferred because its frame or every
// swapchain image was still busy (compositor-paced under XWayland, or a hidden
// window). The UI thread never waits; each retry shows the newest scene.
// Windows presents never defer.
class PresentRetry final {
 public:
  // `presented` runs after a deferred frame reaches the screen.
  PresentRetry(renderer::NativeCompositionPresenter& presenter, std::function<void()> failed,
               std::function<void()> presented = {})
      : presenter_(presenter) {
    timer_.setTimerType(Qt::PreciseTimer);
    presenter_.set_present_deferred_callback([this] {
      if (timer_.isActive()) return;
      pending_.restart(); timer_.start(1);
    });
    QObject::connect(&timer_, &QTimer::timeout, &timer_,
                     [this, failed = std::move(failed), presented = std::move(presented)] {
      if (!presenter_.retry_pending_presentation()) { timer_.stop(); if (failed) failed(); return; }
      if (!presenter_.presentation_pending()) { timer_.stop(); if (presented) presented(); return; }
      // A hidden window can hold its images indefinitely; stop polling at 1 kHz.
      if (pending_.elapsed() > 100 && timer_.interval() < 16) timer_.setInterval(16);
    });
  }
  ~PresentRetry() {
    presenter_.set_present_deferred_callback({});
  }
  PresentRetry(const PresentRetry&) = delete;
  PresentRetry& operator=(const PresentRetry&) = delete;

 private:
  renderer::NativeCompositionPresenter& presenter_;
  QTimer timer_;
  QElapsedTimer pending_;
};

}  // namespace vecto::ui::windows

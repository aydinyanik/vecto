#pragma once

#include "latest_pointer_frame_coalescer.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// The same key-owned parameters as the F-curve handles. Coordinates below are
// disposable logical-pixel UI data, never spatial splines or document geometry.
struct MotionProfileTarget {
  core::TrackKeyRef ref;
  core::Uuid owner;
  core::AnimationProcedure procedure;
  core::AnimationMotionConnection connection;
};
struct MotionProfileControl {
  int kind{}; // Influence out/in, amount, rebound, tail, handoff out/in, peak time.
  bool departure{}, mixed{};
  double first{}, last{}, frame{};
  std::vector<MotionProfileTarget> targets;
  QPointF point;
  double pixels_per_frame{1};
  double pixels_per_amount{40};
};

std::optional<core::Point> motion_amount_feature(
    const core::AnimationTrack&, std::size_t index, bool departure);
std::vector<MotionProfileControl> motion_profile_controls(core::EditorServices&);
QString motion_profile_control_label(const MotionProfileControl&);
void paint_motion_profile_control(QPainter&, const MotionProfileControl&);
std::optional<std::size_t> motion_profile_control_at(
    const std::vector<MotionProfileControl>&, QPointF);

// Press-time, coalesced transaction owner for the mini trackbar.
class MotionProfileGesture final {
 public:
  using Command = std::function<void(const core::ActionResult&)>;
  MotionProfileGesture(QWidget* owner, core::EditorServices&, Command);
  ~MotionProfileGesture();
  bool active() const noexcept { return control_.has_value(); }
  bool begin(const MotionProfileControl&, QPointF);
  void move(QPointF);
  void finish(QPointF);
  void cancel();
  void append_menu(QMenu&, const std::vector<MotionProfileControl>&,
                   std::optional<std::size_t> hit = {});
 private:
  void apply(QPointF);
  void reset(const MotionProfileControl&);
  bool valid_context() const;
  QWidget* owner_;
  core::EditorServices& editor_;
  Command command_;
  LatestPointerFrameCoalescer updates_;
  std::optional<MotionProfileControl> control_;
  std::vector<core::AnimationTrack> tracks_;
  QPointF origin_;
  std::uint64_t session_{};
  core::Uuid artboard_;
  std::vector<core::Uuid> owners_;
  std::vector<core::TrackKeyRef> selection_;
};
} // namespace vecto::ui::windows

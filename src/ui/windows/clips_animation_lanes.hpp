#pragma once
// Animation clip lanes in Clips mode: one lane per object and the container its clips play on.
// Clips are timed in scene frames; the Clips ruler is in seconds, so this is the one place that
// converts between them. Media and composition items keep ClipsCanvas's own lanes and gestures.
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QtCore/QPointF>
#include <QtCore/QRectF>
#include <QtCore/QString>

class QPainter;
class QWidget;

namespace vecto::ui::windows {

class ClipsAnimationLanes final {
 public:
  struct Lane final {
    std::string name;
    core::Uuid root;
    std::optional<core::Uuid> layer;
    std::vector<core::Uuid> clips;
  };
  // Where a pointer meets a clip bar.
  enum class Part { body, start_edge, end_edge };
  struct Hit final {
    core::Uuid clip;
    Part part{Part::body};
  };
  // Maps scene seconds to a viewport x, and a lane index to its row rectangle.
  struct Geometry final {
    std::function<double(double)> x_of_seconds;
    std::function<QRectF(int)> lane_rect;
    double fps{30.0};
  };

  explicit ClipsAnimationLanes(core::EditorServices& editor) : editor_(editor) {}

  // Lanes for every root on the artboard that has clips, in hierarchy order.
  void collect(const core::Uuid& board);
  [[nodiscard]] const std::vector<Lane>& lanes() const noexcept { return lanes_; }
  // The scene seconds the clips cover, to widen the ruler.
  [[nodiscard]] std::optional<std::pair<double, double>> span_seconds(double fps) const;

  // Drag gestures inside the caller's open transaction: the body moves the selected clips (Alt
  // drops copies and moves those), an edge trims, or stretches with `stretch` (Ctrl). Edges snap
  // to whole frames, the playhead and other clips' edges within `snap_frames`.
  [[nodiscard]] core::ActionResult begin_drag(const Hit& hit, bool alt, bool stretch, double press_frame);
  void drag_to(double frame, double snap_frames);
  [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
  // Ends the gesture; returns the refusal of the last position that could not be applied, if any.
  [[nodiscard]] QString end_drag();

  void paint(QPainter& painter, const QWidget& widget, const Geometry& geometry) const;
  [[nodiscard]] std::optional<Hit> hit(QPointF point, const Geometry& geometry) const;
  [[nodiscard]] QRectF bar_rect(const core::AnimationClip& clip, int lane, const Geometry& geometry) const;

 private:
  enum class DragKind { move, trim_start, trim_end, stretch_start, stretch_end };
  struct Drag final {
    DragKind kind{DragKind::move};
    core::Uuid anchor;
    double press_frame{};
    std::vector<std::pair<core::Uuid, core::AnimationClipTiming>> original;
    std::vector<double> targets;  // snap targets in scene frames
    QString refusal;
  };
  // The nearest snap target within `snap_frames`, otherwise the whole frame; `hit` says which.
  [[nodiscard]] double snapped(double edge, double snap_frames, bool* hit = nullptr) const;
  core::EditorServices& editor_;
  std::vector<Lane> lanes_;
  std::optional<Drag> drag_;
};

}  // namespace vecto::ui::windows

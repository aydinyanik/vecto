#pragma once
// Perspective Stabilize settings in the footage's Corner Pin inspector (TRACK-002;
// docs/features/motion-tracking.md 7): shown when a Perspective Stabilize graph drives a selected
// pin. Hold, Smooth (off = Lock) and Auto Scale (checkboxes), Smoothing and the Reference Frame
// (shared scrub fields) with Set Reference Here. Every value is the Surface Stabilize node's own
// input, edited and keyed through the shared graph-parameter path (Booleans Step); a mixed selection
// shows mixed values.
#include "edit_gesture.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/surface_stabilize.hpp"

#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>
#include <vector>

class QToolButton;
namespace vecto::core { struct EditorServices; struct EffectSelection; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class MixedStateCheckBox;

class PerspectiveStabilizeControls final : public QWidget {
 public:
  using Targets = std::function<std::vector<core::EffectSelection>()>;
  PerspectiveStabilizeControls(core::EditorServices&, Targets pins, std::function<void()> changed, std::function<void(QString)> failed,
                               QWidget* parent);
  // Refreshes the values; returns whether a Perspective Stabilize graph drives a selected pin.
  bool refresh();

 private:
  struct Driven final {
    core::Uuid owner;
    core::NodeGraphRef ref;
    core::SurfaceStabilize stabilize;
  };
  [[nodiscard]] std::vector<Driven> driven() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(core::SurfaceStabilizePort) const;
  void check(core::SurfaceStabilizePort, bool value);
  // Smoothing as typed; the Reference Frame snapped per stabilize to its surface's tracked frames.
  [[nodiscard]] core::ActionResult edit_number(core::SurfaceStabilizePort, double value);
  void finish(bool cancel);

  core::EditorServices& editor_;
  Targets pins_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::array<MixedStateCheckBox*, 3> checks_{};
  std::array<vecto::ui::NumericField*, 2> numbers_{};  // Smoothing, Reference Frame
  std::vector<AnimationKeyButton*> keys_;
  QToolButton* set_here_{};
  QPointer<QWidget> active_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }, [this] { active_.clear(); }};
};
}  // namespace vecto::ui::windows

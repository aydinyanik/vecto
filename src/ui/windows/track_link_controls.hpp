#pragma once
// The Link section of a track link's Node FX card (Link to Track, TRACK-001 P3b): the track (the
// shared track sampler), the output a Number field reads (Position X / Y, Valid, Quality), the
// coordinate space, Replace / Add, the keyable Hold, Solved Point and Active switches, Reset Offset and
// Disconnect. The card's group rows above it hold Strength and Offset X/Y (ordinary graph-group
// inputs with keys). Edits apply to every link in `links()` (matching links of a multi-selection).
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_link.hpp"
#include "track_constraint_controls.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QPushButton;

namespace vecto::ui::windows {
class AnimationKeyButton;
class MixedStateCheckBox;

class TrackLinkControls final : public QWidget {
 public:
  TrackLinkControls(core::EditorServices& editor, std::function<std::vector<core::NodeGraphRef>()> links,
                    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 protected:
  void showEvent(QShowEvent* event) override;

 private:
  void apply(const core::ActionResult& result);
  // The links' Track Sample Boolean inputs: Hold (`solved_point` false) or Solved Point.
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> sample_flag_addresses(bool solved_point) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> enabled_addresses() const;

  core::EditorServices& editor_;
  std::function<std::vector<core::NodeGraphRef>()> links_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  TrackReferencePicker* track_{};
  QComboBox* output_{};
  QWidget* output_label_{};
  QComboBox* space_{};
  QComboBox* mode_{};
  MixedStateCheckBox* hold_{};
  AnimationKeyButton* hold_key_{};
  MixedStateCheckBox* solved_point_{};
  AnimationKeyButton* solved_point_key_{};
  MixedStateCheckBox* active_{};
  AnimationKeyButton* active_key_{};
  QPushButton* reset_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows

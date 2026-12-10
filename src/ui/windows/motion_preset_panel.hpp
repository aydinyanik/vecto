#pragma once

#include "motion_preset_picker.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/motion_audition.hpp"
#include <QtWidgets/QApplication>
#include "segmented_checkbox.hpp"
#include <QtCore/QSignalBlocker>

namespace vecto::ui::windows {
// Persistent view/controller over the shared picker and canonical key selection.
class MotionPresetPanel final : public QWidget {
 public:
  using Changed = std::function<void(bool)>;  // true: command/model, false: playback tick.
  MotionPresetPanel(core::EditorServices& editor, Changed changed, std::function<void(QString)> error, QWidget* parent);
  ~MotionPresetPanel() override;
  std::function<void(bool)> framePreview;
  std::function<void(core::MotionKeySide)> sideChanged;
  bool hasSide() const;
  core::MotionKeySide keySide() const;
  void setKeySide(core::MotionKeySide side);
  void refresh();
 protected:
   void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  bool selection_changed() const;
  bool context_changed() const;
  void report(const core::ActionResult& result);
  void request_sync(bool preview);
  void schedule_sync();
  const std::optional<core::AnimationProcedure>& profile(const core::MotionKeyTarget& target) const;
  bool editable(const std::vector<core::MotionKeyTarget>& targets) const;
  void sync();
  core::EditorServices& editor_;
  Changed changed_;
  std::function<void(QString)> error_;
  MotionPresetPicker* picker_{};
  SegmentedCheckBox *incoming_{}, *outgoing_{};
  QPushButton* remove_{};
  std::weak_ptr<core::MotionAuditionState> lifetime_;
  core::TimelineSelection selection_;
  std::vector<core::Uuid> owners_;
  core::Uuid artboard_;
  std::uint64_t session_{}, revision_{};
  bool syncing_{}, pending_{}, queued_{}, preview_requested_{}, interaction_{};
};
}  // namespace vecto::ui::windows

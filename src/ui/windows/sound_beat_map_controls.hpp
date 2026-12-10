#pragma once
#include "component_animation_controls.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace vecto::ui::windows {
class SoundBeatMapControls final : public QWidget {
 public:
  SoundBeatMapControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed,
      std::function<void()> selected, QWidget* parent = nullptr);
  void refresh(const std::vector<core::Uuid>& owners, std::shared_ptr<const core::SoundAudioData> data);
  std::vector<core::AnimationPropertyAddress> addresses() const;
  std::size_t index() const;
  bool active() const;
  void select(std::size_t index);
  void stream(double time, bool field_edit = true);
  void finish(bool cancel);
 private:
  QPushButton* button(QHBoxLayout* row, const QString& text, const char* name, std::function<void()> action);
  void apply(const core::SoundBeatMapEdit& edit);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_, selected_;
  std::function<void(QString)> failed_;
  core::Uuid document_;
  std::vector<core::Uuid> owners_;
  std::shared_ptr<const core::SoundAudioData> data_;
  std::size_t index_{};
  QPushButton *from_bpm_{}, *from_estimate_{}, *previous_{}, *next_{}, *add_{}, *remove_{};
  QLabel* label_{};
  ui::NumericField* number_{};
  AnimationKeyButton* key_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
};
} // namespace vecto::ui::windows

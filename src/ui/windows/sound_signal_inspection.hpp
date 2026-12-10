#pragma once
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/sound_signal_sampling.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace vecto::ui::windows {
class SoundSignalCurve final : public QWidget {
 public:
  static constexpr std::size_t resolution = 64;
  std::array<double, resolution> values{};
  std::size_t count{};
  double start{}, end{};
  explicit SoundSignalCurve(QWidget* parent = nullptr);
 protected:
  void paintEvent(QPaintEvent*) override;
};
// Inspection controls are transient navigation. Only the production authored controls create keys.
class SoundSignalInspection final : public QWidget {
 public:
  explicit SoundSignalInspection(core::EditorServices& editor, QWidget* parent = nullptr);
  void refresh(const core::SoundObjectIntent* effector, std::shared_ptr<const core::SoundAudioData> data, double seconds);
 private:
  void stale();
  void readout();
  void begin();
  void sample();
  core::EditorServices& editor_;
  std::optional<core::Uuid> owner_;
  std::uint64_t revision_{}; double seconds_{};
  std::shared_ptr<const core::SoundAudioData> data_, pending_data_;
  std::optional<core::SoundObjectIntent> pending_;
  bool scalar_{};
  QFormLayout* form_{};
  std::size_t pending_members_{}, pending_channel_{}; std::uint32_t pending_member_{};
  QLabel* features_{}; QLabel* status_{}; QComboBox* band_{}; QComboBox* channel_{};
  ScrubbableDoubleSpinBox* members_{}; ScrubbableDoubleSpinBox* member_{}; ScrubbableDoubleSpinBox* span_{};
  SoundSignalCurve* curve_{}; QTimer timer_;
};
} // namespace vecto::ui::windows

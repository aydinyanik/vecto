#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/audio_fx.hpp"
#include <QtWidgets/QWidget>
#include <optional>
#include <span>
#include <string>
#include <string_view>

class QVBoxLayout;
class QBoxLayout;
namespace vecto::ui::windows {
class AudioFxControls final : public QWidget {
 public:
  AudioFxControls(core::EditorServices&, std::function<void()> changed,
                  std::function<void()> preview, std::function<void(QString)> error);
  void refresh();
  void set_rows(std::vector<core::AudioFxSelection> rows) { rows_ = std::move(rows); refresh(); }
 private:
  using Addresses = std::vector<core::AnimationPropertyAddress>;
  Addresses addresses(int index, std::string_view member) const;
  std::vector<core::AudioFxSelection> targets(int index) const;
  void submit(int index, std::string_view member, const core::AnimationValue&, bool finish);
  void command(const core::ActionResult&);
  void enable_row(int index, const QString& label, QBoxLayout* target = nullptr, const std::string& member = "enabled");
  void gain_row(int index);
  void number_row(const core::AudioFxNumberSpec&, const QString& caption = {}, bool integer = false);
  void mode_row(const QString& caption, const std::string& member, std::span<const std::string_view> labels);
  void eq_rows();
  void wah_rows();
  void compressor_rows();
  void delay_rows();
  void reverb_rows();
  void distortion_rows();
  void chorus_rows();
  void tremolo_rows();
  void phaser_rows();
  void vibrato_rows();
  void gate_rows();
  [[nodiscard]] std::optional<core::AudioChorusMode> chorus_mode() const;
  // The kind shared by every targeted effect; empty for mixed kinds.
  std::optional<core::AudioEffectKind> selected_kind() const;
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> error_;
  QVBoxLayout* layout_{};
  InspectorRefresh refresh_;
  AuthoredControlBindings bindings_;
  bool refreshing_{};
  bool effect_page_{};
  std::vector<core::AudioFxSelection> rows_;
  EditGesture gesture_{editor_, [this](QString error) { error_(std::move(error)); },
      [this](const core::ActionResult& result) { command(result); }};
};
} // namespace vecto::ui::windows

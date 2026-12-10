#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/audio_fx.hpp"
#include <QtWidgets/QWidget>

class QLabel;
class QListWidget;
class QPushButton;
class QVBoxLayout;
class QComboBox;

namespace vecto::ui::windows {
// The clip's Curve Probes tab: an ordered probe list and the selected probe's curve and
// mapping settings. With several clips selected, the probe at the same list position is
// edited on every clip that has one.
class CurveProbeControls final : public QWidget {
 public:
  CurveProbeControls(core::EditorServices&, std::function<void()> changed, std::function<void()> preview,
                     std::function<void(QString)> error, std::function<std::optional<core::Uuid>(QPoint)> pick,
                     QWidget* parent = nullptr);
  void refresh();

 private:
  using Addresses = std::vector<core::AnimationPropertyAddress>;
  std::vector<core::Uuid> clips() const;
  std::vector<core::AudioProbeSelection> targets() const;
  Addresses addresses(std::string_view member) const;
  void command(const core::ActionResult&);
  void submit(std::string_view member, const core::AnimationValue&, bool finish);
  void build_settings();
  void number_row(const core::AudioFxNumberSpec&);
  QComboBox* mode_row(const QString& label, std::string_view member, std::span<const std::string_view> labels);
  ObjectReferencePicker* reference_row(const QString& label, bool beat);
  void show_menu(QPoint global);

  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> error_;
  std::function<std::optional<core::Uuid>(QPoint)> pick_;
  QListWidget* list_{};
  QPushButton* add_{};
  QWidget* settings_{};
  QVBoxLayout* settings_layout_{};
  QWidget* beat_row_{};
  QLabel* diagnostic_{};
  int position_{};  // selected probe position, shared by all selected clips
  bool refreshing_{};
  InspectorRefresh refresh_;
  AuthoredControlBindings bindings_;
  EditGesture gesture_{editor_, [this](QString error) { error_(std::move(error)); },
      [this](const core::ActionResult& result) { command(result); }};
};
} // namespace vecto::ui::windows

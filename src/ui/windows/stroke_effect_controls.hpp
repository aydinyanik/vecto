#pragma once
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/stroke_fx.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
// Stroke FX: Size, Position, Fill Type and the Color, Gradient or Pattern fill
// settings of every selected Stroke FX (mixed values show as mixed). The
// gradient ramp is the shared FX ramp editor; Blend Mode and Opacity are the
// shared FX controls.
class StrokeEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  StrokeEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~StrokeEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target {
    core::EffectSelection selection;
    core::StrokeFxSettings settings;
    std::optional<core::Uuid> pattern;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  QWidget* add_number(const core::StrokeFxParameter&, const char* tooltip, const char* suffix);
  template <class Value, std::size_t Count>
  QWidget* add_choice(const char* property, QString caption, const std::array<std::string_view, Count>& labels,
      Value core::StrokeFxSettings::* member, std::optional<Value> core::StrokeFxPatch::* patch, const char* tooltip);
  void apply(const core::EffectProperties&);
  bool begin();
  void preview_color(core::Color, bool rgb_only = false);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  CompactAppearanceColorControl* color_{};
  application::ColorExposureSession picker_sample_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows

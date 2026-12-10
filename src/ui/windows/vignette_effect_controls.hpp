#pragma once
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/vignette_effect.hpp"

namespace vecto::ui::windows {
class VignetteEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  VignetteEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~VignetteEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target { core::EffectSelection selection; core::VignetteSettings settings; std::optional<core::Uuid> source; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void apply_choice(const core::VignettePatch&, const std::string& label);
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

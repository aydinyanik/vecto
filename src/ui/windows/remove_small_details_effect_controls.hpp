#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/remove_small_details.hpp"

namespace vecto::ui::windows {
class RemoveSmallDetailsEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  RemoveSmallDetailsEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~RemoveSmallDetailsEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target { core::EffectSelection selection; core::RemoveSmallDetailsSettings settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  bool begin();
  void apply(core::RemoveSmallDetailsPatch, bool commit);
  void preview_color(core::Color, bool rgb_only = false);
  void finish(const core::ActionResult&);
  void refresh_color();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  CompactAppearanceColorControl* color_{};
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); },
      [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows

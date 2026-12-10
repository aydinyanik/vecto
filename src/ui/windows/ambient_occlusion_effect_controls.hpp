#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/ambient_occlusion_fx.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>

namespace vecto::ui::windows {
// Ambient Occlusion (FX > Texture): Source Channel, Depth, Distance, Directions,
// Falloff and Intensity for every selected Ambient Occlusion FX (mixed values show
// as mixed).
class AmbientOcclusionEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  AmbientOcclusionEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~AmbientOcclusionEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  using S = core::AmbientOcclusionSettings;
  using P = core::AmbientOcclusionPatch;
  struct Target {
    core::EffectSelection selection;
    S settings;
  };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  QWidget* source();
  QWidget* number(const core::AmbientOcclusionParameter&, double display_scale, const QString& suffix, int decimals);
  QWidget* directions();
  static core::EffectProperties patch(const P&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();

  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows

#pragma once

#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/effect_animation.hpp"

#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
// Rain Drops FX inspector: weather presets and collapsible groups for rain,
// forces, motion, merging, trails, shape, height and the simulation. Every
// value binds keys, Auto Key, Fields, reset and mixed multi-editing.
class RainDropsEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  RainDropsEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~RainDropsEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  using S = core::RainDropsSettings;
  using P = core::RainDropsPatch;
  struct Target final {
    core::EffectSelection selection;
    S settings;
  };
  using Entries = std::vector<Target>;

  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  [[nodiscard]] QWidget* field(std::string_view id);
  [[nodiscard]] QWidget* number(const core::RainDropsProperty&);
  [[nodiscard]] QWidget* integer(const core::RainDropsInteger&);
  [[nodiscard]] QWidget* presets();
  [[nodiscard]] static core::EffectProperties patch(const P&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void release_stale_gesture();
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

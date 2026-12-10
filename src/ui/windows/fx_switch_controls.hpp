#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// An FX Graph Switch's Index (docs/features/fx-graph.md, section 17): which image input it
// passes on. Edits apply to every selected Switch.
class FxSwitchControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  FxSwitchControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
                   std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~FxSwitchControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);

 private:
  struct Target {
    core::EffectSelection selection;
    std::uint32_t index{};
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses() const;
  bool begin();
  bool stream(std::uint32_t index);
  void finish(const core::ActionResult& result);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::function<void(const Entries&)> update_;
};
}  // namespace vecto::ui::windows

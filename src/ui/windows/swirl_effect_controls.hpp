#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class SplineProfileEditor;
class SwirlEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  SwirlEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~SwirlEffectControls() override;
  void setEffect(const core::EffectEntry*);
  [[nodiscard]] bool gestureActive() const;
 private:
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  QWidget* control(const core::SwirlProperty&);
  void setup_remap();
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> point_addresses() const;
  void edit(const core::SwirlProperty&, double);
  void finish(const core::ActionResult&);
  void refresh();
  void refresh_values();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  SplineProfileEditor* remap_{};
};
} // namespace vecto::ui::windows

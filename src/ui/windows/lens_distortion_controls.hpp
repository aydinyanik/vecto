#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class LensDistortionControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  LensDistortionControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~LensDistortionControls() override;
  void setEffect(const core::EffectEntry*);
  [[nodiscard]] bool gestureActive() const;
 private:
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  void bind(QWidget*, std::string);
  QWidget* control(const core::LensDistortionProperty&, bool optical_alias = false);
  QWidget* section(core::LensSection);
  void edit(const core::LensDistortionProperty&, double, bool streaming);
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
};
} // namespace vecto::ui::windows

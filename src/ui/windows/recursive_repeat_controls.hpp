#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/recursive_repeat.hpp"
#include <QtWidgets/QWidget>

class QVBoxLayout;
namespace vecto::ui::windows {
class RecursiveRepeatControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  RecursiveRepeatControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent=nullptr);
  ~RecursiveRepeatControls() override;
  void setEffect(const core::EffectEntry*);
  [[nodiscard]] bool gestureActive() const;
 private:
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  void bind(QWidget*, const std::string&);
  QWidget* control(const core::RecursiveProperty&);
  void setup();
  void edit(const core::RecursiveProperty&, double, bool streaming);
  void finish(const core::ActionResult&);
  void refresh();
  void refresh_values();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{};
  EditGesture gesture_{editor_,[this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*, const core::RecursiveProperty*>> visibility_;
};
} // namespace vecto::ui::windows

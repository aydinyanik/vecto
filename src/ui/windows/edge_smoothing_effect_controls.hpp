#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/edge_smoothing.hpp"
class QPushButton;

namespace vecto::ui::windows {
class EdgeSmoothingEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  EdgeSmoothingEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~EdgeSmoothingEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target { core::EffectSelection selection; core::EdgeSmoothingSettings settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void apply(core::EdgeSmoothingPatch, bool commit);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  // Pixel Size sampler: a square cursor showing 64 x 64 of the linked image's own
  // pixels at the current zoom; a click estimates their block size.
  bool eventFilter(QObject*, QEvent*) override;
  void set_sampling(bool);
  void sample_pixel_size(QPoint global);
  QPushButton* sample_{};
  int cursor_size_{};
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{}, sampling_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows

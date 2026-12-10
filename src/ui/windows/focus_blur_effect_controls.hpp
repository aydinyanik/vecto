#pragma once
// Inspector controls of the Depth of Field FX (`focus_blur`): the depth
// Image (Auto when empty), the focus pipette, the lens and the debug views.
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/focus_blur.hpp"
#include <QtWidgets/QVBoxLayout>

class QToolButton;

namespace vecto::ui::windows {
class FocusBlurEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  FocusBlurEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~FocusBlurEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct Target {
    core::EffectSelection selection;
    core::FocusBlurSettings settings;
    std::optional<core::Uuid> source;
    std::optional<core::Uuid> aperture;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::EffectSelection> selections() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  void apply(const core::EffectProperties&);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  // Focus pipette: press arms it, moving over the canvas shows the depth under the
  // pointer, release sets Focus Distance, Escape cancels.
  void probe(QPoint global);
  void end_pipette(bool commit, QPoint global);
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  QToolButton* pipette_{};
  bool sampling_{};
  // A click on the pipette arms it until the next click on the canvas; a press
  // dragged off the button commits on release instead.
  bool armed_{};
  bool swallow_release_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
}  // namespace vecto::ui::windows

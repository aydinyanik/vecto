#pragma once
// The Object Image node's settings (docs/features/procedural-materials.md, section 4.1):
// its Source object, Stage (Original or Rendered) and Channel (RGBA, Alpha or Luma).

#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include <QtWidgets/QVBoxLayout>

class QComboBox;

namespace vecto::ui::windows {

class ObjectImageControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ObjectImageControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
                      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~ObjectImageControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  struct Target {
    core::EffectSelection selection;
    std::optional<core::Uuid> source;
    core::ObjectImageSettings settings;
    core::Uuid tag;            // the graph holding the node
    std::string graph_output;  // the lower graph's output it reads; empty reads Source
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  QComboBox* choice(const QString& label, const std::string& property, const QStringList& items);
  void apply(const core::EffectProperties&);
  // Reads the lower graph's output `name` (empty: Source) on every target: one undo step.
  void set_graph_output(const std::string& name);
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

}  // namespace vecto::ui::windows

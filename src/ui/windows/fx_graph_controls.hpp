#pragma once
// The controls an FX Graph exposes (docs/features/fx-graph.md, section 15), shown with its
// settings in the inspector: one shared, keyable field per control. Each control is a value of
// the graph's Input node (graph.<FX Graph>.<Input node>.socket.<control>), so editing, keys,
// Auto Key, reset and undo are those of any graph parameter.
#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QLabel;
class QVBoxLayout;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

class NodeGraphNativeControls;

class FxGraphControls final : public QWidget {
 public:
  using Targets = std::function<std::vector<core::EffectSelection>()>;
  FxGraphControls(core::EditorServices& editor, Targets targets, std::function<void()> changed,
                  std::function<void(QString)> failed, QWidget* parent);
  // Rebuilds when the first selected FX Graph's controls changed; otherwise refreshes values.
  void refresh();

 private:
  // The addresses of control `field` ("socket.<id>" of the first graph) on every selected FX
  // Graph with a control of the same name and type.
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  void rebuild();

  core::EditorServices& editor_;
  Targets targets_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* body_{};
  QLabel* hint_{};
  NodeGraphNativeControls* controls_{};
  std::vector<core::GraphSocketDefinition> schema_;
  core::EffectSelection built_{};
};

}  // namespace vecto::ui::windows

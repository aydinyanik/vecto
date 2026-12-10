#pragma once
#include "component_animation_controls.hpp"
#include "spline_profile_editor.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/blend_profiles.hpp"
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
struct NodeGraphProfilePresentation {
  std::vector<core::SplineProfilePoint> points;
  std::vector<core::AnimationPropertyAddress> keys;
  std::size_t shared{};
  bool exists{}, enabled{}, mixed{}, topology{};
  friend bool operator==(const NodeGraphProfilePresentation&, const NodeGraphProfilePresentation&) = default;
};
std::vector<core::AnimationPropertyAddress> node_graph_profile_targets(std::vector<core::AnimationPropertyAddress> targets);
NodeGraphProfilePresentation node_graph_profile_presentation(core::EditorServices& editor,
    std::span<const core::AnimationPropertyAddress> targets, std::span<const core::Uuid> selected);
struct NodeGraphProfileView {
  int tab{};
  std::vector<std::vector<core::Uuid>> selected;
};
// Graph-specific ownership adapter around the production profile editor and
// shared stable-point edit/keying path. Sampling never reconstructs the curves.
class NodeGraphProfileControls final : public QTabWidget {
 public:
  using Addresses = std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
  NodeGraphProfileControls(core::EditorServices& editor, const core::PropertyGraphNode& node, Addresses addresses,
      std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent);
  void refresh();
  // Shows the curves `node` offers (a Field node's Field Type) and keeps the current one valid.
  void setNode(const core::PropertyGraphNode& node);
  NodeGraphProfileView viewState() const;
  void restoreView(const NodeGraphProfileView& state);
  bool editing() const;
  void cancel();
 private:
  std::vector<core::AnimationPropertyAddress> targets(std::size_t index) const;
  std::vector<core::AnimationPropertyAddress> keyAddresses(std::size_t index) const;
  core::EditorServices& editor_;
  Addresses addresses_;
  std::function<void()> changed_;
  std::vector<std::string> names_;
  core::PropertyGraphNode node_;
  std::vector<SplineProfileEditor*> curves_;
  AuthoredControlBindings keys_;
};
} // namespace vecto::ui::windows

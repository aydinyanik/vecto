#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"
#include "compact_appearance_color_control.hpp"
#include "node_graph_profile_controls.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include <QtGui/QKeyEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QVBoxLayout>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
class NodeGraphNativeRow;
class CollapsibleAttributeSection;
// Curve Map's typed rows (Value, In/Out ranges); its curve uses the shared profile editor.
inline const core::NativeGraphNodeType& curve_map_controls() {
  static const core::NativeGraphNodeType type{"curve_map", "Curve Map", {
      {"input.0", "Value", 0., {}, -100000, 100000, 1}, {"input.1", "In Min", 0., {}, -100000, 100000, 1},
      {"input.2", "In Max", 1., {}, -100000, 100000, 1}, {"input.3", "Out Min", 0., {}, -100000, 100000, 1},
      {"input.4", "Out Max", 1., {}, -100000, 100000, 1}}};
  return type;
}
// One retained typed editor for every native adapter, driven entirely by the
// shared property schema. Edits, keys, reset and sampling use the graph adapter.
class NodeGraphNativeControls final : public QWidget {
 public:
  using Addresses = std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
  NodeGraphNativeControls(core::EditorServices& editor, const core::PropertyGraphNode& node,
      Addresses addresses, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent,
      const core::NativeGraphNodeType* schema = nullptr);
  std::function<void()> geometryChanged;
  void refresh(const core::PropertyGraphNode& node);
  // `wired`: in a folded section only a wired socket shows, on the section header.
  std::optional<QRectF> inputRect(std::size_t port, bool wired = false) const;
  // A Material node's output socket row (graph_shader_outputs); none for other nodes.
  std::optional<QRectF> outputRect(std::string_view socket) const;
  bool hasOutputRows() const { return !output_rows_.empty(); }
  // A connection dragged over a folded section opens it until the wire leaves the section
  // or the drag ends (no point). `point` is in this widget's coordinates.
  void springSection(std::optional<QPointF> point);
  void refresh();
  // The geometry input captions; Attributes shows settings only.
  void setInputLabelsVisible(bool visible);
 private:
  void addSurfaceSections(QVBoxLayout& body);
  std::vector<NodeGraphNativeRow*> rows_;
  // The Surface Output's fold sections.
  std::vector<CollapsibleAttributeSection*> sections_;
  CollapsibleAttributeSection* sprung_{};
  NodeGraphProfileControls* profiles_{};
  std::vector<QWidget*> geometry_rows_;
  std::vector<std::pair<std::string, QWidget*>> output_rows_;
  std::vector<core::AnimationValue> visibility_values_;
};
}

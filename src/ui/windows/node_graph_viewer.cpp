#include "node_graph_viewer.hpp"
#include "node_graph_attribute_table.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

NodeGraphViewer::NodeGraphViewer(QWidget* parent)
  : QWidget(parent) {
  setObjectName("nodeGraphViewer"); setAccessibleName("Node graph Viewer");
  setMinimumWidth(180);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(8, 4, 8, 4);
  title_ = new QLabel("Viewer", this); title_->setObjectName("nodeGraphViewerSource");
  layout_->addWidget(title_);
  iteration_ = ui::make_numeric_field("Iteration", -1., {.minimum=-1, .maximum=99999, .decimals=0, .step=1, .fine=1, .keyboard_tracking=false}, this);
  iteration_->editor()->setDefaultValue(-1.); iteration_->editor()->setValue(-1.); iteration_->editor()->setObjectName("nodeGraphLoopPreviewIteration");
  iteration_->setToolTip("Zero-based loop iteration. −1 previews the last iteration. This is transient inspection state.");
  layout_->addWidget(iteration_); iteration_->hide();
  connect(iteration_->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { if (iterationChanged) iterationChanged(); });
  message_ = new QLabel(this); message_->setObjectName("nodeGraphViewerValue");
  message_->setWordWrap(true); message_->setAlignment(Qt::AlignCenter);
  message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout_->addWidget(message_, 1);
  attributes_ = new NodeGraphAttributeTable(this); layout_->addWidget(attributes_, 1); attributes_->hide(); hide();
}
std::int64_t NodeGraphViewer::iteration() const { return std::int64_t(iteration_->editor()->value()); }
bool NodeGraphViewer::hasLoopPreview() const { return loop_preview_; }

void NodeGraphViewer::setRenderer(QWidget* canvas, std::function<void(const std::optional<core::GraphValue>&)> render) {
  canvas_ = canvas; render_ = std::move(render); layout_->insertWidget(1, canvas_, 1);
  canvas_->setVisible(renderable_); render_(value_);
}

void NodeGraphViewer::refresh(const std::optional<core::NodeGraphRef>& ref, const core::NodeGraphTag* graph,
    const core::GraphEvaluation& evaluation) {
  const core::PropertyGraphNode* viewer{};
  if (graph) for (const auto& node : graph->nodes)
    if (node.kind == core::PropertyGraphNodeKind::viewer) { viewer = &node; break; }
  std::string scope_error;
  loop_preview_ = viewer && !core::graph_loop_scope(*graph, viewer->id, scope_error).empty();
  iteration_->setVisible(loop_preview_);
  std::optional<core::GraphValue> value;
  QString title = "Viewer", message;
  bool image{};
  if (viewer) {
    const auto source = core::graph_input(*viewer, 0);
    if (const auto* node = source ? core::graph_node(*graph, *source) : nullptr) {
      image = core::fx_graph_node_kind(node->kind);
      const auto name = node->name.empty() ? std::string(core::graph_node_type(node->kind)->label) : node->name;
      title += " · " + QString::fromStdString(name);
      const auto socket = core::graph_input_output(*viewer, 0);
      if (!socket.empty()) title += " · " + QString::fromUtf8(socket.data(), socket.size());
    }
    if (graph->enabled && ref) for (const auto& entry : evaluation.viewers)
      if (entry.graph == *ref && entry.node == viewer->id) { value = entry.value; break; }
    // An image node shows on the canvas in the object's place (procedural-materials.md 6.2).
    message = !graph->enabled ? "Graph disabled" : !source ? "Connect an output or Shift-right-click a node" :
        image ? "Shown on the canvas in the object's place · Channel Picker: Viewer" :
        !value ? (loop_preview_ ? "No iteration value · loop is empty or unavailable" : "Input unavailable · check the connected source") : QString::fromStdString(core::graph_value_text(*value));
  }
  renderable_ = value && (std::holds_alternative<core::GraphGeometryPtr>(*value) || std::holds_alternative<core::Color>(*value));
  if (value_ != value) { value_ = std::move(value); if (render_) render_(value_); }
  const auto* geometry = value_ ? std::get_if<core::GraphGeometryPtr>(&*value_) : nullptr;
  attributes_->setGeometry(geometry ? *geometry : core::GraphGeometryPtr{});
  title_->setToolTip(title); title_->setText(title_->fontMetrics().elidedText(title, Qt::ElideRight, std::max(160, width() - 16)));
  message_->setText(message); layout_->setStretchFactor(message_, renderable_ ? 0 : 1);
  setProperty("viewerHasValue", value_.has_value()); setProperty("viewerHasRenderableValue", renderable_);
  if (canvas_) canvas_->setVisible(renderable_);
  setVisible(viewer != nullptr);
}

}  // namespace vecto::ui::windows

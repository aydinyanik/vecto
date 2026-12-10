#include "node_graph_vector_controls.hpp"
#include "node_graph_node_addresses.hpp"
#include "vecto/core/node_graph_commands.hpp"

namespace vecto::ui::windows {

QRectF node_graph_vector_component_rect(QRectF row, bool scalar, std::size_t axis) {
  row.setLeft(row.left() + kGraphVectorLabelWidth + kGraphVectorRowSpacing);
  if (scalar) return row;
  const auto width = (row.width() - kGraphVectorRowSpacing) / 2;
  return {row.left() + axis * (width + kGraphVectorRowSpacing), row.top(), width, row.height()};
}

NodeGraphVectorControls::NodeGraphVectorControls(core::EditorServices& editor, Addresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), addresses_(std::move(addresses)), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("nodeGraphVectorControls");
  setStyleSheet("QWidget#nodeGraphVectorControls,QWidget#nodeGraphVectorRow,QLabel{background:transparent;}");
  auto* body = new QVBoxLayout(this); body->setContentsMargins(0, 0, 0, 0); body->setSpacing(6);
  for (std::size_t port = 0; port < rows_.size(); ++port) {
    auto& row = rows_[port]; row.widget = new QWidget(this); row.widget->setObjectName("nodeGraphVectorRow");
    auto* line = new QHBoxLayout(row.widget); line->setContentsMargins(0, 0, 0, 0); line->setSpacing(kGraphVectorRowSpacing);
    row.label = new QLabel(row.widget); row.label->setMinimumWidth(kGraphVectorLabelWidth); line->addWidget(row.label);
    for (std::size_t axis = 0; axis < (port == 3 ? 1u : 2u); ++axis) {
      const auto component = axis == 0 ? "x" : "y";
      const auto property = port == 3 ? std::string{"input.3"} : "vector." + std::to_string(port) + '.' + component;
      auto* numeric = ui::make_numeric_field(port == 3 ? "" : axis == 0 ? "X" : "Y", port == 3 ? 1 : 0, {
          .object_name=port == 3 ? "nodeGraphVectorScale" : QString("nodeGraphVector%1%2").arg(port).arg(axis == 0 ? "X" : "Y"),
          .accessible_name=port == 3 ? "Vector Math · Scale / IOR" : QString("Vector Math · Vector %1 · %2").arg(port + 1).arg(axis == 0 ? "X" : "Y"),
          .minimum=-100000, .maximum=100000, .decimals=3, .step=1, .keyboard_tracking=false}, row.widget);
      line->addWidget(numeric, 1); row.controls[axis] = numeric;
      auto* field = numeric->editor(); row.fields[axis] = field;
      field->setCompactLayout(true); field->setDefaultValue(port == 3 ? 1 : 0);
      auto* key = row.keys[axis] = component_key(editor_, field->accessibleName(), [this, property] { return addresses_(property); }, changed_, failed_, this, field);
      key->hide();
      connect(field, &QDoubleSpinBox::valueChanged, this, [this, field, property](double value) {
        if (refreshing_) return;
        if (gesture_.stale() || (gesture_ && active_ != field)) finish(false);
        gesture_.set_targets([this, property] { return graph_edit_targets(editor_, addresses_(property)); });
        if (!gesture_.begin("Edit Vector Math")) return;
        active_ = field;
        if (gesture_.check(editor_.node_graphs.edit_graph_values(addresses_(property), value))) changed_();
      });
      connect(field, &QDoubleSpinBox::editingFinished, this, [this, field] { if (gesture_ && active_ == field) finish(false); });
      field->setEditingCanceledCallback([this, field] { if (gesture_ && active_ == field) finish(true); });
    }
    body->addWidget(row.widget);
  }
}

std::optional<QRectF> NodeGraphVectorControls::inputRect(std::size_t port) const {
  if (port >= rows_.size() || rows_[port].widget->isHidden()) return {};
  const auto* row = rows_[port].widget;
  return QRectF(row->mapTo(this, QPoint{}), row->size());
}

void NodeGraphVectorControls::refresh(const core::PropertyGraphNode& node) {
  refreshing_ = true; bool resized{};
  for (std::size_t port = 0; port < rows_.size(); ++port) {
    auto& row = rows_[port]; const bool show = core::graph_input_active(node.kind, port);
    const bool connected = core::graph_input(node, port).has_value();
    resized |= row.widget->isHidden() == show; row.widget->setVisible(show);
    row.label->setText(QString::fromUtf8(core::graph_input_label(node.kind, port).data()));
    for (std::size_t axis = 0; axis < row.fields.size(); ++axis) if (auto* field = row.fields[axis]) {
      resized |= row.controls[axis]->isHidden() == !connected;
      row.controls[axis]->setVisible(!connected);
      const auto property = port == 3 ? std::string{"input.3"} : "vector." + std::to_string(port) + (axis == 0 ? ".x" : ".y");
      const auto addresses = addresses_(property);
      field->setEnabled(!addresses.empty() && std::ranges::all_of(addresses, [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); }));
      show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses);
      row.keys[axis]->refresh();
    }
  }
  refreshing_ = false;
  if (resized) { layout()->activate(); if (geometryChanged) geometryChanged(); }
}

void NodeGraphVectorControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

}  // namespace vecto::ui::windows
